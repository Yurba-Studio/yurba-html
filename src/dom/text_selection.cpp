#include "html.h"
#include "text_selection_internal.h"
#include "document_container.h"
#include "el_control.h"
#include "render_item.h"
#include "render_inline.h"
#include "utf8_strings.h"
#include <algorithm>
#include <cwctype>

namespace yurba::html
{
	bool document::text_position_at(pixel_t x, pixel_t y, element::ptr& el, size_t& offset, const element::ptr& within) const
	{
		std::vector<text_run> runs;
		collect_runs(within ? within : m_root, runs);

		const text_run* best = nullptr;
		pixel_t best_dy = 0;
		pixel_t best_dx = 0;
		for(const auto& run : runs)
		{
			const position box = run_box(run);
			pixel_t dy = y < box.y ? box.y - y : (y >= box.bottom() ? y - box.bottom() + 1 : 0_px);
			pixel_t dx = x < box.x ? box.x - x : (x > box.right() ? x - box.right() : 0_px);

			if(!best || dy < best_dy || (dy == best_dy && dx < best_dx))
			{
				best = &run;
				best_dy = dy;
				best_dx = dx;
			}
		}

		if(!best) return false;

		el = best->el;
		offset = 0;

		pixel_t prev = 0;
		pixel_t local_x = x;
		pixel_t local_y = y;
		if(best->transformed) unmap_point(best->xform, local_x, local_y);

		if(best->rtl) local_x = best->pos.x + best->pos.right() - local_x;

		const std::string& t = best->text;
		while(offset < t.size())
		{
			size_t next = next_char_of(t, offset);
			pixel_t w = width_of(m_container, *best, next);
			if(local_x < best->pos.x + (prev + w) / 2) break;

			prev = w;
			offset = next;
		}

		offset += best->base;
		return true;
	}

	bool document::caret_rect(const element::ptr& el, size_t offset, position& rc) const
	{
		if(!el) return false;

		if(el->is_text())
		{
			if(text_caret(m_container, el, offset, rc)) return true;

			auto parent = el->parent();
			if(!parent) return false;

			size_t index = 0;
			for(const auto& c : parent->children())
			{
				if(c == el) break;
				index++;
			}

			return caret_rect(parent, index, rc);
		}

		const auto& kids = el->children();

		// ::before is skipped: an editor's placeholder is often a ::before float
		if(offset > 0 && offset <= kids.size())
		{
			auto prev = *std::next(kids.begin(), (ptrdiff_t) offset - 1);

			std::string t;
			if(prev->is_text()) prev->get_text(t);
			if(prev->is_text() && !t.empty() && caret_rect(prev, t.size(), rc)) return true;

			if(!prev->is_text() && prev->tag() != _br_ && !generated(prev))
			{
				if(auto ri = prev->get_render_item())
				{
					position p = ri->get_placement();
					rc = position(p.right(), p.y, 1, p.height);
					return true;
				}
			}
		}

		if(offset < kids.size())
		{
			auto child = *std::next(kids.begin(), (ptrdiff_t) offset);

			// not caret_rect: a text node without a box would recurse back here
			if(child->is_text() && text_caret(m_container, child, 0, rc)) return true;
			if(generated(child) && offset + 1 < kids.size()) return caret_rect(el, offset + 1, rc);

			if(auto ri = generated(child) ? nullptr : child->get_render_item())
			{
				position p = ri->get_placement();
				pixel_t h = el->css().line_height().computed_value;
				rc = position(p.x, p.y, 1, child->tag() == _br_ ? std::max(h, p.height) : p.height);
				if(rc.height <= 0_px) rc.height = h > 0_px ? h : el->css().get_font_size() * 1.2f;
				return true;
			}
		}

		auto ri = el->get_render_item();
		if(!ri) return false;

		position p = ri->get_placement();
		pixel_t h = el->css().line_height().computed_value;
		if(h <= 0_px) h = el->css().get_font_size() * 1.2f;

		rc = position(p.x, p.y, 1, std::min(h, std::max(p.height, h)));
		return true;
	}

