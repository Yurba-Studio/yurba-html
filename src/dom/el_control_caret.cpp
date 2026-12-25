#include "html.h"
#include "el_control.h"
#include "document.h"
#include "document_container.h"
#include "render_item.h"
#include "render_inline.h"
#include "line_box_internal.h"
#include <algorithm>
#include <cmath>

namespace yurba::html
{
	std::shared_ptr<element> el_control::text_box() const
	{
		if(m_text_stale) const_cast<el_control*>(this)->build_stale_text();

		for(const auto& child : m_children)
		{
			if(child->tag() == __tag_field_text_) return child;
		}

		return nullptr;
	}

	// a password shows a 3-byte dot per character
	static size_t to_display_offset(const el_control* ctl, size_t offset)
	{
		if(!ctl->is_password()) return offset;

		size_t chars = 0;
		for(size_t i = 0; i < offset && i < ctl->value().size(); i++)
		{
			if((static_cast<unsigned char>(ctl->value()[i]) & 0xC0) != 0x80) chars++;
		}

		return chars * 3;
	}

	static size_t from_display_offset(const el_control* ctl, size_t offset)
	{
		if(!ctl->is_password()) return offset;

		size_t chars = offset / 3;
		size_t i = 0;
		while(chars > 0 && i < ctl->value().size())
		{
			i++;
			while(i < ctl->value().size() && (static_cast<unsigned char>(ctl->value()[i]) & 0xC0) == 0x80)
				i++;

			chars--;
		}

		return i;
	}

	static pixel_t text_width(const el_control* ctl, const std::string& text)
	{
		if(text.empty()) return 0;

		auto doc = ctl->get_document();
		if(!doc || !doc->container()) return 0;

		return doc->container()->text_width(text.c_str(), ctl->css().get_font());
	}

	struct text_run
	{
			std::string text;
			position pos;
			bool laid_out;
	};

	// The text of a field is one text node, laid out in pieces: a word, a space, a tab, a line break. A run is one
	// piece with its place, so a caret, a selection and a click are found on the line the piece is on. The whole node
	// as one run put them all on the first line of a <textarea>.
	static void text_runs(const std::shared_ptr<element>& box, std::vector<text_run>& runs)
	{
		for(const auto& child : box->children())
		{
			if(child->tag() == __tag_placeholder_) continue;

			std::string text;
			child->get_text(text);

			auto ri = child->get_render_item();
			auto* first = ri ? ri->as_text() : nullptr;
			if(first && (first->has_piece() || first->is_fragment()))
			{
				struct part
				{
						size_t begin;
						size_t end;
						position pos;
				};

				std::vector<part> parts;
				for(const auto& weak : child->render_items())
				{
					auto item = weak.lock();
					auto* t = item ? item->as_text() : nullptr;
					if(!t || item->skip()) continue;

					if(const auto* pieces = t->line_pieces())
					{
						// a line item: a part per piece, as its own item gave
						for(const auto& p : *pieces)
						{
							const size_t pe = std::min<size_t>(p.end, text.size());
							if(p.skip || p.begin >= pe) continue;

							position place = item->placement_of(t->line_piece_pos(p));
							if(text[p.begin] == '\n' || place.height <= 0_px) continue;

							parts.push_back({p.begin, pe, place});
						}

						continue;
					}

					size_t b = t->is_fragment() ? t->m_frag_begin : t->has_piece() ? t->m_piece_begin : 0;
					size_t e = t->is_fragment() ? t->m_frag_end : t->has_piece() ? t->m_piece_end : text.size();
					e = std::min(e, text.size());
					if(b >= e) continue;

					// a line break is counted, not placed: the one that ends the text has a box without a height
					position place = item->get_placement();
					if(text[b] == '\n' || place.height <= 0_px) continue;

					parts.push_back({b, e, place});
				}

				std::stable_sort(parts.begin(), parts.end(), [](const part& a, const part& b) { return a.begin < b.begin; });

				size_t at = 0;

				// text between the pieces has no box (it is not laid out yet)
				auto gap = [&](size_t to)
				{
					if(to <= at) return;

					text_run run;
					run.text = text.substr(at, to - at);
					run.laid_out = false;
					runs.push_back(std::move(run));
					at = to;
				};

				for(const auto& p : parts)
				{
					if(p.begin < at) continue;

					gap(p.begin);

					text_run run;
					run.text = text.substr(p.begin, p.end - p.begin);
					run.pos = p.pos;
					run.laid_out = true;
					runs.push_back(std::move(run));
					at = p.end;
				}

				gap(text.size());
				continue;
			}

			text_run run;
			run.text = std::move(text);
			run.laid_out = ri != nullptr;
			if(ri) run.pos = ri->get_placement();
			runs.push_back(std::move(run));
		}
	}

