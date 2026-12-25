#include "el_svg_internal.h"
#include "document_container.h"
#include "render_item.h"

namespace yurba::html
{
	rendered_width render_item_svg::_render(pixel_t x, pixel_t y, const containing_block_context& containing_block_size,
	                                        formatting_context* fmt_ctx, bool second_pass)
	{
		rendered_width ret = render_item_image::_render(x, y, containing_block_size, fmt_ctx, second_pass);
		layout_foreign();
		return ret;
	}

	void render_item_svg::layout_foreign()
	{
		auto svg = std::dynamic_pointer_cast<el_svg>(src_el());
		if(!svg) return;

		const auto& list = svg->foreign_objects();
		if(list.empty() && m_foreign.empty()) return;

		// The blocks are made again in each layout pass, as the render tree is: the elements in them may have been
		// changed since.
		const unsigned pass = svg->get_document()->layout_pass();
		bool same = m_foreign_pass == pass && m_foreign.size() == list.size();
		for(size_t i = 0; same && i < list.size(); i++)
		{
			same = m_foreign[i].index == list[i].first && m_foreign[i].el.lock() == list[i].second.lock();
		}

		if(!same)
		{
			m_foreign_pass = pass;
			m_foreign.clear();
			for(const auto& [index, weak] : list)
			{
				foreign f;
				f.index = index;
				f.el = weak;

				auto el = weak.lock();

				// a block of its own, whatever its display
				if(el && el->css().get_display() != display_none)
				{
					el->css_w().set_display(display_block);
					f.ri = el->create_render_item(shared_from_this());
					if(f.ri) f.ri = f.ri->init();
				}

				m_foreign.push_back(std::move(f));
			}
		}

		const pixel_t width = image_side(m_pos.width);
		const pixel_t height = image_side(m_pos.height);
		for(auto& f : m_foreign)
		{
			if(!f.ri) continue;

			f.geometry = svg->foreign_geometry(f.index, width, height);
			if(!f.geometry.shown) continue;

			const auto& el = f.ri->src_el();
			el->css_w().set_display(display_block);
			el->css_w().set_width(css_length(static_cast<float>(f.geometry.width), css_units_px));
			el->css_w().set_height(css_length(static_cast<float>(f.geometry.height), css_units_px));

			// it is in the geometry's matrix
			el->css_w().clear_transform();

			containing_block_context cb;
			cb.width = f.geometry.width;
			cb.width.type = containing_block_context::cbc_value_type_absolute;
			cb.height = f.geometry.height;
			cb.height.type = containing_block_context::cbc_value_type_absolute;

			const render_item::size_only_scope whole(false);
			f.ri->render(0_px, 0_px, cb, nullptr);
			if(f.ri->fetch_positioned(true)) f.ri->render_positioned();
		}
	}

