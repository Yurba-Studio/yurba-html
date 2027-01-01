#include "html.h"
#include "text_selection_internal.h"
#include "document_container.h"
#include "el_control.h"
#include "render_item.h"
#include "render_inline.h"
#include "utf8_strings.h"
#include <algorithm>
#include <cmath>

namespace yurba::html
{
	namespace text_selection_detail
	{
		position map_rect(const transform_matrix& m, const position& p)
		{
			const double cx[4] = {(double) (float) p.x, (double) (float) p.right(), (double) (float) p.x, (double) (float) p.right()};
			const double cy[4] = {(double) (float) p.y, (double) (float) p.y, (double) (float) p.bottom(), (double) (float) p.bottom()};

			double xs[4];
			double ys[4];
			for(int i = 0; i < 4; i++)
			{
				xs[i] = m.a * cx[i] + m.c * cy[i] + m.e;
				ys[i] = m.b * cx[i] + m.d * cy[i] + m.f;
			}

			double x0 = *std::min_element(xs, xs + 4);
			double x1 = *std::max_element(xs, xs + 4);
			double y0 = *std::min_element(ys, ys + 4);
			double y1 = *std::max_element(ys, ys + 4);

			return position(pixel_t((float) x0), pixel_t((float) y0), pixel_t((float) (x1 - x0)), pixel_t((float) (y1 - y0)));
		}

		position run_box(const text_run& run)
		{
			return run.transformed ? map_rect(run.xform, run.pos) : run.pos;
		}

		position run_box(const text_run& run, const position& box)
		{
			return run.transformed ? map_rect(run.xform, box) : box;
		}

		bool unmap_point(const transform_matrix& m, pixel_t& x, pixel_t& y)
		{
			double det = m.a * m.d - m.b * m.c;
			if(std::abs(det) < 1e-9) return false;

			double px = (double) (float) x - m.e;
			double py = (double) (float) y - m.f;
			x = pixel_t((float) ((m.d * px - m.c * py) / det));
			y = pixel_t((float) ((-m.b * px + m.a * py) / det));

			return true;
		}

		bool enter_element(const element::ptr& el, position& clip_box, const position*& clip, bool& visible, transform_matrix& xform,
		                   bool& transformed, bool all)
		{
			if(el->is_comment()) return false;
			if(dynamic_cast<el_control*>(el.get())) return false;

			const auto& css = el->css();
			if(css.get_display() == display_none) return false;
			if(css.get_opacity() <= 0) return false;
			if(!all && css.get_user_select() == user_select_none) return false;

			visible = css.get_visibility() == visibility_visible;

			if(css.get_overflow() != overflow_visible)
			{
				if(auto ri = el->get_render_item())
				{
					position p = ri->get_placement();
					const auto& pad = ri->get_paddings();
					position box(p.x - pad.left, p.y - pad.top, p.width + pad.width(), p.height + pad.height());

					if(clip) box = box.intersect(*clip);
					clip_box = box;
					clip = &clip_box;
				}
			}

			// transform doesn't apply to a non-replaced inline box
			const css_transform& tr = css.get_transform();
			if(!tr.empty() && css.get_display() != display_inline)
			{
				if(auto ri = el->get_render_item())
				{
					position box = ri->border_box_placement();
					double ox = (double) (float) (box.x + css.get_transform_origin_x().calc_percent(box.width));
					double oy = (double) (float) (box.y + css.get_transform_origin_y().calc_percent(box.height));

					xform = xform * (transform_matrix::translate(ox, oy) * transform_to_matrix(tr, box.width, box.height) *
					                 transform_matrix::translate(-ox, -oy));
					transformed = true;
				}
			}

			return true;
		}