	bool el_control::offset_rect(size_t offset, position& rc) const
	{
		auto box = text_box();
		if(!box) return false;

		auto box_ri = box->get_render_item();
		if(!box_ri) return false;

		position box_pos = box_ri->get_placement();
		std::vector<text_run> runs;
		text_runs(box, runs);

		size_t off = to_display_offset(this, offset);
		size_t start = 0;
		const text_run* prev = nullptr; // the last run with a box

		// a line of a multi-line field without text on it: the box is as tall as all the rows
		pixel_t line_h = box->css().line_height().computed_value;
		const font_metrics& fm = box->css().get_font_metrics();
		if(line_h <= 0_px) line_h = fm.height;

		// where the text's box would be
		pixel_t over;
		pixel_t under;
		leading_box(box->css().line_height(), fm, device_pixel_ratio(), over, under);
		auto empty_line = [&](pixel_t y)
		{
			return position(box_pos.x, y + over - (fm.height - fm.descent), 1, fm.height);
		};

		for(size_t i = 0; i < runs.size(); i++)
		{
			const text_run& run = runs[i];
			size_t len = run.text.size();
			if(off < start + len || (off == start + len && i + 1 == runs.size()))
			{
				// a line break has no box: the line of the caret is counted from the last piece that has one
				size_t breaks = (size_t) std::count(run.text.begin(), run.text.begin() + (off - start), '\n');
				if(run.laid_out && !breaks)
				{
					pixel_t w = text_width(this, run.text.substr(0, off - start));
					rc = position(run.pos.x + w, run.pos.y, 1, run.pos.height);
					return true;
				}

				if(run.laid_out) prev = &run;
				if(!prev && !multi_line()) break;

				if(!prev)
					rc = empty_line(box_pos.y + line_h * (float) breaks);
				else if(!breaks)
					rc = position(prev->pos.right(), prev->pos.y, 1, prev->pos.height);
				else
					rc = position(box_pos.x, prev->pos.y + line_h * (float) breaks, 1, prev->pos.height);

				return true;
			}

			start += len;
			if(run.laid_out) prev = &run;
		}

		if(multi_line())
		{
			// an empty field, or one that shows its placeholder: the first line, not the middle of the box
			rc = empty_line(box_pos.y);
			return true;
		}

		// an empty field: the inline box has no place of its own, the placeholder (or its no-break space) has one
		for(const auto& child : box->children())
		{
			if(child->tag() != __tag_placeholder_) continue;

			for(const auto& text : child->children())
			{
				for(const auto& weak : text->render_items())
				{
					auto item = weak.lock();
					if(!item || item->skip()) continue;

					position place = item->get_placement();
					if(place.height <= 0_px) continue;

					rc = position(place.x, place.y, 1, place.height);

					// the caret of a centered or right-aligned field is where typed text would start, not the placeholder
					auto ri = const_cast<el_control*>(this)->get_render_item();
					const auto align = css().get_text_align();
					if(ri && (align == text_align_center || align == text_align_right))
					{
						position content = ri->get_placement();
						rc.x = align == text_align_center ? content.x + content.width / 2 : content.right() - 1;
					}

					return true;
				}
			}
		}

		pixel_t h = css().get_font_metrics().height;
		if(h <= 0_px || h > box_pos.height) h = box_pos.height;
		rc = position(box_pos.x, box_pos.y + (box_pos.height - h) / 2, 1, h);
		return true;
	}

	size_t el_control::offset_from_point(pixel_t x, pixel_t y) const
	{
		auto box = text_box();
		if(!box) return 0;

		std::vector<text_run> runs;
		text_runs(box, runs);

		size_t start = 0;
		size_t best_start = 0;
		const text_run* best = nullptr;
		pixel_t best_dy = 0;
		pixel_t best_dx = 0;
		if(auto box_ri = multi_line() ? box->get_render_item() : nullptr)
		{
			// a click on a line without text: no piece is there to take it, the place is after the break before it
			pixel_t line_h = box->css().line_height().computed_value;
			if(line_h <= 0_px) line_h = css().get_font_metrics().height;

			const pixel_t top = box_ri->get_placement().y;
			const text_run* prev = nullptr;
			size_t at = 0;

			for(size_t i = 0; i < runs.size() && line_h > 0_px; i++)
			{
				const text_run& run = runs[i];

				if(run.laid_out)
					prev = &run;
				else
				{
					const pixel_t base = prev ? prev->pos.y : top;
					if(!prev && !run.text.empty() && run.text[0] == '\n' && y < top + line_h) return 0;

					size_t breaks = 0;
					for(size_t j = 0; j < run.text.size(); j++)
					{
						if(run.text[j] != '\n') continue;

						breaks++;
						const bool empty = j + 1 < run.text.size() ? run.text[j + 1] == '\n' : i + 1 == runs.size();
						const pixel_t line = base + line_h * (float) breaks;
						if(empty && y >= line && (y < line + line_h || (i + 1 == runs.size() && j + 1 == run.text.size())))
							return from_display_offset(this, at + j + 1);
					}
				}

				at += run.text.size();
			}
		}

		for(const auto& run : runs)
		{
			if(run.laid_out && run.text != "\n")
			{
				pixel_t dy = y < run.pos.y ? run.pos.y - y : (y >= run.pos.bottom() ? y - run.pos.bottom() + 1 : 0_px);
				pixel_t dx = x < run.pos.x ? run.pos.x - x : (x > run.pos.right() ? x - run.pos.right() : 0_px);
				if(!best || dy < best_dy || (dy == best_dy && dx < best_dx))
				{
					best = &run;
					best_dy = dy;
					best_dx = dx;
					best_start = start;
				}
			}

			start += run.text.size();
		}

		if(!best) return 0;

		size_t off = 0;
		pixel_t prev = 0;
		const std::string& t = best->text;
		while(off < t.size())
		{
			size_t next = off + 1;
			while(next < t.size() && (static_cast<unsigned char>(t[next]) & 0xC0) == 0x80)
				next++;

			pixel_t w = text_width(this, t.substr(0, next));
			if(x < best->pos.x + (prev + w) / 2) break;

			prev = w;
			off = next;
		}

		return from_display_offset(this, best_start + off);
	}

