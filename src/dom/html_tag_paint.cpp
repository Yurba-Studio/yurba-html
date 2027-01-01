#include <cstdlib>
#include <algorithm>
#include <functional>

#include "document.h"
#include "el_before_after.h"
#include "document_container.h"
#include "el_control.h"
#include "element_animations.h"
#include "html_tag.h"
#include "html_tag_internal.h"
#include "iterators.h"
#include "line_box.h"
#include "num_cvt.h"
#include "render_item.h"
#include "render_table.h"
#include "stylesheet.h"
#include "table.h"
#include "utf8_strings.h"

namespace yurba::html
{
	bool html::html_tag::is_break() const
	{
		return false;
	}

	// bleed avoidance: under an opaque border, clip the background mid-border
	void html_tag::avoid_background_bleed(background_layer& layer, const std::shared_ptr<render_item>& ri) const
	{
		if(is_root()) return;

		const css_borders& cb = css().get_borders();
		margins bw = ri->get_borders();

		auto inset = [](const css_border& b, pixel_t width)
		{
			bool opaque = b.color.alpha == 255 && !b.color.is_current_color &&
			              (b.style == border_style_solid || b.style == border_style_double || b.style == border_style_inset ||
			               b.style == border_style_outset || b.style == border_style_groove || b.style == border_style_ridge);
			return opaque && width >= 1_px ? width / 2_px : 0_px;
		};

		margins half;
		half.left = inset(cb.left, bw.left);
		half.right = inset(cb.right, bw.right);
		half.top = inset(cb.top, bw.top);
		half.bottom = inset(cb.bottom, bw.bottom);

		if(half.left > 0_px || half.right > 0_px || half.top > 0_px || half.bottom > 0_px)
		{
			layer.border_box -= half;
			layer.border_radius -= half;
		}
	}

	struct html_tag::background_painter
	{
			html_tag& self;
			uint_ptr hdc;
			pixel_t x;
			pixel_t y;
			const position* clip;
			const std::shared_ptr<render_item>& ri;
			bool economy;
			double dpr;

			void draw_inline_box(const position& box_, bool first, bool last);
			void draw_cells(const std::vector<position>& own);
			position outer_bounds(const position& border_box) const;
			void draw_shadows(const position& border_box, const border_radiuses& outer_radius, bool inset);
			// cell: the only part of pos that is painted
			void draw_layers(const background* bg, const position& pos, const position* cell = nullptr);
			template<class F>
			void around_legend(const position& border_box, const position& legend, const F& draw_border);
			void draw_box();
	};

	// The border and the background of a fieldset begin at the middle of its legend, not above it: while this lives, the
	// outlines of the box are of what is painted.
	struct fieldset_paint
	{
			render_item& ri;
			const std::shared_ptr<render_item> legend;
			margins padding;
			margins borders;
			position legend_border_box; // from the content box

			explicit fieldset_paint(render_item& box) : ri(box), legend(box.legend_box())
			{
				if(!legend) return;

				padding = ri.get_paddings();
				borders = ri.get_borders();

				legend_border_box = legend->pos();
				legend_border_box += legend->get_paddings();
				legend_border_box += legend->get_borders();

				const pixel_t room = ri.legend_room();
				const pixel_t border = borders.top - room;
				const pixel_t down = std::max(0_px, (legend_border_box.height - border) / 2_px);
				ri.bxw().m_borders.top = border;
				ri.bxw().m_padding.top = padding.top + room - down;
			}

			~fieldset_paint()
			{
				if(!legend) return;

				ri.bxw().m_borders = borders;
				ri.bxw().m_padding = padding;
			}

			fieldset_paint(const fieldset_paint&) = delete;
			fieldset_paint& operator=(const fieldset_paint&) = delete;
	};

	// the background and the shadows of a row, a row group or a column
	void html_tag::background_painter::draw_cells(const std::vector<position>& own)
	{
		position area = ri->pos();
		area.x += x;
		area.y += y;

		const bool shadows = !economy && !self.css().get_box_shadows().empty();
		if(shadows) draw_shadows(area, border_radiuses(), false);

		// the borders of a row are those of its cells, and only where borders collapse
		const css_borders& borders_of = self.css().get_borders();
		const bool bordered = self.css().get_display() == display_table_row &&
		                      self.css().get_border_collapse() == border_collapse_collapse && borders_of.is_visible();

		const background* bg = economy ? nullptr : self.get_background();
		if(bg || bordered)
		{
			for(size_t i = 0; i < own.size(); i++)
			{
				position box = own[i];
				box.x += x;
				box.y += y;
				if(!box.does_intersect(clip)) continue;

				if(bg) draw_layers(bg, area, &box);
				if(!bordered) continue;

				css_borders edges = borders_of;
				edges.radius = css_border_radius();
				if(i > 0) edges.left = css_border();
				if(i + 1 < own.size()) edges.right = css_border();

				box.round(dpr);
				self.get_document()->container()->draw_borders(hdc, edges, box, false);
			}
		}

		if(shadows) draw_shadows(area, border_radiuses(), true);
	}