	bool document::is_text_at(const element::ptr& el, pixel_t x, pixel_t y) const
	{
		if(!el || el->css().get_user_select() == user_select_none) return false;

		for(const auto& child : el->children())
		{
			if(!child->is_text() || child->is_space()) continue;

			for(const auto& weak : child->render_items())
			{
				auto ri = weak.lock();
				if(!ri || ri->skip()) continue;

				auto* t = ri->as_text();
				const auto* pieces = t ? t->line_pieces() : nullptr;
				if(pieces)
				{
					position line = ri->get_placement();
					if(y < line.y || y >= line.bottom()) continue;

					for(const auto& p : *pieces)
					{
						if(p.skip || p.kind != render_text::piece_word) continue;

						position pos = ri->placement_of(t->line_piece_pos(p));
						if(x >= pos.x && x < pos.right()) return true;
					}

					continue;
				}

				if(ri->is_space()) continue;

				position pos = ri->get_placement();
				if(x >= pos.x && x < pos.right() && y >= pos.y && y < pos.bottom()) return true;
			}
		}

		return false;
	}

	void document::range_rects(const text_range& range, position::vector& rects, std::vector<element::ptr>* texts) const
	{
		rects.clear();
		if(!range.start_el || !range.end_el) return;

		// Only the runs under the nearest common ancestor of the ends, with its ancestors' clip, visibility and
		// transforms: collecting the whole page took ~20 ms per Range.getClientRects() on a long article. Text with
		// user-select: none has its rectangles too, as in Chrome: YouTube's player is so, and a range over a menu
		// label of it measured nothing.
		std::vector<element::ptr> up_start;
		std::vector<element::ptr> up_end;
		for(auto e = range.start_el; e; e = e->parent())
			up_start.push_back(e);

		for(auto e = range.end_el; e; e = e->parent())
			up_end.push_back(e);

		std::vector<text_run> runs;
		if(up_start.back() != m_root || up_end.back() != m_root)
		{
			collect_runs(m_root, runs, nullptr, true, transform_matrix(), false, true);
			client_rects(m_container, runs, range, rects, texts);
			return;
		}

		size_t common = 0; // from the root: up_start[size - 1 - common] is the deepest shared one
		while(common + 1 < up_start.size() && common + 1 < up_end.size() &&
		      up_start[up_start.size() - 2 - common] == up_end[up_end.size() - 2 - common])
			common++;

		const position* clip = nullptr;
		position clip_box;
		bool visible = true;
		bool transformed = false;
		transform_matrix xform;
		for(size_t i = 0; i < common; i++)
		{
			if(!enter_element(up_start[up_start.size() - 1 - i], clip_box, clip, visible, xform, transformed, true)) return;
		}

		collect_runs(up_start[up_start.size() - 1 - common], runs, clip, visible, xform, transformed, true);
		client_rects(m_container, runs, range, rects, texts);
	}

	void document::page_text(std::vector<page_text_run>& out, const element::ptr& within) const
	{
		out.clear();

		std::vector<text_run> runs;
		collect_runs(within ? within : m_root, runs, nullptr, true, transform_matrix(), false, true);

		out.reserve(runs.size());
		for(auto& r : runs)
		{
			if(r.unplaced) continue;

			page_text_run p;
			p.el = r.el;
			p.base = r.base;
			p.text = std::move(r.text);
			p.box = run_box(r);
			p.layout = r.pos;
			p.font = r.font;
			p.space = r.space;
			out.push_back(std::move(p));
		}
	}

	position document::page_text_box(const page_text_run& run, size_t from, size_t to) const
	{
		to = std::min(to, run.text.size());
		from = std::min(from, to);

		auto width = [&](size_t bytes) -> pixel_t
		{
			if(bytes == 0) return 0;
			if(bytes >= run.text.size()) return run.layout.width;
			return m_container->text_width(run.text.substr(0, bytes).c_str(), run.font);
		};

		pixel_t x1 = width(from);
		pixel_t x2 = width(to);

		if(run.layout.width <= 0_px || (run.box.x == run.layout.x && run.box.width == run.layout.width))
			return position(run.box.x + x1, run.box.y, x2 - x1, run.box.height);

		// transformed: scale to the drawn box
		float k = (float) run.box.width / (float) run.layout.width;
		return position(run.box.x + pixel_t((float) x1 * k), run.box.y, pixel_t((float) (x2 - x1) * k), run.box.height);
	}