	bool el_control::caret_rect(position& rc) const
	{
		if(!is_text_field()) return false;
		return offset_rect(m_caret, rc);
	}

	bool el_control::selected_text_bytes(size_t& start, size_t& end) const
	{
		if(!is_text_field() || !has_selection()) return false;

		size_t a;
		size_t b;
		selection(a, b);
		start = to_display_offset(this, a);
		end = to_display_offset(this, b);
		return start < end;
	}

	void el_control::selection_rects(position::vector& rects) const
	{
		rects.clear();
		if(!has_selection()) return;

		size_t start;
		size_t end;
		selection(start, end);

		auto box = text_box();
		if(!box) return;

		std::vector<text_run> runs;
		text_runs(box, runs);

		size_t sel_start = to_display_offset(this, start);
		size_t sel_end = to_display_offset(this, end);
		size_t off = 0;

		for(const auto& run : runs)
		{
			size_t len = run.text.size();

			if(run.laid_out && run.text != "\n" && off < sel_end && off + len > sel_start)
			{
				size_t from = std::max(off, sel_start) - off;
				size_t to = std::min(off + len, sel_end) - off;
				pixel_t x1 = text_width(this, run.text.substr(0, from));
				pixel_t x2 = text_width(this, run.text.substr(0, to));

				position rc(run.pos.x + x1, run.pos.y, x2 - x1, run.pos.height);
				if(!rects.empty() && rects.back().y == rc.y && rects.back().height == rc.height && rects.back().right() >= rc.x - 1)
				{
					rects.back().width = rc.right() - rects.back().x;
				}
				else
				{
					rects.push_back(rc);
				}
			}

			off += len;
		}
	}

	bool el_control::padding_box(position& rc) const
	{
		auto ri = const_cast<el_control*>(this)->get_render_item();
		if(!ri) return false;

		position p = ri->get_placement();
		const auto& pad = ri->get_paddings();
		rc = position(p.x - pad.left, p.y - pad.top, p.width + pad.width(), p.height + pad.height());
		return true;
	}

	void el_control::set_caret_from_point(pixel_t x, pixel_t y, bool extend)
	{
		if(!is_text_field()) return;
		move_caret(offset_from_point(x, y), extend);
	}

	bool el_control::scroll_to_caret()
	{
		if(!is_text_field()) return false;

		if(multi_line())
		{
			auto doc = get_document();
			if(!doc) return false;

			doc->ensure_layout();

			auto ri = get_render_item();
			position rc;
			if(!ri || !ri->get_scroll_view() || !offset_rect(m_caret, rc)) return false;

			position content = ri->get_placement();
			pixel_t dy = 0_px;

			if(rc.y < content.y)
				dy = rc.y - content.y;
			else if(rc.bottom() > content.bottom())
				dy = rc.bottom() - content.bottom();

			return dy != 0_px && ri->v_scroll(dy) != 0_px;
		}

		auto doc = get_document();
		if(!doc) return false;

		doc->ensure_layout();

		auto ri = get_render_item();
		auto box = text_box();
		if(!ri || !box) return false;

		auto box_ri = box->get_render_item();
		if(!box_ri) return false;

		position content = ri->get_placement();
		position rc;
		if(!offset_rect(m_caret, rc)) return false;

		pixel_t scroll = m_scroll;
		if(rc.x < content.x)
		{
			scroll -= content.x - rc.x;
		}
		else if(rc.x + 1 > content.right())
		{
			scroll += rc.x + 1 - content.right();
		}

		pixel_t text_w = box_ri->get_placement().width;
		if(scroll > 0_px && text_w - scroll < content.width) scroll = std::max(pixel_t(0), text_w - content.width);
		if(scroll < 0_px) scroll = 0_px;
		if(scroll == m_scroll) return false;

		m_scroll = scroll;
		if(auto tag = std::dynamic_pointer_cast<html_tag>(box))
		{
			tag->update_presentational_hint(_margin_left_, "-" + std::to_string((float) m_scroll) + "px");
			doc->refresh_style(box, true);
		}

		return true;
	}
} // namespace yurba::html