	void html_tag::background_painter::draw_inline_box(const position& box_, bool first, bool last)
	{
		first = first && !ri->no_start_edge();
		last = last && !ri->no_end_edge();

		const background* bg = economy ? nullptr : self.get_background();

		position content_box;
		position box = box_;
		box.x += x;
		box.y += y;

		if(box.does_intersect(clip))
		{
			content_box = box;
			content_box -= ri->get_borders();
			content_box -= ri->get_paddings();

			css_borders bdr;

			if(first)
			{
				bdr.radius.bottom_left_x = self.css().get_borders().radius.bottom_left_x;
				bdr.radius.bottom_left_y = self.css().get_borders().radius.bottom_left_y;
				bdr.radius.top_left_x = self.css().get_borders().radius.top_left_x;
				bdr.radius.top_left_y = self.css().get_borders().radius.top_left_y;
			}

			if(last)
			{
				bdr.radius.bottom_right_x = self.css().get_borders().radius.bottom_right_x;
				bdr.radius.bottom_right_y = self.css().get_borders().radius.bottom_right_y;
				bdr.radius.top_right_x = self.css().get_borders().radius.top_right_x;
				bdr.radius.top_right_y = self.css().get_borders().radius.top_right_y;
			}

			bdr.top = self.css().get_borders().top;
			bdr.bottom = self.css().get_borders().bottom;
			if(first)
			{
				bdr.left = self.css().get_borders().left;
			}
			if(last)
			{
				bdr.right = self.css().get_borders().right;
			}

			if(bg)
			{
				int num_layers = bg->get_layers_number();
				std::vector<std::pair<int, background_layer>> text_layers;
				for(int i = num_layers - 1; i >= 0; i--)
				{
					background_layer layer;
					layer.image_rendering = self.css().get_image_rendering();

					if(!bg->get_layer(i, content_box, &self, ri, layer))
					{
						continue;
					}

					layer.border_radius = bdr.radius.calc_percents(box.width, box.height);

					layer.border_box.round(dpr);
					layer.clip_box.round(dpr);
					layer.origin_box.round(dpr);
					self.avoid_background_bleed(layer, ri);

					if(layer.clip_text)
					{
						text_layers.emplace_back(i, layer);
						continue;
					}

					bg->draw_layer(hdc, i, layer, self.get_document()->container());
				}

				if(!text_layers.empty())
				{
					self.draw_text_clipped_background(hdc, x, y, clip, ri, bg, text_layers);
				}
			}

			if(bdr.is_visible())
			{
				borders b = bdr;
				b.radius = bdr.radius.calc_percents(box.width, box.height);
				box.round(dpr);
				self.get_document()->container()->draw_borders(hdc, b, box, false);
			}
		}
	}

	// the border box with the outer shadows and border-image-outset, which can reach into the clip
	position html_tag::background_painter::outer_bounds(const position& border_box) const
	{
		position shadow_bounds = border_box;

		if(self.css().get_border_image().is_set())
		{
			shadow_bounds = border_image_area(self.css().get_border_image(), border_box, ri->get_borders());
		}

		for(const auto& sh : self.css().get_box_shadows())
		{
			if(sh.inset) continue;

			pixel_t extent = sh.blur.calc_percent(0_px) + sh.spread.calc_percent(0_px);
			position b = border_box;
			b.x += sh.x.calc_percent(0_px) - extent;
			b.y += sh.y.calc_percent(0_px) - extent;
			b.width += extent * 2_px;
			b.height += extent * 2_px;

			shadow_bounds.x = std::min(shadow_bounds.x, b.x);
			shadow_bounds.y = std::min(shadow_bounds.y, b.y);
			pixel_t right = std::max(shadow_bounds.right(), b.right());
			pixel_t bottom = std::max(shadow_bounds.bottom(), b.bottom());
			shadow_bounds.width = right - shadow_bounds.x;
			shadow_bounds.height = bottom - shadow_bounds.y;
		}

		return shadow_bounds;
	}

	void html_tag::background_painter::draw_shadows(const position& border_box, const border_radiuses& outer_radius, bool inset)
	{
		const auto& shadows = self.css().get_box_shadows();
		for(auto it = shadows.rbegin(); it != shadows.rend(); ++it)
		{
			if(it->inset != inset) continue;

			box_shadow sh;
			sh.x = it->x.calc_percent(0_px);
			sh.y = it->y.calc_percent(0_px);
			sh.blur = it->blur.calc_percent(0_px);
			sh.spread = it->spread.calc_percent(0_px);
			sh.color = it->color;
			sh.inset = inset;

			if(sh.color.alpha == 0) continue;

			if(inset)
			{
				position padding_box = border_box;
				padding_box -= ri->get_borders();

				border_radiuses radius = outer_radius;
				radius -= ri->get_borders();

				self.get_document()->container()->draw_box_shadow(hdc, sh, padding_box, radius);
			}
			else
			{
				self.get_document()->container()->draw_box_shadow(hdc, sh, border_box, outer_radius);
			}
		}
	}

	void html_tag::background_painter::draw_layers(const background* bg, const position& pos, const position* cell)
	{
		int num_layers = bg->get_layers_number();
		std::vector<std::pair<int, background_layer>> text_layers;
		for(int i = num_layers - 1; i >= 0; i--)
		{
			background_layer layer;
			layer.image_rendering = self.css().get_image_rendering();

			if(!bg->get_layer(i, pos, &self, ri, layer))
			{
				continue;
			}

			if(cell)
			{
				layer.border_box = layer.clip_box = *cell;
				layer.border_radius = border_radiuses();
			}

			// a parentless stale pseudo-element isn't the root
			if(self.is_root() && (clip != nullptr) && self.get_document()->root().get() == &self)
			{
				layer.clip_box = *clip;
				layer.border_box = *clip;
			}

			layer.border_box.round(dpr);
			layer.clip_box.round(dpr);
			layer.origin_box.round(dpr);
			self.avoid_background_bleed(layer, ri);

			if(layer.clip_text)
			{
				text_layers.emplace_back(i, layer);
				continue;
			}

			bg->draw_layer(hdc, i, layer, self.get_document()->container());
		}

		if(!text_layers.empty())
		{
			self.draw_text_clipped_background(hdc, x, y, clip, ri, bg, text_layers);
		}
	}