	position document::range_box(const text_range& range) const
	{
		position::vector rects;
		range_rects(range, rects);

		position box;
		bool first = true;
		for(const auto& rc : rects)
		{
			if(first)
			{
				box = rc;
				first = false;
			}
			else
			{
				pixel_t r = std::max(box.right(), rc.right());
				pixel_t b = std::max(box.bottom(), rc.bottom());

				box.x = std::min(box.x, rc.x);
				box.y = std::min(box.y, rc.y);
				box.width = r - box.x;
				box.height = b - box.y;
			}
		}

		return box;
	}

	std::string document::range_text(const text_range& range) const
	{
		std::vector<text_run> runs;
		collect_runs(m_root, runs);

		size_t from;
		size_t from_off;
		size_t to;
		size_t to_off;
		if(!order_range(runs, range, from, from_off, to, to_off)) return {};

		std::string out;
		const text_run* prev = nullptr;
		for(size_t i = from; i <= to; i++)
		{
			const text_run& run = runs[i];
			size_t a = i == from ? from_off : 0;
			size_t b = i == to ? to_off : run.text.size();
			if(a >= b) continue;

			if(prev)
			{
				if(!same_line(prev->pos, run.pos))
				{
					while(!out.empty() && out.back() == ' ')
						out.pop_back();

					out += '\n';
				}
				else if(run.pos.x > prev->pos.right() + 1 && !out.empty() && out.back() != ' ' && run.text[a] != ' ')
				{
					out += ' ';
				}
			}

			std::string part = run.text.substr(a, b - a);
			for(auto& c : part)
			{
				if(c == '\n' || c == '\r' || c == '\t') c = ' ';
			}

			if(!out.empty() && out.back() == ' ' && part == " ") continue;

			out += part;
			prev = &run;
		}

		while(!out.empty() && out.back() == ' ')
			out.pop_back();

		return out;
	}

	// What a selection paints: its text's lines are selected as high as the line boxes, with a space's width more at
	// their ends, and an image on them is tinted. So the box of its runs goes the whole width of the page and from
	// the top of its first lines to the bottom of its last.
	static position selection_paint_box(document& doc, const text_range& range, const position& runs_box)
	{
		if(runs_box.empty()) return runs_box;

		pixel_t top = runs_box.y;
		pixel_t bottom = runs_box.bottom();
		for(const auto& el : {range.start_el, range.end_el})
		{
			if(!el) continue;

			for(const auto& weak : el->render_items())
			{
				auto ri = weak.lock();

				pixel_t t;
				pixel_t b;
				if(ri && el_text::line_extent(ri.get(), t, b))
				{
					top = std::min(top, t);
					bottom = std::max(bottom, b);
				}
			}
		}

		const pixel_t width = std::max(doc.width(), runs_box.right());
		return position(0_px, top, width, bottom - top);
	}

	bool document::set_selection(const text_range& range, const std::function<void(const position&)>& redraw_box)
	{
		// the boxes need a layout: script sets the selection without one, and the next frame repaints
		if(!redraw_box)
		{
			m_selection = range;
			m_selection_version++;
			return true;
		}

		position before = selection_paint_box(*this, m_selection, range_box(m_selection));

		m_selection = range;
		m_selection_version++;

		position after = selection_paint_box(*this, m_selection, range_box(m_selection));

		if(!before.empty()) redraw_box(before);
		if(!after.empty()) redraw_box(after);

		return !before.empty() || !after.empty();
	}

	bool document::clear_selection(const std::function<void(const position&)>& redraw_box)
	{
		m_text_selecting = false;

		if(m_selection.empty())
		{
			if(m_selection.start_el) m_selection_version++;
			m_selection = text_range();
			return false;
		}

		return set_selection(text_range(), redraw_box);
	}