	void render_item_svg::draw_foreign(uint_ptr hdc, size_t i, pixel_t x, pixel_t y)
	{
		if(i >= m_foreign.size()) return;

		const foreign& f = m_foreign[i];
		if(!f.ri || !f.geometry.shown) return;

		auto doc = src_el()->get_document();
		document_container* container = doc->container();

		// The SVG's viewport and the clips outside the blur clip what it made: they are set after what is blurred
		// is drawn, as clips set before push_filter() clip that too.
		auto outer_clips = [&]
		{
			clip_shape viewport;
			viewport.rect = position(x, y, m_pos.width, m_pos.height);
			container->set_clip_shape(viewport);

			for(const auto& c : f.geometry.outer_clips)
			{
				clip_shape shape;
				shape.kind = clip_shape::k_path;
				shape.path = c.first;
				shape.evenodd = c.second;
				shape.x = static_cast<float>(x);
				shape.y = static_cast<float>(y);
				container->set_clip_shape(shape);
			}
		};

		auto end_outer_clips = [&]
		{
			for(size_t k = 0; k <= f.geometry.outer_clips.size(); k++)
				container->del_clip();
		};

		uint_ptr content_hdc = hdc;
		css_filter filter;
		if(f.geometry.blur > 0)
		{
			css_filter_function blur;
			blur.kind = css_filter_function::k_blur;
			blur.blur = css_length(f.geometry.blur, css_units_px);
			filter.push_back(blur);

			const uint64_t version = (static_cast<uint64_t>(static_cast<unsigned>(doc->content_generation())) << 32) |
			                         static_cast<unsigned>(doc->paint_generation());

			// what is blurred is all of the box, not just what the viewport shows of it
			const transform_matrix& m = f.geometry.matrix;
			const float w = static_cast<float>(f.geometry.width);
			const float h = static_cast<float>(f.geometry.height);

			float xs[4];
			float ys[4];
			const float corners[4][2] = {{0, 0}, {w, 0}, {0, h}, {w, h}};

			for(int k = 0; k < 4; k++)
			{
				xs[k] = static_cast<float>(m.a * corners[k][0] + m.c * corners[k][1] + m.e);
				ys[k] = static_cast<float>(m.b * corners[k][0] + m.d * corners[k][1] + m.f);
			}

			const float left = *std::min_element(xs, xs + 4);
			const float top = *std::min_element(ys, ys + 4);
			position bounds(x + left, y + top, *std::max_element(xs, xs + 4) - left, *std::max_element(ys, ys + 4) - top);

			filter_draw draw = filter_draw_all;
			content_hdc = container->push_filter(hdc, filter, bounds, f.ri.get(), version, draw);
			if(draw == filter_draw_none)
			{
				outer_clips();
				container->pop_filter(hdc, content_hdc);
				end_outer_clips();
				return;
			}
		}
		else
		{
			outer_clips();
		}

		const transform_matrix m = transform_matrix::translate(static_cast<float>(x), static_cast<float>(y)) * f.geometry.matrix;
		container->push_layer(content_hdc, f.geometry.opacity, &m, false);

		for(const auto& c : f.geometry.clips)
		{
			clip_shape shape;
			shape.kind = clip_shape::k_path;
			shape.path = c.first;
			shape.evenodd = c.second;
			container->set_clip_shape(shape);
		}

		clip_shape box;
		box.rect = position(0_px, 0_px, f.geometry.width, f.geometry.height);
		container->set_clip_shape(box);

		f.ri->draw_layer(content_hdc, 0_px, 0_px, nullptr);

		for(size_t k = 0; k <= f.geometry.clips.size(); k++)
			container->del_clip();
		container->pop_layer(content_hdc);

		if(!filter.empty())
		{
			outer_clips();
			container->pop_filter(hdc, content_hdc);
		}

		end_outer_clips();
	}

	element::ptr render_item_svg::foreign_at(size_t i, pixel_t x, pixel_t y)
	{
		if(i >= m_foreign.size()) return nullptr;

		const foreign& f = m_foreign[i];
		transform_matrix to_box;
		if(!f.ri || !f.geometry.shown || !invert_matrix(f.geometry.matrix, to_box)) return nullptr;

		const double fx = static_cast<float>(x);
		const double fy = static_cast<float>(y);
		const pixel_t lx = pixel_t(static_cast<float>(to_box.a * fx + to_box.c * fy + to_box.e));
		const pixel_t ly = pixel_t(static_cast<float>(to_box.b * fx + to_box.d * fy + to_box.f));
		if(lx < 0_px || ly < 0_px || lx >= f.geometry.width || ly >= f.geometry.height) return nullptr;

		if(element::ptr hit = f.ri->get_element_by_point(lx, ly, lx, ly, nullptr)) return hit;

		return f.ri->is_point_inside(lx, ly) ? f.ri->src_el() : nullptr;
	}

	bool render_item_svg::foreign_matrix(const element* fo, transform_matrix& out) const
	{
		for(const foreign& f : m_foreign)
		{
			if(f.el.lock().get() != fo) continue;

			if(!f.ri || !f.geometry.shown) return false;

			// the blocks in it are placed from the content box's corner: their parent is this
			const position box = get_placement();
			const double bx = static_cast<float>(box.x);
			const double by = static_cast<float>(box.y);
			out = transform_matrix::translate(bx, by) * f.geometry.matrix * transform_matrix::translate(-bx, -by);
			return true;
		}

		return false;
	}
} // namespace yurba::html