	// the top border has a gap where the legend is
	template<class F>
	void html_tag::background_painter::around_legend(const position& border_box, const position& legend, const F& draw_border)
	{
		const pixel_t inner_top = border_box.top() + ri->border_top();
		const position parts[] = {
			position(border_box.left(), border_box.top(), legend.left() - border_box.left(), border_box.height),
			position(legend.right(), border_box.top(), border_box.right() - legend.right(), border_box.height),
			position(legend.left(), inner_top, legend.width, border_box.bottom() - inner_top),
		};

		document_container* container = self.get_document()->container();
		for(position part : parts)
		{
			if(part.width <= 0_px || part.height <= 0_px) continue;

			part.round(dpr);
			container->set_clip(part, border_radiuses());
			draw_border();
			container->del_clip();
		}
	}

	void html_tag::background_painter::draw_box()
	{
		const fieldset_paint fieldset(*ri);

		position pos = ri->pos();
		pos.x += x;
		pos.y += y;

		position border_box = pos;
		border_box += ri->get_paddings();
		border_box += ri->get_borders();

		const auto& shadows = self.css().get_box_shadows();
		if(outer_bounds(border_box).does_intersect(clip) || self.is_root())
		{
			auto v_offset = ri->get_draw_vertical_offset();
			pos.y += v_offset;
			pos.height -= v_offset;

			border_radiuses outer_radius = self.css().get_borders().radius.calc_percents(border_box.width, border_box.height);

			if(!shadows.empty() && !economy)
			{
				draw_shadows(border_box, outer_radius, false);
			}

			const bool native = self.css().native_look();
			const background* bg = economy || native ? nullptr : self.get_background();
			if(bg) draw_layers(bg, pos);
			if(native) self.draw_native_look(hdc, border_box, !economy);

			if(!shadows.empty() && !economy)
			{
				draw_shadows(border_box, outer_radius, true);
			}

			auto draw_border = [&]
			{
				if(borders_left_to_table(*ri)) return;

				borders bdr = self.css().get_borders();

				// border styles are drawn until the border-image loads
				bool image_drawn = self.css().get_border_image().is_set() &&
				                   draw_border_image(hdc, self.css().get_border_image(), border_box, ri->get_borders(),
				                                     self.css().get_image_rendering(), self.get_document()->container());

				if(!image_drawn && !native && bdr.is_visible())
				{
					border_box.round(dpr);
					bdr.radius = self.css().get_borders().radius.calc_percents(border_box.width, border_box.height);
					self.get_document()->container()->draw_borders(hdc, bdr, border_box, self.is_root());
				}
			};

			if(!fieldset.legend)
			{
				draw_border();
				return;
			}

			position legend = fieldset.legend_border_box;
			legend.x += ri->pos().x + x;
			legend.y += ri->pos().y + y;
			around_legend(border_box, legend, draw_border);
		}
	}

	// the colors are those of Chrome on Windows
	void html_tag::draw_native_look(uint_ptr hdc, position box, bool fill) const
	{
		struct look
		{
				web_color fill;
				web_color line;
		};

		struct control_looks
		{
				look rest;
				look hover;
				look pressed;
				look disabled;
		};

		const auto gray = [](uint8_t level, uint8_t alpha = 255)
		{
			return web_color(level, level, level, alpha);
		};

		static const control_looks button = {
			.rest = {gray(239), gray(118)},
			.hover = {gray(229), gray(79)},
			.pressed = {gray(245), gray(141)},
			.disabled = {gray(217, 113), gray(153, 118)},
		};
		static const control_looks dark_button = {
			.rest = {gray(107), gray(107)},
			.hover = {gray(123), gray(123)},
			.pressed = {gray(97), gray(97)},
			.disabled = {gray(54), gray(54)},
		};
		static const control_looks field = {
			.rest = {gray(255), gray(118)},
			.hover = {gray(255), gray(79)},
			.pressed = {gray(255), gray(141)},
			.disabled = {gray(245, 174), gray(129, 95)},
		};
		static const control_looks dark_field = {
			.rest = {gray(59), gray(133)},
			.hover = {gray(59), gray(172)},
			.pressed = {gray(59), gray(110)},
			.disabled = {gray(59), gray(98)},
		};

		const html_tag* control = this;
		if(m_tag == __tag_file_button_)
		{
			const element* input = parent_ptr() ? parent_ptr()->parent_ptr() : nullptr;
			if(input && input->as_html_tag()) control = input->as_html_tag();
		}

		const bool dark = css().is_dark_scheme();
		const control_looks& looks = is_push_button() ? (dark ? dark_button : button) : (dark ? dark_field : field);
		const look& use = control->control_disabled()  ? looks.disabled
		                  : has_pseudo_class(_active_) ? looks.pressed
		                  : has_pseudo_class(_hover_)  ? looks.hover
		                                               : looks.rest;
		const document::ptr doc = get_document();
		const double dpr = device_pixel_ratio();
		box.round(dpr);

		// whole device pixels, as a border
		borders line;
		line.left.width = static_cast<float>(std::max(1.0, std::floor(dpr)) / dpr);
		line.left.style = border_style_solid;
		line.left.color = use.line;
		line.top = line.right = line.bottom = line.left;

		border_radiuses& r = line.radius;
		r.top_left_x = r.top_left_y = r.top_right_x = r.top_right_y = 2_px;
		r.bottom_right_x = r.bottom_right_y = r.bottom_left_x = r.bottom_left_y = 2_px;
		r.fix_values(box.width, box.height);

		if(fill)
		{
			// up to the middle of an opaque line, so that nothing shows between the two
			const pixel_t inset = use.line.alpha == 255 ? line.left.width / 2_px : line.left.width;
			const margins inside = {inset, inset, inset, inset};

			background_layer layer;
			layer.border_box = box;
			layer.border_box -= inside;
			layer.clip_box = layer.origin_box = layer.border_box;
			layer.border_radius = line.radius;
			layer.border_radius -= inside;
			doc->container()->draw_solid_fill(hdc, layer, use.fill);
		}

		doc->container()->draw_borders(hdc, line, box, false);
	}