	bool document::select_all(const std::function<void(const position&)>& redraw_box)
	{
		std::vector<text_run> runs;
		collect_runs(m_root, runs);

		if(runs.empty()) return false;

		text_range range;
		range.start_el = runs.front().el;
		range.start = 0;
		range.end_el = runs.back().el;
		range.end = runs.back().base + runs.back().text.size();

		return set_selection(range, redraw_box);
	}

	bool document::on_lbutton_dblclick(pixel_t x, pixel_t y, const std::function<void(const position&)>& redraw_box)
	{
		if(!m_root || !m_root_render) return false;

		if(auto ctl = dynamic_cast<el_control*>(m_focused.get()))
		{
			if(ctl->is_list_box()) return false;

			if(ctl->is_text_field())
			{
				const std::string& v = ctl->value();
				size_t pos = ctl->caret();
				size_t a = pos;
				size_t b = pos;

				auto word = [](unsigned char c)
				{
					return c > ' ' && !strchr("!\"#$%&'()*+,-./:;<=>?@[\\]^`{|}~", c);
				};

				while(a > 0 && word(v[a - 1]))
					a--;

				while(b < v.size() && word(v[b]))
					b++;

				position before = caret_box();
				ctl->set_selection(a, b);
				if(!before.empty() && redraw_box) redraw_box(before);

				return true;
			}

			return false;
		}

		element::ptr el;
		size_t offset;
		if(!text_position_at(x, y, el, offset)) return false;

		std::string text;
		el->get_text(text);
		if(text.empty()) return false;

		// the character under the point: the caret offset is the nearest edge, which may be its right one
		offset = std::min(offset, text.size());
		if(offset > 0)
		{
			position rc;
			if(offset == text.size() || (caret_rect(el, offset, rc) && rc.x > x)) offset = prev_char_of(text, offset);
		}

		size_t a;
		size_t b;

		word_at(text, offset, a, b);

		text_range range;
		range.start_el = range.end_el = el;
		range.start = a;
		range.end = b;

		m_text_selecting = false;
		return set_selection(range, redraw_box);
	}

	bool document::on_lbutton_tripleclick(pixel_t x, pixel_t y, const std::function<void(const position&)>& redraw_box)
	{
		if(!m_root || !m_root_render) return false;

		if(auto ctl = dynamic_cast<el_control*>(m_focused.get()))
		{
			if(!ctl->is_text_field()) return false;

			position before = caret_box();
			ctl->set_selection(0, ctl->value().size());
			if(!before.empty() && redraw_box) redraw_box(before);

			return true;
		}

		element::ptr el;
		size_t offset;
		if(!text_position_at(x, y, el, offset)) return false;

		// the paragraph: the text of the nearest block, up to the start of what follows it (so its last line end
		// is selected too, and the text gets its line breaks, as in Chrome)
		element::ptr block = el->parent();
		while(block && block->parent() && is_one_of(block->css().get_display(), display_inline, display_inline_text, display_contents))
			block = block->parent();

		if(!block) return false;

		std::vector<text_run> runs;
		collect_runs(m_root, runs);

		auto inside = [&](const element::ptr& node)
		{
			for(auto e = node; e; e = e->parent())
			{
				if(e == block) return true;
			}

			return false;
		};

		size_t first = runs.size();
		size_t last = runs.size();
		for(size_t i = 0; i < runs.size(); i++)
		{
			if(!inside(runs[i].el)) continue;

			if(first == runs.size()) first = i;
			last = i;
		}

		if(first == runs.size()) return false;

		text_range range;
		range.start_el = runs[first].el;
		range.start = runs[first].base;

		if(last + 1 < runs.size())
		{
			range.end_el = runs[last + 1].el;
			range.end = runs[last + 1].base;
		}
		else
		{
			range.end_el = runs[last].el;
			range.end = runs[last].base + runs[last].text.size();
		}

		m_text_selecting = false;
		return set_selection(range, redraw_box);
	}

