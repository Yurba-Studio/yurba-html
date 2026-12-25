#include "html.h"
#include "el_text.h"
#include "el_text_internal.h"
#include "render_item.h"
#include "document_container.h"
#include "css_filter.h"
#include "render_inline.h"
#include "render_inline_context.h"
#include "el_control.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace yurba::html
{
	// the lines drawn before the glyphs, and after them
	static constexpr int under_text = text_decoration_line_underline | text_decoration_line_overline;
	static constexpr int over_text = text_decoration_line_line_through;

	// Draws a text item with the page selection and the find marks on it. The selection is painted as Chrome does: its
	// background the height of the line under the selected text, that text in the selection colour, and a space's width more
	// where a selected line ends. Vertical text keeps the overlay of document::draw_text_highlights.
	struct el_text::marked_text
	{
			// what one item or piece draws
			struct unit
			{
					const std::string& text;
					const position& pos;     // drawing coordinates
					const position& doc_pos; // the same box in document coordinates
					const position& ellipsis_pos;
					size_t begin; // its bytes of the node's text
					size_t end;
					bool white;
					bool shown;
					bool last; // nothing of this item follows it on the line
					const std::shared_ptr<render_item>& placed;
					text_span span;
			};

			// each a background and a text colour
			struct mark
			{
					// bytes of the unit
					size_t a;
					size_t b;
					web_color back;
					web_color text;
					bool selection;
			};

			struct part
			{
					size_t a;
					size_t b;
					web_color text;
					bool drawn;
			};

			el_text& self;
			uint_ptr hdc;
			const std::shared_ptr<render_item>& ri;
			const element::ptr& el_parent;
			uint_ptr font;
			document* doc;
			document_container* container;
			const position* clip;

			web_color color;
			bool invisible = false;
			size_t sel_start = 0;
			size_t sel_end = 0;
			web_color sel_back;
			web_color sel_text;
			bool selected = false;
			const std::vector<text_mark>* finds = nullptr;
			// 0 all, 1 the marks' backgrounds only, 2 the text only (pieces paint all their backgrounds first, so a
			// space's does not cover the edge of the glyph before it, as in Chrome)
			int pass = 0;

			// false if nothing is drawn
			bool find_color();
			void find_selection();
			pixel_t x_at(const unit& u, size_t off) const;
			std::vector<mark> find_unit_marks(const unit& u) const;
			void draw_mark(const unit& u, const mark& m);
			void draw_parts(const unit& u, const std::vector<mark>& marks);
			void draw_unit(const unit& u);
			void draw_pieces(const render_text& line, pixel_t x, pixel_t y);
	};

	// The lines, shadows and long glyphs of a text are drawn past its box, and its selection is as high as the line.
	// box: ri's or that of a part of it, in drawing coordinates.
	static bool text_in_clip(render_item& ri, const position& box, const position* clip)
	{
		if(box.does_intersect(clip)) return true;

		position ink = ri.text_ink(box);
		if(ink.does_intersect(clip)) return true;

		pixel_t top;
		pixel_t bottom;
		if(!ri.src_el()->get_document()->has_selection() || !el_text::line_extent(&ri, top, bottom)) return false;

		const position doc_box = ri.placement_of(ri.pos());
		const pixel_t up = std::max(doc_box.top() - top, 0_px);
		const pixel_t down = std::max(bottom - doc_box.bottom(), 0_px);
		ink = position(box.x, box.y - up, box.width + box.height, box.height + up + down);
		return ink.does_intersect(clip);
	}

	bool el_text::marked_text::find_color()
	{
		color = el_parent->css().get_color();
		if(doc->text_mask_mode())
		{
			color = web_color::black; // mask for background-clip: text
		}
		else
		{
			web_color fill = el_parent->css().get_text_fill_color();
			if(!fill.is_current_color) color = fill;

			// text with no fill may still have its outline drawn
			if(color.alpha == 0 && el_parent->css().get_text_stroke_width().val() <= 0 && !el_parent->css().get_text_decorations())
			{
				if(!doc->has_selection()) return false;
				invisible = true;
			}
		}

		return true;
	}

	void el_text::marked_text::find_selection()
	{
		selected = !doc->text_mask_mode() && el_parent->css().vertical_direction() == 0 && doc->selected_bytes(&self, sel_start, sel_end);

		// the focused text field's own selection, in its value's text node
		if(!selected && el_parent->tag() == __tag_field_text_ && !doc->text_mask_mode())
		{
			auto* ctl = dynamic_cast<el_control*>(el_parent->parent().get());
			selected = ctl && doc->focused().get() == ctl && ctl->selected_text_bytes(sel_start, sel_end);

			// or the whole field inside the page selection
			size_t a;
			size_t b;
			if(!selected && ctl && doc->selected_bytes(ctl, a, b))
			{
				selected = true;
				sel_start = 0;
				sel_end = self.display_text().size();
			}
		}

		if(selected) doc->selection_colors(el_parent, sel_back, sel_text);

		finds = doc->text_mask_mode() || el_parent->css().vertical_direction() != 0 ? nullptr : doc->find_marks(&self);
	}

	pixel_t el_text::marked_text::x_at(const unit& u, size_t off) const
	{
		off = std::min(off, u.text.size());
		if(off == 0) return 0_px;
		if(off >= u.text.size()) return u.pos.width;
		return container->text_width(u.text.substr(0, off).c_str(), font);
	}

	// the marks on it: find matches as Chrome's (yellow, the current one orange, black text), then the selection over them
	std::vector<el_text::marked_text::mark> el_text::marked_text::find_unit_marks(const unit& u) const
	{
		std::vector<mark> marks;
		if(finds)
		{
			// the matches are in text order
			auto first = std::partition_point(finds->begin(), finds->end(), [&](const text_mark& m) { return m.end <= u.begin; });
			auto last = std::partition_point(first, finds->end(), [&](const text_mark& m) { return m.start < u.end; });

			// a long word can have thousands: only those in the painted part of it
			if(clip && last - first > 8)
			{
				const pixel_t left = clip->left() - u.pos.x;
				const pixel_t right = clip->right() - u.pos.x;
				first = std::partition_point(first, last, [&](const text_mark& m) { return x_at(u, m.end - u.begin) < left; });
				last = std::partition_point(first, last,
				                            [&](const text_mark& m) { return x_at(u, std::max(m.start, u.begin) - u.begin) <= right; });
			}

			for(auto m = first; m != last; ++m)
			{
				marks.push_back({std::max(m->start, u.begin) - u.begin, std::min(m->end, u.end) - u.begin,
				                 m->current ? web_color(0xFF, 0x96, 0x32) : web_color(0xFF, 0xFF, 0x00), web_color(0, 0, 0), false});
			}
		}

		const size_t sel_lo = std::max(sel_start, u.begin);
		const size_t sel_hi = std::min(sel_end, u.end);
		if(selected && sel_lo < sel_hi) marks.push_back({sel_lo - u.begin, sel_hi - u.begin, sel_back, sel_text, true});

		return marks;
	}

	void el_text::marked_text::draw_mark(const unit& u, const mark& m)
	{
		pixel_t top = u.pos.y;
		pixel_t bottom = u.pos.bottom();
		position box(u.pos.x + x_at(u, m.a), top, std::max(x_at(u, m.b) - x_at(u, m.a), 0_px), 0_px);

		if(m.selection)
		{
			// the selection is as high as the line, and a selected line end a space wide
			pixel_t line_top;
			pixel_t line_bottom;
			bool line_last = false;
			if(line_extent(ri.get(), line_top, line_bottom, &line_last))
			{
				top = line_top + (u.pos.y - u.doc_pos.y);
				bottom = line_bottom + (u.pos.y - u.doc_pos.y);
			}

			if(m.b + u.begin == u.end && sel_end > u.end && u.last && line_last && !(u.white && u.pos.width > 0_px))
				box.width += container->text_width(" ", font);
		}

		box.y = top;
		box.height = bottom - top;

		// snapped outwards to whole pixels, as Chrome's selection rectangles
		const float left = std::floor(static_cast<float>(box.x));
		const float right = std::ceil(static_cast<float>(box.right()));

		box.x = pixel_t(left);
		box.width = pixel_t(right - left);

		if(box.width > 0_px && box.height > 0_px && m.back.alpha != 0)
		{
			background_layer layer;
			layer.border_box = box;
			layer.clip_box = box;
			layer.origin_box = box;

			container->draw_solid_fill(hdc, layer, m.back);
		}
	}

	// the text: each part in the colour of the last mark over it, else its own (none: invisible text)
	void el_text::marked_text::draw_parts(const unit& u, const std::vector<mark>& marks)
	{
		std::vector<size_t> cuts{0, u.text.size()};
		cuts.reserve(2 + marks.size() * 2);
		for(const auto& m : marks)
		{
			cuts.push_back(std::min(m.a, u.text.size()));
			cuts.push_back(std::min(m.b, u.text.size()));
		}

		std::sort(cuts.begin(), cuts.end());
		cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

		std::vector<part> parts;
		parts.reserve(cuts.size());
		for(size_t i = 0; i + 1 < cuts.size(); i++)
		{
			web_color c = color;
			bool drawn = !invisible;
			for(const auto& m : marks)
			{
				if(m.a <= cuts[i] && m.b >= cuts[i + 1])
				{
					c = m.text;
					drawn = true;
				}
			}

			if(!parts.empty() && parts.back().drawn == drawn && parts.back().text == c)
				parts.back().b = cuts[i + 1];
			else
				parts.push_back({cuts[i], cuts[i + 1], c, drawn});
		}

		if(parts.size() == 1)
		{
			if(parts[0].drawn)
				self.draw_placed(hdc, u.text, font, parts[0].text, u.pos, u.ellipsis_pos, u.white, u.placed, el_parent->css(), u.span);
			return;
		}

		// clipped to each part's span, the first and last open to the side
		const pixel_t far = 100000_px;
		const pixel_t ctop = u.pos.y - 2 * u.pos.height - 50_px;
		const pixel_t cht = 5 * u.pos.height + 100_px;

		for(size_t i = 0; i < parts.size(); i++)
		{
			if(!parts[i].drawn) continue;

			const pixel_t left = i == 0 ? u.pos.x - far : u.pos.x + x_at(u, parts[i].a);
			const pixel_t right = i + 1 == parts.size() ? u.pos.right() + far : u.pos.x + x_at(u, parts[i].b);

			container->set_clip(position(left, ctop, right - left, cht), border_radiuses());
			self.draw_placed(hdc, u.text, font, parts[i].text, u.pos, u.ellipsis_pos, u.white, u.placed, el_parent->css(), u.span);
			container->del_clip();
		}
	}

	void el_text::marked_text::draw_unit(const unit& u)
	{
		const std::vector<mark> marks = find_unit_marks(u);

		if(marks.empty())
		{
			if(u.shown && !invisible && pass != 1)
				self.draw_placed(hdc, u.text, font, color, u.pos, u.ellipsis_pos, u.white, u.placed, el_parent->css(), u.span);
			return;
		}

		if(pass != 2)
		{
			for(const auto& m : marks)
				draw_mark(u, m);
		}

		if(u.shown && pass != 1) draw_parts(u, marks);
	}

	// each piece where its own item was, as that item drew it
	void el_text::marked_text::draw_pieces(const render_text& line, pixel_t x, pixel_t y)
	{
		const auto* pieces = line.line_pieces();
		const bool collapsible = self.collapses_spaces();

		// the document position only matters to text-overflow
		pixel_t unused;
		const bool ellipsis = self.get_ellipsis_limit(position(), position(), unused);

		const text_decorations& decorations = el_parent->css().get_text_decorations();
		const bool draw_spaces = self.m_draw_spaces || decorations;
		const bool pattern = has_line_pattern(decorations);

		auto drawn_at = [&](const text_line_piece& p)
		{
			position at = line.line_piece_pos(p);
			at.x += x;
			at.y += y;
			at.round();
			return at;
		};

		const text_line_piece* last_piece = nullptr;
		text_span whole{};
		for(const auto& p : *pieces)
		{
			if(p.skip) continue;

			if(pattern)
			{
				const position at = drawn_at(p);
				whole.left = last_piece ? std::min(whole.left, at.left()) : at.left();
				whole.right = last_piece ? std::max(whole.right, at.right()) : at.right();
			}
			last_piece = &p;
		}

		// the text may have more boxes on the line: one per height
		if(pattern && last_piece) whole = self.span_on_line(line, position(whole.left, 0_px, whole.right - whole.left, 0_px), x);

		for(pass = selected || finds ? 1 : 0; pass <= 2; pass++)
		{
			for(const auto& p : *pieces)
			{
				if(p.skip) continue;

				const bool white = p.kind != render_text::piece_word && collapsible;
				if(white && !draw_spaces && !selected && !finds) continue;

				const position at = line.line_piece_pos(p);
				const position ppos = drawn_at(p);
				if(!text_in_clip(*ri, ppos, clip)) continue;

				text_span span = pattern ? whole : text_span{ppos.left(), ppos.right()};
				span.cut_y = at.y + y - ppos.y;

				const position doc_at = ri->placement_of(at);
				draw_unit({self.line_piece_text(p), ppos, doc_at, ellipsis ? doc_at : at, p.begin, p.end, white, !white || draw_spaces,
				           &p == last_piece, nullptr, span});
			}

			if(pass == 0) break;
		}
	}

	void el_text::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const std::shared_ptr<render_item>& ri)
	{
		auto* line = ri->as_text();
		const auto* pieces = line ? line->line_pieces() : nullptr;

		// a space between words isn't drawn, but its selection is
		bool bare_space = !pieces && ri->is_white_space() && !m_draw_spaces;
		if(bare_space)
		{
			const element::ptr around = parent();
			bare_space = !around || !around->css().get_text_decorations();
		}

		if((bare_space && !get_document()->has_selection() && !get_document()->find_marks(this)) || ri->m_clamp_hidden)
		{
			return;
		}

		position pos = ri->pos();
		pos.x += x;
		pos.y += y;
		const pixel_t exact_y = pos.y;

		if(pieces)
		{
			// the pieces are tested one by one, rounded as their own items were
			position box = pos;
			box.x -= 1_px;
			box.y -= 1_px;
			box.width += 2_px;
			box.height += 2_px;
			if(!text_in_clip(*ri, box, clip)) return;
		}
		else
		{
			pos.round();
			if(!text_in_clip(*ri, pos, clip)) return;
		}

		element::ptr el_parent = parent();
		if(!el_parent) return;

		uint_ptr font = el_parent->css().get_font();
		if(!font) return;

		document::ptr doc = get_document();

		marked_text marked{*this, hdc, ri, el_parent, font, doc.get(), doc->container(), clip};
		if(!marked.find_color()) return;

		marked.find_selection();

		if(pieces)
		{
			marked.draw_pieces(*line, x, y);
			return;
		}

		std::string text;
		size_t begin = 0;
		size_t end = SIZE_MAX;
		if(auto* frag = ri->text_fragment())
		{
			text = fragment_text(*frag, (frag->m_frag_flags & render_text::frag_show_hyphen) != 0);
			begin = frag->m_frag_begin;
			end = frag->m_frag_end;
		}
		else
		{
			text = piece_text(ri.get());
			if(line && line->has_piece())
			{
				begin = line->m_piece_begin;
				end = line->m_piece_end;
			}
		}

		if(end == SIZE_MAX) end = begin + text.size();

		text_span span =
			has_line_pattern(el_parent->css().get_text_decorations()) ? span_on_line(*ri, pos, x) : text_span{pos.left(), pos.right()};
		span.cut_y = exact_y - pos.y;
		marked.draw_unit(
			{text, pos, ri->get_placement(), ri->get_placement(), begin, end, ri->is_white_space(), !bare_space, true, ri, span});
	}

	namespace
	{
		// the line a text item is on; base: its inline context's top
		const line_box* line_of(const render_item* ri, pixel_t& base)
		{
			if(!ri) return nullptr;

			std::shared_ptr<render_item> p = ri->parent();
			while(p && dynamic_cast<render_item_inline*>(p.get()))
				p = p->parent();

			auto* ic = p ? dynamic_cast<render_item_inline_context*>(p.get()) : nullptr;
			if(!ic) return nullptr;

			const position at = ri->get_placement();
			base = ic->get_placement().y;
			const pixel_t mid = at.y + at.height / 2 - base;
			const auto& lines = ic->line_boxes();

			// the lines go down the page, but vertical-lr ones were mirrored: then the search falls back to a scan
			size_t lo = 0;
			size_t hi = lines.size();
			while(lo < hi)
			{
				size_t m = (lo + hi) / 2;
				if(lines[m]->bottom() <= mid)
					lo = m + 1;
				else
					hi = m;
			}

			if(lo < lines.size() && mid >= lines[lo]->top() && mid < lines[lo]->bottom()) return lines[lo].get();

			for(const auto& lb : lines)
			{
				if(mid >= lb->top() && mid < lb->bottom()) return lb.get();
			}
			return nullptr;
		}
	} // namespace

	bool el_text::line_extent(const render_item* ri, pixel_t& top, pixel_t& bottom, bool* last)
	{
		pixel_t base;
		const line_box* line = line_of(ri, base);
		if(!line) return false;

		top = base + line->top();
		bottom = base + line->bottom();
		if(last) *last = line->get_last_text_part().get() == ri;
		return true;
	}

	el_text::text_span el_text::span_on_line(const render_item& ri, const position& pos, pixel_t x) const
	{
		pixel_t base;
		pixel_t left;
		pixel_t right;
		const line_box* line = line_of(&ri, base);
		if(!line || !line->text_extent(this, left, right)) return {pos.left(), pos.right()};

		position run(left + x, 0_px, right - left, 0_px);
		run.round();
		return {std::min(run.left(), pos.left()), std::max(run.right(), pos.right())};
	}

	void el_text::draw_placed(uint_ptr hdc, const std::string& text, uint_ptr font, web_color color, const position& pos,
	                          const position& doc_pos, bool white, const std::shared_ptr<render_item>& ri, const css_properties& css,
	                          const text_span& span) const
	{
		pixel_t limit;
		if(get_ellipsis_limit(doc_pos, pos, limit))
		{
			if(pos.left() >= limit)
			{
				return;
			}

			// under a pixel of overflow is rounding
			if(pos.right() > limit + 1_px)
			{
				if(!white)
				{
					draw_with_ellipsis(hdc, text, font, color, pos, limit, css, span);
				}
				return;
			}
		}

		if(ri && ri->m_clamp_ellipsis)
		{
			pixel_t line_right;
			if(get_line_right(ri, pos, line_right))
			{
				auto* container = get_document()->container();
				const std::string ellipsis = "\xE2\x80\xA6"; // U+2026
				pixel_t ew = container->text_width(ellipsis.c_str(), font);

				if(pos.right() + ew <= line_right + 1_px)
				{
					draw_text_run(hdc, text, font, color, pos, css, span);

					position epos = pos;
					epos.x = pos.right();
					epos.width = ew;
					draw_text_run(hdc, ellipsis, font, color, epos, css, {epos.left(), epos.right(), span.cut_y});
				}
				else
				{
					draw_with_ellipsis(hdc, text, font, color, pos, line_right, css, span);
				}

				return;
			}
		}

		draw_text_run(hdc, text, font, color, pos, css, span);
	}

	// in drawing coordinates
	bool el_text::get_line_right(const std::shared_ptr<render_item>& ri, const position& draw_pos, pixel_t& right) const
	{
		element::ptr block = parent();
		while(block && (block->css().get_display() == display_inline || block->css().get_display() == display_inline_text))
		{
			block = block->parent();
		}

		if(!block) return false;

		position doc_pos = ri->get_placement();
		position block_pos = block->get_placement();
		right = block_pos.right() + (draw_pos.x - doc_pos.x);
		return true;
	}

	// limit is in drawing coordinates
	bool el_text::get_ellipsis_limit(const position& doc_pos, const position& draw_pos, pixel_t& limit) const
	{
		element::ptr block = parent();
		while(block && (block->css().get_display() == display_inline || block->css().get_display() == display_inline_text))
		{
			block = block->parent();
		}

		if(!block || block->css().get_text_overflow() != text_overflow_ellipsis || block->css().get_overflow() == overflow_visible)
		{
			return false;
		}

		// placement is in document coordinates
		position block_pos = block->get_placement();
		limit = block_pos.right() + (draw_pos.x - doc_pos.x);
		return true;
	}

	namespace
	{
		// roughly UAX #50 Vertical_Orientation U and Tu
		bool upright_in_vertical(char32_t c)
		{
			if(c < 0x1100)
				return c == 0xA7 || c == 0xA9 || c == 0xAE || c == 0xB1 || c == 0xBC || c == 0xBD || c == 0xBE || c == 0xD7 || c == 0xF7;
			if(c <= 0x11FF) return true; // Hangul Jamo
			if((c >= 0x3008 && c <= 0x3011) || (c >= 0x3014 && c <= 0x301F) || c == 0x3030 || c == 0x30A0 || c == 0x30FC) return false;
			if(c >= 0x2E80 && c <= 0xA4CF) return true; // CJK radicals .. Yi
			if(c >= 0xA960 && c <= 0xA97F) return true;
			if(c >= 0xAC00 && c <= 0xD7FF) return true; // Hangul
			if(c >= 0xE000 && c <= 0xFAFF) return true; // private use, CJK compatibility
			if(c >= 0xFE10 && c <= 0xFE1F) return true;
			if(c >= 0xFE30 && c <= 0xFE4F) return true;
			if(c >= 0xFF00 && c <= 0xFFEF)
			{
				if(c == 0xFF08 || c == 0xFF09 || c == 0xFF0D || c == 0xFF1A || c == 0xFF1B || (c >= 0xFF1C && c <= 0xFF1E) || c == 0xFF3B ||
				   c == 0xFF3D || c == 0xFF3F || (c >= 0xFF5B && c <= 0xFF60) || c == 0xFFE3)
					return false;

				return c <= 0xFF60 || c >= 0xFFE0;
			}

			if(c >= 0x1F000 && c <= 0x1FAFF) return true; // emoji and symbols
			if(c >= 0x20000 && c <= 0x3FFFF) return true; // CJK extensions
			return (c >= 0x2600 && c <= 0x27BF) || (c >= 0x2460 && c <= 0x24FF) || (c >= 0x25A0 && c <= 0x25FF);
		}
	} // namespace

	// vertical text is laid out horizontally and drawn turned; false when nothing is upright
	static bool draw_vertical_text(document_container* container, uint_ptr hdc, const std::string& text, uint_ptr font, web_color color,
	                               const position& pos, const css_properties& css)
	{
		const bool all = css.get_text_orientation() == text_orientation_upright;
		auto cps = decode_utf8(text);

		// natively vertical scripts keep their own orientation
		auto vertical_script = [](char32_t c)
		{
			return (c >= 0x1800 && c <= 0x18AF) || (c >= 0xA840 && c <= 0xA87F) || (c >= 0x11660 && c <= 0x1167F);
		};

		auto up = [&](char32_t c)
		{
			return all ? c != ' ' && c != '\t' && !vertical_script(c) : upright_in_vertical(c);
		};

		if(!std::any_of(cps.begin(), cps.end(), [&](const code_point& cp) { return up(cp.c); })) return false;

		pixel_t x = pos.x;
		for(size_t i = 0; i < cps.size();)
		{
			const bool u = up(cps[i].c);
			size_t j = i;
			while(j < cps.size() && up(cps[j].c) == u)
				j++;

			if(!u)
			{
				std::string run = text.substr(cps[i].pos, (j < cps.size() ? cps[j].pos : text.size()) - cps[i].pos);
				position p = pos;
				p.x = x;
				p.width = container->text_width(run.c_str(), font);
				container->draw_text(hdc, run.c_str(), font, color, p);
				x += p.width;
			}
			else
			{
				for(size_t k = i; k < j; k++)
				{
					std::string ch = text.substr(cps[k].pos, cps[k].len);
					position p = pos;
					p.x = x;
					p.width = container->text_width(ch.c_str(), font);

					const double cx = (double) (float) (p.x + p.width / 2);
					const double cy = (double) (float) (p.y + p.height / 2);
					transform_matrix t = transform_matrix::translate(cx, cy) * transform_matrix::rotate(-3.14159265358979 / 2) *
					                     transform_matrix::translate(-cx, -cy);

					// vertical 、。 sit in the top right corner
					const char32_t c = cps[k].c;
					if(c == 0x3001 || c == 0x3002 || c == 0xFF0C || c == 0xFF0E)
					{
						const double d = (double) (float) p.width * 0.55;
						t = t * transform_matrix::translate(d, -d);
					}

					container->push_layer(hdc, 1.0f, &t, false);
					container->draw_text(hdc, ch.c_str(), font, color, p);
					container->pop_layer(hdc);
					x += p.width;
				}
			}

			i = j;
		}

		return true;
	}

	// the last shadow first, so the first is on top; blur sigma is half the radius
	void el_text::draw_shadows(uint_ptr hdc, const std::string& text, uint_ptr font, const position& pos, const css_properties& css,
	                           const text_span& span) const
	{
		const auto& shadows = css.get_text_shadows();
		if(shadows.empty()) return;

		auto* container = get_document()->container();
		const text_decorations& decorations = css.get_text_decorations();

		auto draw_one = [&](uint_ptr to, const css_text_shadow& shadow, const position& at)
		{
			const text_span moved{span.left + at.x - pos.x, span.right + at.x - pos.x, span.cut_y};
			if(decorations) draw_decorations(to, under_text, shadow.color, true, at, css, moved);
			container->draw_text(to, text.c_str(), font, shadow.color, at);
			if(decorations) draw_decorations(to, over_text, shadow.color, true, at, css, moved);
		};

		for(auto it = shadows.rbegin(); it != shadows.rend(); ++it)
		{
			position shifted = pos;
			shifted.x += it->x.calc_percent(0_px);
			shifted.y += it->y.calc_percent(0_px);

			pixel_t blur = it->blur.calc_percent(0_px);
			if(blur <= 0_px)
			{
				draw_one(hdc, *it, shifted);
				continue;
			}

			css_filter_function fn;
			fn.kind = css_filter_function::k_blur;
			fn.blur = css_length(static_cast<float>(blur.value()) / 2, css_units_px);
			css_filter filter = {fn};

			position bounds = shifted;
			bounds.x -= blur * 3_px;
			bounds.y -= blur * 3_px;
			bounds.width += blur * 6_px;
			bounds.height += blur * 6_px;
			if(decorations)
			{
				const pixel_t reach = text_decorations_reach(decorations);
				bounds.y -= reach;
				bounds.height += reach * 2_px;
			}

			// The shadow is the text, font, colour and blur and nothing else, so the container may keep it: the time
			// over YouTube's player was blurred again on every repaint of the controls. The key only spreads the
			// entries; the version says what is drawn.
			uint64_t version = std::hash<std::string>()(text);
			auto mix = [&version](uint64_t v)
			{
				version = (version ^ v) * 1099511628211ull;
			};

			mix(static_cast<uint64_t>(font));
			mix((uint64_t(it->color.red) << 24) | (uint64_t(it->color.green) << 16) | (uint64_t(it->color.blue) << 8) | it->color.alpha);

			float fb = static_cast<float>(blur);
			uint32_t bb = 0;
			memcpy(&bb, &fb, sizeof(bb));
			mix(bb);

			if(decorations)
			{
				mix(text_decorations_print(decorations));
				for(pixel_t v : {pos.width, span.left - pos.x, span.right - pos.x, span.cut_y})
				{
					const float place = v.value();
					uint32_t bits = 0;
					memcpy(&bits, &place, sizeof(bits));
					mix(bits);
				}
			}

			if(!version) version = 1;

			const void* key = reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(this) ^ (version & 0xfff0));
			filter_draw draw = filter_draw_clip;
			uint_ptr layer = container->push_filter(hdc, filter, bounds, key, version, draw);
			if(draw != filter_draw_none) draw_one(layer, *it, shifted);
			container->pop_filter(hdc, layer);
		}
	}

	// light text is darkened when backgrounds aren't printed
	static web_color print_economy_color(web_color color)
	{
		int dr = 255 - color.red;
		int dg = 255 - color.green;
		int db = 255 - color.blue;
		if(dr * dr + dg * dg + db * db > 65025) return color;

		float r = color.red / 255.0f;
		float g = color.green / 255.0f;
		float b = color.blue / 255.0f;
		float v = std::max(r, std::max(g, b));
		float k = v == 0 ? 0 : std::max(0.0f, (v - 0.33f) / v);

		color.red = (byte) (r * k * 255.99f);
		color.green = (byte) (g * k * 255.99f);
		color.blue = (byte) (b * k * 255.99f);
		return color;
	}

	void el_text::draw_decorations(uint_ptr hdc, int lines, web_color color, bool whole, const position& pos, const css_properties& css,
	                               const text_span& span) const
	{
		const document::ptr doc = get_document();
		const font_metrics& fm = css.get_font_metrics();

		decorated_box box;
		box.left = pos.left().value();
		box.right = pos.right().value();
		box.top = (pos.top() + fm.content_inset_top).value();
		box.baseline = (pos.bottom() - fm.descent).value();
		box.baseline_cut = span.cut_y.value();
		box.run_left = span.left.value();
		box.run_right = span.right.value();
		box.dpr = device_pixel_ratio();

		const bool economy = doc->print_economy() && css.get_print_color_adjust() != print_color_adjust_exact;
		const bool stroked = css.get_text_stroke_width().val() > 0;

		draw_text_decorations(*doc->container(), hdc, *css.get_text_decorations(), lines, box,
		                      [&](const text_decoration& decoration)
		                      {
								  if(whole) return color;
								  // color may be the selection's
								  if(decoration.color.is_current_color) return stroked ? css.current_decoration_color() : color;
								  return economy ? print_economy_color(decoration.color) : decoration.color;
							  });
	}

	void el_text::draw_text_run(uint_ptr hdc, const std::string& text, uint_ptr font, web_color color, const position& pos,
	                            const css_properties& css, const text_span& span) const
	{
		auto* container = get_document()->container();

		const bool mask = get_document()->text_mask_mode();
		if(!mask) draw_shadows(hdc, text, font, pos, css, span);

		if(get_document()->print_economy() && css.get_print_color_adjust() != print_color_adjust_exact)
		{
			color = print_economy_color(color);
		}

		const bool decorated = css.get_text_decorations() != nullptr;
		if(decorated) draw_decorations(hdc, under_text, color, mask, pos, css, span);

		if(css.vertical_direction() > 0 && css.get_writing_mode() != writing_mode_sideways_rl &&
		   css.get_text_orientation() < text_orientation_sideways)
		{
			bool turned = css.turned() != 0;
			if(!turned)
			{
				auto par = parent();
				auto ri = par ? par->get_render_item() : nullptr;
				turned = ri && ri->vertical_flow() != 0;
			}

			if(turned && draw_vertical_text(container, hdc, text, font, color, pos, css))
			{
				if(decorated) draw_decorations(hdc, over_text, color, mask, pos, css, span);
				return;
			}
		}

		if(color.alpha != 0) container->draw_text(hdc, text.c_str(), font, color, pos);

		const css_length& stroke = css.get_text_stroke_width();
		if(!stroke.is_predefined() && stroke.val() > 0 && !mask)
		{
			web_color line = css.get_text_stroke_color();
			if(line.is_current_color) line = css.get_color();
			pixel_t width = get_document()->to_pixels(stroke, css.get_font_metrics(), 0_px);

			if(line.alpha != 0 && width > 0_px) container->draw_text_stroke(hdc, text.c_str(), font, line, width, pos);
		}

		if(decorated) draw_decorations(hdc, over_text, color, mask, pos, css, span);
	}

	void el_text::draw_with_ellipsis(uint_ptr hdc, const std::string& text, uint_ptr font, web_color color, const position& pos,
	                                 pixel_t limit, const css_properties& css, const text_span& span) const
	{
		auto* container = get_document()->container();
		const std::string ellipsis = "\xE2\x80\xA6"; // U+2026
		pixel_t available = limit - pos.x - container->text_width(ellipsis.c_str(), font);

		std::vector<size_t> boundaries;
		for(size_t i = 1; i <= text.size(); i++)
		{
			if(i == text.size() || (static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) boundaries.push_back(i);
		}

		size_t lo = 0;
		size_t hi = boundaries.size();
		while(lo < hi)
		{
			size_t mid = (lo + hi + 1) / 2;
			if(container->text_width(text.substr(0, boundaries[mid - 1]).c_str(), font) <= available)
			{
				lo = mid;
			}
			else
			{
				hi = mid - 1;
			}
		}

		std::string truncated = (lo ? text.substr(0, boundaries[lo - 1]) : std::string()) + ellipsis;

		position shown = pos;
		if(css.get_text_decorations()) shown.width = container->text_width(truncated.c_str(), font);
		draw_text_run(hdc, truncated, font, color, shown, css, span);
	}
} // namespace yurba::html