	void html::html_tag::draw_background(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const std::shared_ptr<render_item>& ri)
	{
		bool economy = get_document()->print_economy() && css().get_print_color_adjust() != print_color_adjust_exact;
		const double dpr = device_pixel_ratio();

		background_painter painter{*this, hdc, x, y, clip, ri, economy, dpr};

		auto inline_processed = ri->for_inline_boxes(
			[&](const position& box, bool first, bool last)
			{
				painter.draw_inline_box(box, first, last);
				return true;
			});

		if(inline_processed) return;

		std::vector<position> cells;
		if(is_one_of(css().get_display(), display_table_row, display_table_row_group, display_table_header_group,
		             display_table_footer_group, display_table_column, display_table_column_group) &&
		   for_cell_boxes(*ri, [&](const position& cell) { cells.push_back(cell); }))
			painter.draw_cells(cells);
		else
			painter.draw_box();
	}

	void html_tag::draw_cell_border(uint_ptr hdc, position box) const
	{
		borders bdr = css().get_borders();
		if(!bdr.is_visible()) return;

		box.round(device_pixel_ratio());
		get_document()->container()->draw_borders(hdc, bdr, box, false);
	}

	void html_tag::draw_text_clipped_background(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
	                                            const std::shared_ptr<render_item>& ri, const background* bg,
	                                            const std::vector<std::pair<int, background_layer>>& layers)
	{
		document::ptr doc = get_document();
		document_container* container = doc->container();

		if(doc->text_mask_mode()) return;

		position bounds = layers.front().second.clip_box;
		for(const auto& layer : layers)
		{
			const position& b = layer.second.clip_box;
			pixel_t right = std::max(bounds.right(), b.right());
			pixel_t bottom = std::max(bounds.bottom(), b.bottom());
			bounds.x = std::min(bounds.x, b.x);
			bounds.y = std::min(bounds.y, b.y);
			bounds.width = right - bounds.x;
			bounds.height = bottom - bounds.y;
		}

		container->push_layer(hdc, 1.0f, nullptr, true, &bounds);
		for(const auto& layer : layers)
		{
			bg->draw_layer(hdc, layer.first, layer.second, container);
		}

		container->begin_mask(hdc);

		bool old_mode = doc->set_text_mask_mode(true);
		ri->draw_stacking_context(hdc, x, y, clip, ri->creates_stacking_context());
		doc->set_text_mask_mode(old_mode);
		container->pop_layer(hdc);
	}