	static char32_t fold_case(char32_t ch)
	{
		// wint_t is 16-bit on Windows
		return ch < 0x10000 ? (char32_t) towlower((wint_t) ch) : ch;
	}

	std::vector<text_range> document::find_text(const std::string& query, bool case_sensitive) const
	{
		std::vector<text_range> ret;
		if(query.empty() || !m_root) return ret;

		std::vector<text_run> runs;
		collect_runs(m_root, runs);

		struct origin
		{
				size_t run;
				size_t offset;
		};

		std::u32string text;
		std::vector<origin> origins;
		const text_run* prev = nullptr;
		for(size_t i = 0; i < runs.size(); i++)
		{
			const text_run& run = runs[i];

			if(prev && (!same_line(prev->pos, run.pos) || run.pos.x > prev->pos.right() + 1))
			{
				if(text.empty() || text.back() != U' ')
				{
					text += U' ';
					origins.push_back({i, run.base});
				}
			}

			int index = 0;
			while(index < (int) run.text.size())
			{
				size_t at = (size_t) index;
				char32_t ch = read_utf8_char(run.text, index);

				// read_utf8_char stops at a NUL byte
				if(index == (int) at) index++;

				if(ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
				if(ch == ' ' && !text.empty() && text.back() == U' ') continue;

				text += case_sensitive ? ch : fold_case(ch);
				origins.push_back({i, at + run.base});
			}

			prev = &run;
		}

		std::u32string q = static_cast<const char32_t*>(utf8_to_utf32(query.c_str()));
		if(!case_sensitive)
		{
			for(auto& ch : q)
				ch = fold_case(ch);
		}

		// a space matches any whitespace run
		std::u32string qq;
		for(char32_t ch : q)
		{
			if(ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
			if(ch == ' ' && !qq.empty() && qq.back() == U' ') continue;

			qq += ch;
		}

		if(qq.empty()) return ret;

		size_t pos = 0;
		while((pos = text.find(qq, pos)) != std::u32string::npos)
		{
			size_t last = pos + qq.size() - 1;

			text_range range;
			range.start_el = runs[origins[pos].run].el;
			range.start = origins[pos].offset;
			range.end_el = runs[origins[last].run].el;
			const text_run& end_run = runs[origins[last].run];
			range.end = end_run.base + next_char_of(end_run.text, origins[last].offset - end_run.base);

			ret.push_back(range);
			pos += qq.size();
		}

		return ret;
	}

	// the next node in document order
	static element::ptr next_in_order(const element::ptr& el)
	{
		if(!el->children().empty()) return el->children().front();

		for(auto e = el; e;)
		{
			auto p = e->parent();
			if(!p) return nullptr;

			const auto& siblings = p->children();
			auto it = std::find(siblings.begin(), siblings.end(), e);
			if(it != siblings.end() && ++it != siblings.end()) return *it;

			e = p;
		}

		return nullptr;
	}

	void document::set_find_matches(const std::vector<text_range>& matches, int current)
	{
		m_find_matches = matches;
		m_find_current = current;

		// painted by each text node (el_text::draw): its own part of each match
		m_find_paint.clear();
		m_find_vertical = false;

		for(size_t i = 0; i < matches.size(); i++)
		{
			const auto& r = matches[i];
			if(r.empty()) continue;

			const bool cur = (int) i == current;

			auto add = [&](const element::ptr& el, size_t a, size_t b)
			{
				m_find_paint[el.get()].push_back(text_mark{a, b, cur});

				auto p = el->parent();
				if(p && p->css().vertical_direction() != 0) m_find_vertical = true;
			};

			if(r.start_el == r.end_el)
			{
				add(r.start_el, std::min(r.start, r.end), std::max(r.start, r.end));
				continue;
			}

			add(r.start_el, r.start, SIZE_MAX);

			int steps = 0;
			for(auto n = next_in_order(r.start_el); n && n != r.end_el && steps < 100000; n = next_in_order(n), steps++)
			{
				if(n->is_text()) add(n, 0, SIZE_MAX);
			}

			add(r.end_el, 0, r.end);
		}
	}
} // namespace yurba::html