		void collect_runs(const element::ptr& el, std::vector<text_run>& runs, const position* clip, bool visible,
		                  const transform_matrix& xform, bool transformed, bool all)
		{
			if(!el) return;

			if(el->is_text())
			{
				if(!visible) return;

				auto ri = el->get_render_item();
				if(!ri) return;

				auto parent = el->parent();
				if(!parent) return;

				text_run run;
				run.el = el;
				el->get_text(run.text);

				if(run.text.empty()) return;

				run.font = parent->css().get_font();

				auto* first = ri->as_text();
				if(ri->text_fragment() || (first && first->has_piece()))
				{
					// overflow-wrap fragments come last, hence the sort
					const std::string all = run.text;
					std::vector<text_run> parts;

					for(const auto& weak : el->render_items())
					{
						auto fri = weak.lock();
						auto* t = fri ? fri->as_text() : nullptr;
						if(!t || fri->skip()) continue;

						if(const auto* pieces = t->line_pieces())
						{
							// a line item: a run per piece, as its own item gave
							for(const auto& p : *pieces)
							{
								if(p.skip || p.begin >= all.size()) continue;

								text_run part;
								part.el = el;
								part.font = run.font;
								part.base = p.begin;
								part.text = all.substr(p.begin, std::min<size_t>(p.end, all.size()) - p.begin);
								part.pos = fri->placement_of(t->line_piece_pos(p));
								part.space = p.kind != render_text::piece_word;
								part.xform = xform;
								part.transformed = transformed;

								if(part.pos.width <= 0_px && part.text != " ") continue;
								if(clip && !part.pos.does_intersect(clip)) continue;

								parts.push_back(std::move(part));
							}

							continue;
						}

						size_t b = t->is_fragment() ? t->m_frag_begin : t->has_piece() ? t->m_piece_begin : 0;
						size_t e = t->is_fragment() ? t->m_frag_end : t->has_piece() ? t->m_piece_end : all.size();
						if(b >= all.size()) continue;

						text_run part;
						part.el = el;
						part.font = run.font;
						part.base = b;
						part.text = all.substr(b, std::min(e, all.size()) - b);
						part.pos = fri->get_placement();
						part.space = fri->is_space();
						part.rtl = t->m_rtl;
						part.xform = xform;
						part.transformed = transformed;

						if(t->is_fragment() && (t->m_frag_flags & render_text::frag_show_hyphen) &&
						   !(t->m_frag_flags & render_text::frag_hyphen_outside))
							part.pos.width -= t->m_hyphen_width;

						if(part.pos.width <= 0_px && part.text != " ") continue;
						if(clip && !part.pos.does_intersect(clip)) continue;

						parts.push_back(std::move(part));
					}

					std::stable_sort(parts.begin(), parts.end(), [](const text_run& a, const text_run& b) { return a.base < b.base; });

					for(auto& part : parts)
						runs.push_back(std::move(part));

					return;
				}

				run.space = el->is_space();
				run.rtl = first && first->m_rtl;
				run.pos = ri->get_placement();
				run.xform = xform;
				run.transformed = transformed;

				if(run.pos.width <= 0_px && run.text != " ") return;
				if(clip && !run.pos.does_intersect(clip)) return;

				runs.push_back(std::move(run));
				return;
			}

			position box;
			transform_matrix child_xform = xform;
			bool child_transformed = transformed;
			if(!enter_element(el, box, clip, visible, child_xform, child_transformed, all)) return;

			for(const auto& child : el->children())
			{
				const size_t count = runs.size();
				collect_runs(child, runs, clip, visible, child_xform, child_transformed, all);
				if(!all || runs.size() != count || !child->is_text()) continue;

				text_run run;
				run.el = child;
				run.unplaced = true;
				runs.push_back(std::move(run));
			}
		}

		void collect_runs(const element::ptr& el, std::vector<text_run>& runs)
		{
			collect_runs(el, runs, nullptr, true, transform_matrix(), false);
		}

		pixel_t width_of(document_container* container, const text_run& run, size_t bytes)
		{
			if(bytes == 0) return 0;
			if(bytes >= run.text.size()) return run.pos.width;
			return container->text_width(run.text.substr(0, bytes).c_str(), run.font);
		}

		pixel_t x_of(document_container* container, const text_run& run, size_t bytes)
		{
			const pixel_t width = width_of(container, run, bytes);
			return run.rtl ? run.pos.width - width : width;
		}

		size_t locate(const std::vector<text_run>& runs, size_t first, size_t offset)
		{
			size_t i = first;
			while(i + 1 < runs.size() && runs[i + 1].el == runs[i].el && offset >= runs[i + 1].base)
				i++;

			return i;
		}

		size_t run_index(const std::vector<text_run>& runs, const element::ptr& el, size_t offset)
		{
			for(size_t i = 0; i < runs.size(); i++)
			{
				if(runs[i].el == el) return locate(runs, i, offset);
			}

			return (size_t) -1;
		}

		bool order_range(const std::vector<text_run>& runs, const text_range& range, size_t& from, size_t& from_off, size_t& to,
		                 size_t& to_off)
		{
			if(range.empty()) return false;

			from = run_index(runs, range.start_el, range.start);
			to = run_index(runs, range.end_el, range.end);
			if(from == (size_t) -1 || to == (size_t) -1) return false;

			from_off = range.start - std::min(range.start, runs[from].base);
			to_off = range.end - std::min(range.end, runs[to].base);

			if(from > to || (from == to && from_off > to_off))
			{
				std::swap(from, to);
				std::swap(from_off, to_off);
			}

			return true;
		}

		size_t next_char_of(const std::string& s, size_t pos)
		{
			if(pos >= s.size()) return s.size();

			pos++;
			while(pos < s.size() && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80)
				pos++;

			return pos;
		}