	void html::html_tag::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const std::shared_ptr<render_item>& ri)
	{
		if(get_document()->text_mask_mode()) return;

		position pos = ri->pos();
		pos.x += x;
		pos.y += y;

		draw_background(hdc, x, y, clip, ri);

		if(css().get_display() == display_list_item)
		{
			if(css().get_overflow() > overflow_visible)
			{
				position border_box = pos;
				border_box += ri->get_paddings();
				border_box += ri->get_borders();

				border_radiuses bdr_radius = css().get_borders().radius.calc_percents(border_box.width, border_box.height);

				bdr_radius -= ri->get_borders();
				bdr_radius -= ri->get_paddings();

				get_document()->container()->set_clip(pos, bdr_radius);
			}

			draw_list_marker(hdc, pos, ri);

			if(css().get_overflow() > overflow_visible)
			{
				get_document()->container()->del_clip();
			}
		}

		if(css().has_outline())
		{
			position border_box = pos;
			border_box += ri->get_paddings();
			border_box += ri->get_borders();

			web_color color = css().get_outline_color();
			if(color.is_current_color) color = css().get_color();

			const pixel_t offset = static_cast<pixel_t>(css().get_outline_offset().val());

			// a ring of the given width whose outer edge is grow outside the border box; corner makes its radii
			auto ring = [&](pixel_t grow, pixel_t width, border_style style, web_color c, const auto& corner)
			{
				position box = border_box;

				border_radiuses radius = css().get_borders().radius.calc_percents(box.width, box.height);
				for(pixel_t* r : {&radius.top_left_x, &radius.top_left_y, &radius.top_right_x, &radius.top_right_y, &radius.bottom_right_x,
				                  &radius.bottom_right_y, &radius.bottom_left_x, &radius.bottom_left_y})
				{
					*r = corner(*r);
				}

				box.x -= grow;
				box.y -= grow;
				box.width += grow * 2;
				box.height += grow * 2;
				box.round(device_pixel_ratio());
				radius.fix_values(box.width, box.height);

				border side;
				side.width = width;
				side.style = style;
				side.color = c;

				borders outline;
				outline.left = outline.top = outline.right = outline.bottom = side;
				outline.radius = radius;

				get_document()->container()->draw_borders(hdc, outline, box, false);
			};

			if(css().get_outline_style() == outline_style_auto)
			{
				// Chrome's focus ring: 2px of the color and 1px of white around it, whatever the width. The color is on the
				// inner side of the edge of a box with borders and on the middle of the edge of another.
				const margins& bdr = ri->get_borders();
				const auto* control = dynamic_cast<const el_control*>(this);
				const bool drawn_check = control && control->is_checkable() && css().get_appearance() != appearance_none;
				const bool bordered = bdr.left >= 1_px && bdr.top >= 1_px && bdr.right >= 1_px && bdr.bottom >= 1_px && !drawn_check;
				const pixel_t edge = offset + (bordered ? 0_px : 1_px);

				// of the middle line
				const pixel_t least = css().native_look() || drawn_check ? 2_px : 3_px;
				const auto corner_out = [&](pixel_t out)
				{
					return [least, offset, out](pixel_t r)
					{
						return std::max(least, r > 0_px ? r + offset : 0_px) + out;
					};
				};

				const web_color around = css().is_dark_scheme() ? web_color(16, 16, 16) : web_color(255, 255, 255);
				ring(edge + 1_px, 1_px, border_style_solid, around, corner_out(2_px));
				ring(edge, 2_px, border_style_solid, color, corner_out(1_px));
			}
			else
			{
				const pixel_t width = static_cast<pixel_t>(css().get_outline_width().val());
				const pixel_t grow = offset + width;

				// rounded corners grow by the offset and width; square ones stay square
				ring(grow, width, static_cast<border_style>(css().get_outline_style()), color,
				     [grow](pixel_t r) { return r > 0_px ? std::max(0_px, r + grow) : r; });
			}
		}
	}

	const html::background* html::html_tag::get_background(bool own_only)
	{
		if(own_only)
		{
			if(css().get_bg().is_empty())
			{
				return nullptr;
			}

			return &css().get_bg();
		}

		if(css().get_bg().is_empty())
		{
			if(is_root())
			{
				for(const auto& el : m_children)
				{
					if(el->is_body())
					{
						return el->get_background(true);
					}
				}
			}

			return nullptr;
		}

		if(is_body())
		{
			element::ptr el_parent = parent();
			if(el_parent)
			{
				if(!el_parent->get_background(true))
				{
					return nullptr;
				}
			}
		}

		return &css().get_bg();
	}

	namespace
	{
		bool is_symbol_marker(int type)
		{
			return is_one_of(type, list_style_type_disc, list_style_type_circle, list_style_type_square);
		}

		bool is_disclosure_marker(int type)
		{
			return is_one_of(type, list_style_type_disclosure_open, list_style_type_disclosure_closed);
		}

		// whole pixels, as Chrome computes them
		int rounded_ascent(const css_properties& css)
		{
			return (int) std::lround((float) css.get_font_metrics().ascent);
		}

		pixel_t symbol_size(const css_properties& css)
		{
			return pixel_t((rounded_ascent(css) * 2 / 3 + 1) / 2);
		}

		pixel_t disclosure_size(const css_properties& css)
		{
			return pixel_t((float) css.get_font_size() * 0.66f);
		}

		constexpr int k_marker_gap = 7;
		constexpr int k_disclosure_gap = 8;
	} // namespace

	size html::html_tag::list_image_size() const
	{
		size ret;
		if(!css().get_list_style_image().empty())
			get_document()->container()->get_image_size(css().get_list_style_image().c_str(), css().get_list_style_image_baseurl().c_str(),
			                                            ret);
		return ret;
	}

	html_tag::marker_look html::html_tag::list_marker_look()
	{
		marker_look look;
		look.shown = css().get_list_style_type() != list_style_type_none || !css().get_list_style_image().empty();

		look.own = pseudo_style(marker_name(), true);
		if(!look.own) return look;

		const auto& content = look.own->get_declared_property(_content_);
		if(!content.is<std::string>() || content.get<std::string>() == "normal") return look;

		look.shown = content.get<std::string>() != "none";
		if(!look.shown) return look;

		static const string_id list_item = _id("list-item");
		if(auto* made = dynamic_cast<el_before_after_base*>(look.own.get())) made->fill_counters({{list_item, 0, list_index()}});

		look.text.emplace();
		look.own->get_text(*look.text);
		return look;
	}

	std::string html::html_tag::list_marker_with_suffix(const marker_look& look)
	{
		if(look.text) return *look.text;

		std::string text = get_list_marker_text(list_index());
		if(!text.empty()) text += counter_suffix(css().get_list_style_type());
		return text;
	}

	pixel_t html::html_tag::inside_marker_width()
	{
		const marker_look look = list_marker_look();
		if(!look.shown) return 0_px;

		const css_properties& style = look.own ? look.own->css() : css();
		if(!look.text)
		{
			const size image = list_image_size();
			if(image.width != 0_px && image.height != 0_px) return image.width + pixel_t(k_marker_gap);

			const int type = css().get_list_style_type();
			if(type == list_style_type_none) return 0_px;
			if(is_symbol_marker(type)) return symbol_size(style) + style.get_font_size() + 1_px;
			if(is_disclosure_marker(type)) return disclosure_size(style) + style.get_font_size() * 0.4_px;
		}

		const std::string text = list_marker_with_suffix(look);
		return text.empty() || !style.get_font() ? 0_px : get_document()->container()->text_width(text.c_str(), style.get_font());
	}

	void html::html_tag::draw_list_marker(uint_ptr hdc, const position& pos, const std::shared_ptr<render_item>& ri)
	{
		const marker_look look = list_marker_look();
		if(!look.shown) return;

		const css_properties& style = look.own ? look.own->css() : css();
		const int type = css().get_list_style_type();
		const bool inside = css().get_list_style_position() == list_style_position_inside;
		const auto& metrics = style.get_font_metrics();

		const pixel_t baseline = ri->children().empty()
		                             ? pos.y + (css().line_height().computed_value - metrics.height) / 2_px + metrics.ascent
		                             : pos.y + ri->get_first_baseline() - ri->content_offset_top();

		list_marker lm;
		lm.baseurl = nullptr;
		lm.color = style.get_color();
		lm.marker_type = (list_style_type) type;
		lm.font = style.get_font();
		lm.index = -1;
		lm.rtl = css().get_direction() == direction_rtl;

		// how far the marker's box starts before the content
		pixel_t before = 0_px;
		std::string text;

		if(const size image = look.text ? size() : list_image_size(); image.width != 0_px && image.height != 0_px)
		{
			lm.image = css().get_list_style_image();
			lm.baseurl = css().get_list_style_image_baseurl().c_str();
			lm.pos.width = image.width;
			lm.pos.height = image.height;
			lm.pos.y = baseline - image.height;
			before = image.width + pixel_t(k_marker_gap);
		}
		else if(!look.text && is_symbol_marker(type))
		{
			const int ascent = rounded_ascent(style);
			const int offset = ascent * 2 / 3;
			lm.pos.width = lm.pos.height = symbol_size(style);
			lm.pos.y = baseline - metrics.ascent + pixel_t(3 * (ascent - offset) / 2);
			before = pixel_t(offset + k_marker_gap);
		}
		else if(!look.text && is_disclosure_marker(type))
		{
			lm.pos.width = lm.pos.height = disclosure_size(style);
			lm.pos.y = baseline - lm.pos.height;
			before = lm.pos.width + pixel_t(k_disclosure_gap);
		}
		else
		{
			text = list_marker_with_suffix(look);
			if(text.empty() || !lm.font) return;

			lm.pos.width = before = get_document()->container()->text_width(text.c_str(), lm.font);
			lm.pos.height = metrics.height;
			lm.pos.y = baseline - metrics.ascent;

			// the suffix is on the other side
			if(lm.rtl && !look.text)
			{
				const size_t end = text.find_last_not_of(". ") + 1;
				std::string suffix = text.substr(end);
				std::ranges::reverse(suffix);
				text = suffix + text.substr(0, end);
			}
		}

		lm.pos.x = inside ? pos.x : pos.x - before;
		if(lm.rtl) lm.pos.x = pos.x * 2_px + pos.width - lm.pos.right();

		if(text.empty())
		{
			get_document()->container()->draw_list_marker(hdc, lm);
			return;
		}

		lm.pos.round();
		get_document()->container()->draw_text(hdc, text.c_str(), lm.font, lm.color, lm.pos);
	}

	std::string html::html_tag::get_list_marker_text(int index)
	{
		if(css().get_list_style_type() == list_style_type_string) return css().get_list_marker_string();
		return format_counter(index, css().get_list_style_type());
	}

	namespace
	{
		std::string numeric_counter(int index, const char32_t* digits)
		{
			std::string out;
			if(index < 0) out = "-";

			unsigned n = index < 0 ? 0u - (unsigned) index : (unsigned) index;
			std::vector<char32_t> ds;
			do
			{
				ds.push_back(digits[n % 10]);
				n /= 10;
			} while(n);

			for(auto it = ds.rbegin(); it != ds.rend(); ++it)
				append_char(out, *it);

			return out;
		}

		std::vector<std::string> symbols_of(const char32_t* list, bool words = false, char32_t shift = 0)
		{
			std::vector<std::string> out;
			std::string cur;
			for(const char32_t* p = list; *p; p++)
			{
				if(*p == U' ')
				{
					if(!cur.empty()) out.push_back(cur);
					cur.clear();
					continue;
				}

				append_char(cur, *p + shift);
				if(!words)
				{
					out.push_back(cur);
					cur.clear();
				}
			}

			if(!cur.empty()) out.push_back(cur);
			return out;
		}

		// index >= 1
		std::string alphabetic_counter(int index, const std::vector<std::string>& symbols)
		{
			std::vector<const std::string*> out;
			int n = index;
			int len = (int) symbols.size();

			while(n > 0)
			{
				n--;
				out.push_back(&symbols[n % len]);
				n /= len;
			}

			std::string s;
			for(auto it = out.rbegin(); it != out.rend(); ++it)
				s += **it;

			return s;
		}

		std::string additive_counter(int index, const int* weights, const std::vector<std::string>& symbols)
		{
			std::string s;
			for(size_t i = 0; i < symbols.size() && index > 0; i++)
			{
				while(index >= weights[i])
				{
					s += symbols[i];
					index -= weights[i];
				}
			}

			return s;
		}

		// 1..9999
		std::string chinese_informal(int n)
		{
			static const char32_t digit[] = {0x96F6, 0x4E00, 0x4E8C, 0x4E09, 0x56DB, 0x4E94, 0x516D, 0x4E03, 0x516B, 0x4E5D};
			static const char32_t unit[] = {0, 0x5341, 0x767E, 0x5343}; // 十 百 千

			std::string s;
			const int d[4] = {n / 1000 % 10, n / 100 % 10, n / 10 % 10, n % 10};
			bool started = false;
			bool zero = false;
			for(int i = 0; i < 4; i++)
			{
				const int u = 3 - i;
				if(d[i] == 0)
				{
					if(started) zero = true;
					continue;
				}

				if(zero) append_char(s, digit[0]);
				zero = false;

				// 10..19 is 十, 十一 without the 一
				if(!(u == 1 && d[i] == 1 && !started)) append_char(s, digit[d[i]]);
				if(unit[u]) append_char(s, unit[u]);
				started = true;
			}

			return s;
		}
	} // namespace

	const char* html::element::counter_suffix(int style)
	{
		switch(style)
		{
		case list_style_type_cjk_decimal:
		case list_style_type_cjk_ideographic:
		case list_style_type_cjk_earthly_branch:
		case list_style_type_cjk_heavenly_stem:
		case list_style_type_hiragana:
		case list_style_type_hiragana_iroha:
		case list_style_type_katakana:
		case list_style_type_katakana_iroha:
			return "\xE3\x80\x81"; // U+3001
		case list_style_type_disclosure_open:
		case list_style_type_disclosure_closed:
		case list_style_type_string:
			return "";
		default:
			return ". ";
		}
	}

	// empty for styles that aren't non-Latin predefined ones
	static std::string format_script_counter(int index, int style)
	{
		static const std::pair<int, char32_t> numeric[] = {
			{list_style_type_arabic_indic, 0x660}, {list_style_type_persian, 0x6F0},   {list_style_type_devanagari, 0x966},
			{list_style_type_bengali, 0x9E6},      {list_style_type_gurmukhi, 0xA66},  {list_style_type_gujarati, 0xAE6},
			{list_style_type_oriya, 0xB66},        {list_style_type_tamil, 0xBE6},     {list_style_type_telugu, 0xC66},
			{list_style_type_kannada, 0xCE6},      {list_style_type_malayalam, 0xD66}, {list_style_type_thai, 0xE50},
			{list_style_type_lao, 0xED0},          {list_style_type_tibetan, 0xF20},   {list_style_type_myanmar, 0x1040},
			{list_style_type_khmer, 0x17E0},       {list_style_type_mongolian, 0x1810}};

		for(const auto& [st, zero] : numeric)
		{
			if(st == style)
			{
				char32_t digits[10];
				for(int i = 0; i < 10; i++)
					digits[i] = zero + (char32_t) i;

				return numeric_counter(index, digits);
			}
		}

		if(style == list_style_type_cjk_decimal)
		{
			static const char32_t digits[] = {0x3007, 0x4E00, 0x4E8C, 0x4E09, 0x56DB, 0x4E94, 0x516D, 0x4E03, 0x516B, 0x4E5D};
			return numeric_counter(index, digits);
		}

		// katakana is hiragana + 0x60
		static const char32_t* hiragana_list = U"あいうえおかきくけこさしすせそたちつ"
											   U"てとなにぬねのはひふへほまみむめもや"
											   U"ゆよらりるれろわゐゑをん";
		static const char32_t* iroha_list = U"いろはにほへとちりぬるをわかよたれそ"
											U"つねならむうゐのおくやまけふこえてあ"
											U"さきゆめみしゑひもせす";

		static const auto hiragana = symbols_of(hiragana_list);
		static const auto hiragana_iroha = symbols_of(iroha_list);
		static const auto katakana = symbols_of(hiragana_list, false, 0x60);
		static const auto katakana_iroha = symbols_of(iroha_list, false, 0x60);
		static const auto hangul = symbols_of(U"가나다라마바사아자차카타파하");
		static const auto hangul_consonant = symbols_of(U"ㄱㄴㄷㄹㅁㅂㅅㅇㅈㅊㅋㅌㅍㅎ");
		static const auto earthly = symbols_of(U"子丑寅卯辰巳午未申酉戌亥");
		static const auto heavenly = symbols_of(U"甲乙丙丁戊己庚辛壬癸");

		const std::vector<std::string>* alpha = nullptr;
		switch(style)
		{
		case list_style_type_hiragana:
			alpha = &hiragana;
			break;

		case list_style_type_hiragana_iroha:
			alpha = &hiragana_iroha;
			break;

		case list_style_type_katakana:
			alpha = &katakana;
			break;

		case list_style_type_katakana_iroha:
			alpha = &katakana_iroha;
			break;

		case list_style_type_hangul:
			alpha = &hangul;
			break;

		case list_style_type_hangul_consonant:
			alpha = &hangul_consonant;
			break;

		case list_style_type_cjk_earthly_branch:
			alpha = &earthly;
			break;

		case list_style_type_cjk_heavenly_stem:
			alpha = &heavenly;
			break;

		default:
			break;
		}

		if(alpha) return index < 1 ? std::to_string(index) : alphabetic_counter(index, *alpha);

		static const int armenian_w[] = {9000, 8000, 7000, 6000, 5000, 4000, 3000, 2000, 1000, 900, 800, 700, 600, 500, 400, 300, 200, 100,
		                                 90,   80,   70,   60,   50,   40,   30,   20,   10,   9,   8,   7,   6,   5,   4,   3,   2,   1};
		// lower case letters are the upper case ones + 0x30
		static const char32_t* armenian_list = U"ՔՓՒՑՐՏՎՍՌՋՊՉ"
											   U"ՈՇՆՅՄՃՂՁՀԿԾԽ"
											   U"ԼԻԺԹԸԷԶԵԴԳԲԱ";
		static const auto upper_armenian = symbols_of(armenian_list);
		static const auto lower_armenian = symbols_of(armenian_list, false, 0x30);

		static const int georgian_w[] = {10000, 9000, 8000, 7000, 6000, 5000, 4000, 3000, 2000, 1000, 900, 800, 700,
		                                 600,   500,  400,  300,  200,  100,  90,   80,   70,   60,   50,  40,  30,
		                                 20,    10,   9,    8,    7,    6,    5,    4,    3,    2,    1};
		static const auto georgian = symbols_of(U"ჵჰჯჴხჭწძცჩშყ"
		                                        U"ღქფჳტსრჟპოჲნ"
		                                        U"მლკითჱზვედგბა");

		static const int hebrew_w[] = {400, 300, 200, 100, 90, 80, 70, 60, 50, 40, 30, 20, 19, 18,
		                               17,  16,  15,  10,  9,  8,  7,  6,  5,  4,  3,  2,  1};
		static const auto hebrew = symbols_of(U"ת ש ר ק צ פ ע ס נ מ ל "
		                                      U"כ יט יח יז טז טו י "
		                                      U"ט ח ז ו ה ד ג ב א",
		                                      true);

		switch(style)
		{
		case list_style_type_armenian:
		case list_style_type_upper_armenian:
			return index >= 1 && index <= 9999 ? additive_counter(index, armenian_w, upper_armenian) : std::to_string(index);
		case list_style_type_lower_armenian:
			return index >= 1 && index <= 9999 ? additive_counter(index, armenian_w, lower_armenian) : std::to_string(index);
		case list_style_type_georgian:
			return index >= 1 && index <= 19999 ? additive_counter(index, georgian_w, georgian) : std::to_string(index);
		case list_style_type_hebrew:
			if(index >= 1 && index <= 10999)
			{
				std::string s;
				if(index >= 1000) s = additive_counter(index / 1000, hebrew_w, hebrew) + "\xD7\xB3";

				return s + additive_counter(index % 1000, hebrew_w, hebrew);
			}

			return std::to_string(index);
		case list_style_type_cjk_ideographic:
			if(index == 0) return "\xE9\x9B\xB6";
			return index >= 1 && index <= 9999 ? chinese_informal(index) : std::to_string(index);
		default:
			return "";
		}
	}

	// alphabetic and additive styles fall back to decimal outside their range
	std::string html::element::format_counter(int index, int style)
	{
		switch(style)
		{
		case list_style_type_armenian:
		case list_style_type_georgian:
		case list_style_type_hebrew:
		case list_style_type_hiragana:
		case list_style_type_hiragana_iroha:
		case list_style_type_katakana:
		case list_style_type_katakana_iroha:
		case list_style_type_cjk_ideographic:
			return format_script_counter(index, style);
		default:
			if(style >= list_style_type_arabic_indic) return format_script_counter(index, style);
			break;
		}

		switch(style)
		{
		case html::list_style_type_none:
			return "";
		case html::list_style_type_disc:
			return "\xE2\x80\xA2"; // U+2022
		case html::list_style_type_circle:
			return "\xE2\x97\xA6"; // U+25E6
		case html::list_style_type_square:
			return "\xE2\x96\xAA"; // U+25AA

		case html::list_style_type_lower_latin:
		case html::list_style_type_lower_alpha:
		case html::list_style_type_lower_greek:
		case html::list_style_type_upper_alpha:
		case html::list_style_type_upper_latin:
			if(index < 1) return std::to_string(index);
			break;

		case html::list_style_type_lower_roman:
		case html::list_style_type_upper_roman:
			if(index < 1 || index > 3999) return std::to_string(index);
			break;

		default:
			break;
		}

		switch(style)
		{
		case html::list_style_type_decimal:
			return std::to_string(index);
		case html::list_style_type_decimal_leading_zero:
		{
			auto txt = std::to_string(index);
			if(txt.length() == 1)
			{
				txt = "0" + txt;
			}

			return txt;
		}
		case html::list_style_type_lower_latin:
		case html::list_style_type_lower_alpha:
			return num_cvt::to_latin_lower(index);
		case html::list_style_type_lower_greek:
			return num_cvt::to_greek_lower(index);
		case html::list_style_type_upper_alpha:
		case html::list_style_type_upper_latin:
			return num_cvt::to_latin_upper(index);
		case html::list_style_type_lower_roman:
			return num_cvt::to_roman_lower(index);
		case html::list_style_type_upper_roman:
			return num_cvt::to_roman_upper(index);
		case html::list_style_type_disclosure_open:
			return "\xE2\x96\xBE"; // U+25BE
		case html::list_style_type_disclosure_closed:
			return "\xE2\x96\xB8"; // U+25B8
		default:
			return "";
		}
	}
} // namespace yurba::html