		size_t prev_char_of(const std::string& s, size_t pos)
		{
			if(pos == 0) return 0;

			pos--;
			while(pos > 0 && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80)
				pos--;

			return pos;
		}

		char32_t char_at(const std::string& s, size_t pos)
		{
			const auto* p = reinterpret_cast<const unsigned char*>(s.data()) + pos;
			const size_t left = s.size() - pos;

			if(left == 0) return 0;
			if(p[0] < 0x80) return p[0];
			if((p[0] & 0xE0) == 0xC0 && left >= 2) return ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
			if((p[0] & 0xF0) == 0xE0 && left >= 3) return ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
			if(left >= 4) return ((p[0] & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
			return p[0];
		}

		enum class char_kind
		{
			space,
			word,
			punctuation
		};

		char_kind kind_of(char32_t c)
		{
			if(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0xA0 || c == 0x2009 || c == 0x200A || c == 0x202F || c == 0x3000)
				return char_kind::space;

			if(c < 0x80) return (isalnum(static_cast<int>(c)) || c == '_') ? char_kind::word : char_kind::punctuation;

			switch(c)
			{
			case 0xAB:
			case 0xBB:
			case 0x2013:
			case 0x2014:
			case 0x2018:
			case 0x2019:
			case 0x201A:
			case 0x201C:
			case 0x201D:
			case 0x201E:
			case 0x2026:
			case 0x2039:
			case 0x203A:
			case 0x3001:
			case 0x3002:
			case 0xFF0C:
			case 0xFF01:
			case 0xFF1F:
				return char_kind::punctuation;
			default:
				return char_kind::word;
			}
		}

		void word_at(const std::string& s, size_t pos, size_t& a, size_t& b)
		{
			a = b = pos;
			if(pos >= s.size()) return;

			const char_kind kind = kind_of(char_at(s, pos));

			auto joins = [&](size_t at)
			{
				// a joiner inside a word: an apostrophe between word characters, a point or comma between digits
				char32_t c = char_at(s, at);
				if(c != '\'' && c != 0x2019 && c != '.' && c != ',') return false;
				if(at == 0) return false;

				size_t n = next_char_of(s, at);
				if(n >= s.size()) return false;

				char32_t l = char_at(s, prev_char_of(s, at));
				char32_t r = char_at(s, n);

				if(c == '.' || c == ',') return l < 0x80 && r < 0x80 && isdigit(static_cast<int>(l)) && isdigit(static_cast<int>(r));

				return kind_of(l) == char_kind::word && kind_of(r) == char_kind::word;
			};

			auto same = [&](size_t at)
			{
				const char_kind k = kind_of(char_at(s, at));
				return k == kind || (kind == char_kind::word && joins(at));
			};

			while(a > 0)
			{
				size_t p = prev_char_of(s, a);
				if(!same(p)) break;

				a = p;
			}

			while(b < s.size() && same(b))
				b = next_char_of(s, b);

			if(kind == char_kind::word)
			{
				while(b < s.size() && kind_of(char_at(s, b)) == char_kind::space)
					b = next_char_of(s, b);
			}
		}

		run_map make_run_map(const std::vector<text_run>& runs)
		{
			run_map map;
			map.reserve(runs.size());

			// emplace keeps each node's first run
			for(size_t i = 0; i < runs.size(); i++)
				map.emplace(runs[i].el.get(), i);

			return map;
		}

		void client_rects(document_container* container, const std::vector<text_run>& runs, const text_range& range,
		                  position::vector& rects, std::vector<element::ptr>* texts)
		{
			rects.clear();
			auto add = [&](const text_run& run, const position& rc)
			{
				rects.push_back(rc);
				if(texts) texts->push_back(run.el);
			};

			size_t from;
			size_t from_off;
			size_t to;
			size_t to_off;
			if(!order_range(runs, range, from, from_off, to, to_off)) return;

			const element* last_el = nullptr;
			size_t first = 0; // the text's first rect
			bool rtl = false;

			// those of a line from left to right
			auto sort_lines = [&]
			{
				for(size_t i = first; i < rects.size();)
				{
					size_t j = i + 1;
					while(j < rects.size() && same_line(rects[i], rects[j]))
						j++;

					std::sort(rects.begin() + i, rects.begin() + j, [](const position& a, const position& b) { return a.x < b.x; });
					i = j;
				}
			};

			for(size_t i = from; i <= to; i++)
			{
				const text_run& run = runs[i];
				if(run.unplaced) continue;

				const size_t a = i == from ? from_off : 0;
				const size_t b = i == to ? to_off : run.text.size();
				const auto [x1, x2] = std::minmax({x_of(container, run, a), x_of(container, run, b)});
				const position rc = run_box(run, position(run.pos.x + x1, run.pos.y, x2 - x1, run.pos.height));

				if(last_el != run.el.get())
				{
					sort_lines();
					first = rects.size();
				}
				last_el = run.el.get();

				const bool turned = run.rtl != rtl;
				rtl = run.rtl;
				if(rects.size() == first || (turned && rc.width > 0_px && rects.back().width > 0_px))
				{
					add(run, rc);
					continue;
				}

				position& line = rects.back();
				const bool here = same_line(line, rc);

				// an end at a text's edge gives an empty rect, unless the text has another
				if(rc.width <= 0_px && (here || line.width > 0_px)) continue;

				if(rc.width > 0_px && line.width <= 0_px)
				{
					line = rc;
				}
				// justified words have gaps between them; right-to-left ones go on to the left
				else if(here && rc.right() >= line.x - 1)
				{
					const pixel_t right = std::max(line.right(), rc.right());
					const pixel_t bottom = std::max(line.bottom(), rc.bottom());
					line.x = std::min(line.x, rc.x);
					line.y = std::min(line.y, rc.y);
					line.width = right - line.x;
					line.height = bottom - line.y;
				}
				else
				{
					add(run, rc);
				}
			}

			sort_lines();
		}

		void vertical_highlight_rects(document_container* container, const std::vector<text_run>& runs, const run_map& index,
		                              const text_range& range, position::vector& rects, const position* clip)
		{
			rects.clear();
			if(range.empty()) return;

			auto fi = index.find(range.start_el.get());
			auto ti = index.find(range.end_el.get());
			if(fi == index.end() || ti == index.end()) return;

			size_t from = locate(runs, fi->second, range.start);
			size_t to = locate(runs, ti->second, range.end);
			size_t from_off = range.start - std::min(range.start, runs[from].base);
			size_t to_off = range.end - std::min(range.end, runs[to].base);

			if(from > to || (from == to && from_off > to_off))
			{
				std::swap(from, to);
				std::swap(from_off, to_off);
			}

			if(clip)
			{
				bool visible = false;
				for(size_t i = from; i <= to && !visible; i++)
					visible = run_box(runs[i]).does_intersect(clip);

				if(!visible) return;
			}

			const element* last_el = nullptr;
			for(size_t i = from; i <= to; i++)
			{
				const text_run& run = runs[i];
				size_t a = i == from ? from_off : 0;
				size_t b = i == to ? to_off : run.text.size();
				if(a >= b && !(i == from && i == to)) continue;

				auto parent = run.el->parent();
				if(!parent || parent->css().vertical_direction() == 0) continue;

				// no highlight for a lone space at a line end
				if(run.space && (rects.empty() || !same_line(rects.back(), run_box(run)))) continue;

				const auto [x1, x2] = std::minmax({x_of(container, run, a), x_of(container, run, b)});
				position rc = run_box(run, position(run.pos.x + x1, run.pos.y, x2 - x1, run.pos.height));

				// one text has a rect per line, as Chrome's text box: text-align: justify puts gaps between its words
				const bool same_text = last_el == run.el.get();
				last_el = run.el.get();

				if(!rects.empty() && same_line(rects.back(), rc) && rc.x >= rects.back().x - 1 &&
				   (same_text || rc.x <= rects.back().right() + 2))
				{
					pixel_t top = std::min(rects.back().y, rc.y);
					pixel_t bottom = std::max(rects.back().bottom(), rc.bottom());

					rects.back().width = std::max(rects.back().right(), rc.right()) - rects.back().x;
					rects.back().y = top;
					rects.back().height = bottom - top;
				}
				else
				{
					rects.push_back(rc);
				}
			}
		}

		bool text_caret(document_container* container, const element::ptr& el, size_t offset, position& rc)
		{
			std::vector<text_run> runs;
			collect_runs(el->parent() ? el->parent() : el, runs);

			size_t i = run_index(runs, el, offset);
			if(i == (size_t) -1) return false;

			const text_run& run = runs[i];
			size_t local = offset - std::min(offset, run.base);

			// past this run's end, where the node continues on the next line
			if(local >= run.text.size() && i + 1 < runs.size() && runs[i + 1].el == el && offset >= runs[i + 1].base)
			{
				const text_run& next = runs[i + 1];
				rc = run_box(next, position(next.pos.x + x_of(container, next, 0), next.pos.y, 1, next.pos.height));
				return true;
			}

			pixel_t x = run.pos.x + x_of(container, run, std::min(local, run.text.size()));
			rc = run_box(run, position(x, run.pos.y, 1, run.pos.height));
			return true;
		}
	} // namespace text_selection_detail
} // namespace yurba::html
