#include "html.h"
#include "line_box_internal.h"
#include "el_text.h"
#include "el_text_internal.h"
#include "utf8_strings.h"
#include "render_inline.h"
#include <algorithm>
#include <cstdlib>
#include <iterator>

namespace yurba::html
{
	bool line_box::needs_bidi() const
	{
		if(m_rtl) return true;
		if(m_items.empty()) return false;

		auto doc = m_items.front()->get_el()->src_el()->get_document();
		if(!doc || !doc->has_rtl_text()) return false;

		for(const auto& it : m_items)
		{
			if(it->get_type() != line_box_item::type_text_part)
			{
				if(it->get_el()->css().get_direction() == direction_rtl) return true;
				continue;
			}

			const auto& src = it->get_el()->src_el();
			if(!src->is_text()) continue;
			if(static_cast<const el_text*>(src.get())->has_rtl()) return true;
		}

		return false;
	}

	void line_box::forget_bidi()
	{
		if(m_items.empty() || !m_items.front()->get_el()->src_el()->get_document()->has_rtl_text()) return;

		for(const auto& it : m_items)
		{
			if(auto* t = it->get_el()->as_text()) t->m_mirrored = t->m_rtl = false;
		}
	}

	bidi_class bidi_class_of(char32_t c)
	{
		if(bidi_strong_rtl(c)) return bc_r;
		if((c >= '0' && c <= '9') || (c >= 0x0660 && c <= 0x0669) || (c >= 0x06F0 && c <= 0x06F9)) return bc_en;
		if((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) return bc_l;
		if((c >= 0x0600 && c <= 0x0605) || c == 0x060C || (c >= 0x066A && c <= 0x066C)) return bc_n; // Arabic signs

		// letters of other scripts are left-to-right
		const bool letter = c >= 0xC0 && !(c >= 0x2000 && c <= 0x2BFF) && !(c >= 0x3000 && c <= 0x303F) && c != 0xD7 && c != 0xF7 &&
		                    !(c >= 0xFE00 && c <= 0xFE6F) && !(c >= 0xFF00 && c <= 0xFF20) && !(c >= 0x1F000 && c <= 0x1FAFF);
		return letter ? bc_l : bc_n;
	}

	static bidi_class classify_text(const std::string& s)
	{
		bidi_class ret = bc_n;
		for(const auto& cp : decode_utf8(s))
		{
			const bidi_class c = bidi_class_of(cp.c);
			if(is_one_of(c, bc_l, bc_r)) return c;
			if(c == bc_en) ret = c;
		}

		return ret;
	}

	// UAX #9 L4: brackets that go right to left are mirrored
	static char32_t mirrored(char32_t c)
	{
		static const std::u32string_view pairs =
			U"()[]{}<>\u00AB\u00BB\u2039\u203A\u2045\u2046\u2264\u2265\u2329\u232A\u27E8\u27E9\u3008\u3009"
			U"\u300A\u300B\u300C\u300D\u300E\u300F\u3010\u3011";
		const size_t at = pairs.find(c);
		return at == std::u32string_view::npos ? c : pairs[at ^ 1];
	}

	std::string right_to_left(const std::string& text)
	{
		std::u32string out;
		const auto cps = decode_utf8(text);
		for(size_t end = cps.size(); end > 0;)
		{
			size_t begin = end - 1;
			while(begin > 0 && (extends(cps[begin].c) || cps[begin - 1].c == 0x200D))
				begin--;

			for(size_t i = begin; i < end; i++)
				out.push_back(mirrored(cps[i].c));

			end = begin;
		}

		return utf32_to_utf8(out).c_str();
	}

	text_direction direction_of(const std::string& text)
	{
		const bidi_class cls = classify_text(text);
		return cls == bc_r ? text_direction::rtl : cls == bc_l ? text_direction::ltr : text_direction::none;
	}

	bidi_class bidi_class_of(const std::shared_ptr<render_item>& item)
	{
		const auto& src = item->src_el();
		if(!src->is_text() || item->is_white_space()) return bc_n;

		const auto* text = dynamic_cast<const el_text*>(src.get());
		if(!text) return bc_n;

		const auto* part = item->text_fragment();
		return classify_text(part ? text->fragment_text(*part, false) : text->piece_text(item.get()));
	}

	namespace
	{
		using item_vector = std::vector<std::unique_ptr<line_box_item>>;

		void resolve_weak_and_neutral(std::vector<int>& cls, int base)
		{
			const size_t n = cls.size();

			// UAX #9 W7
			int last_strong = base ? bc_r : bc_l;
			for(size_t i = 0; i < n; i++)
			{
				if(cls[i] == bc_l || cls[i] == bc_r)
					last_strong = cls[i];
				else if(cls[i] == bc_en && last_strong == bc_l)
					cls[i] = bc_l;
			}

			// N1, N2; numbers count as right-to-left
			auto dir_of = [](int c)
			{
				return c == bc_l ? bc_l : bc_r;
			};

			for(size_t i = 0; i < n;)
			{
				if(cls[i] != bc_n)
				{
					i++;
					continue;
				}

				size_t j = i;
				while(j < n && cls[j] == bc_n)
					j++;

				int before = i == 0 ? (base ? bc_r : bc_l) : dir_of(cls[i - 1]);
				int after = j == n ? (base ? bc_r : bc_l) : dir_of(cls[j]);
				int set = before == after ? before : (base ? bc_r : bc_l);

				for(size_t k = i; k < j; k++)
					cls[k] = set == bc_l ? -bc_l : -bc_r;

				i = j;
			}
		}

		// L1: a kept tab and the spaces before it are at the line's level
		void set_tab_levels(const item_vector& items, std::vector<int>& level, int base)
		{
			bool before_tab = false;
			for(size_t i = items.size(); i-- > 0;)
			{
				if(items[i]->get_type() != line_box_item::type_text_part) continue;

				const auto& ri = items[i]->get_el();
				const auto* t = ri->as_text();
				before_tab = ri->is_space() && !ri->is_white_space() && (before_tab || (t && t->m_piece == render_text::piece_tab));
				if(before_tab) level[i] = base;
			}
		}

		// L2
		std::vector<size_t> visual_order(const std::vector<int>& level, int max_level)
		{
			const size_t n = level.size();
			std::vector<size_t> order(n);
			for(size_t i = 0; i < n; i++)
				order[i] = i;

			int lowest_odd = 1;
			for(int lv = max_level; lv >= lowest_odd; lv--)
			{
				for(size_t i = 0; i < n;)
				{
					if(level[order[i]] < lv)
					{
						i++;
						continue;
					}

					size_t j = i;
					while(j < n && level[order[j]] >= lv)
						j++;

					std::reverse(order.begin() + i, order.begin() + j);
					i = j;
				}
			}

			return order;
		}

		// The items of a line from left to right (UAX #9, with whole items for characters).
		class bidi_line
		{
				const item_vector& m_line;
				std::vector<int> m_level;
				std::vector<char> m_mirrored;
				// the items with a level of their own: the content, and the edges of what is isolated
				std::vector<char> m_placed;
				std::vector<size_t> m_order;

			public:
				bidi_line(const item_vector& line, int base)
					: m_line(line), m_level(line.size(), base), m_mirrored(line.size()), m_placed(line.size())
				{
					resolve(0, line.size(), base, bc_n);
					set_tab_levels(line, m_level, base);

					std::vector<size_t> content;
					std::vector<int> levels;
					for(size_t i = 0; i < line.size(); i++)
					{
						if(!m_placed[i]) continue;

						content.push_back(i);
						levels.push_back(m_level[i]);
					}

					const int highest = levels.empty() ? base : *std::ranges::max_element(levels);
					for(const size_t at : visual_order(levels, highest))
						m_order.push_back(content[at]);

					place_edges();
				}

				const std::vector<size_t>& order() const { return m_order; }

				bool mirrored(size_t i) const { return m_mirrored[i] != 0; }

				bool rtl(size_t i) const { return (m_level[i] & 1) != 0; }

			private:
				bool is_edge(size_t i) const { return m_line[i]->get_type() != line_box_item::type_text_part; }

				bool is_start(size_t i) const { return is_edge(i) && m_line[i]->get_type() != line_box_item::type_inline_end; }

				bool is_rtl(size_t i) const { return m_line[i]->get_el()->css().get_direction() == direction_rtl; }

				std::string text_of(size_t i) const
				{
					const auto& ri = m_line[i]->get_el();
					const auto* text = is_edge(i) || ri->is_white_space() ? nullptr : dynamic_cast<const el_text*>(ri->src_el().get());
					if(!text) return "";

					const auto* part = ri->text_fragment();
					return part ? text->fragment_text(*part, false) : text->piece_text(ri.get());
				}

				bool is_one_sign(size_t i, std::string_view signs) const
				{
					const std::string s = text_of(i);
					return s.size() == 1 && signs.contains(s[0]);
				}

				// Paired brackets go one way: that of the text in them if it is the line's, or if what is before them goes
				// so too (N0). Gives those that got a class.
				std::vector<size_t> resolve_brackets(const std::vector<size_t>& at, std::vector<int>& cls, bidi_class base) const
				{
					std::vector<size_t> found;
					bool any = false;
					for(size_t k = 0; k < at.size() && !any; k++)
						any = cls[k] == bc_n && is_one_sign(at[k], "()[]{}");
					if(!any) return found;

					struct opened
					{
							char closing;
							size_t item;
							bidi_class before;
							bool same = false;
							bool other = false;
					};

					std::vector<opened> open;
					bidi_class strong = base;

					auto set = [&](size_t k, bidi_class c)
					{
						if(cls[k] != bc_n || !is_one_sign(at[k], "()[]{}")) return;
						cls[k] = c;
						found.push_back(k);
					};

					for(size_t k = 0; k < at.size(); k++)
					{
						for(const auto& cp : decode_utf8(text_of(at[k])))
						{
							const bidi_class c = bidi_class_of(cp.c);
							if(c != bc_n)
							{
								strong = c == bc_l ? bc_l : bc_r;
								for(auto& o : open)
									(strong == base ? o.same : o.other) = true;
								continue;
							}

							const size_t kind = std::string_view("([{").find(static_cast<char>(cp.c < 0x80 ? cp.c : 0));
							if(kind != std::string_view::npos)
							{
								open.push_back({")]}"[kind], k, strong});
								continue;
							}

							const auto pair = std::ranges::find_if(open, [&](const opened& o) { return char32_t(o.closing) == cp.c; });
							if(pair == open.end()) continue;

							auto last = std::prev(open.end());
							while(char32_t(last->closing) != cp.c)
								--last;

							if(last->same || last->other)
							{
								const bidi_class dir = last->same ? base : last->before;
								set(last->item, dir);
								set(k, dir);
								strong = dir;
							}
							open.erase(last, open.end());
						}
					}

					return found;
				}

				// the end of the box that starts at i; stop: it goes on in the next line
				size_t end_of(size_t i, size_t stop) const
				{
					for(size_t j = i + 1; j < stop; j++)
					{
						if(m_line[j]->get_type() == line_box_item::type_inline_end && m_line[j]->get_el() == m_line[i]->get_el()) return j;
					}

					return stop;
				}

				// forced: the class of every character in <bdo>, or neutral
				void resolve(size_t begin, size_t stop, int embedding, bidi_class forced)
				{
					std::vector<size_t> at;
					std::vector<int> cls;
					std::vector<std::pair<size_t, size_t>> isolated;
					for(size_t i = begin; i < stop; i++)
					{
						if(!is_edge(i))
						{
							at.push_back(i);
							cls.push_back(forced != bc_n ? forced : bidi_class_of(m_line[i]->get_el()));
							continue;
						}

						if(!is_start(i)) continue;

						const size_t end = end_of(i, stop);
						const bool isolate = m_line[i]->get_el()->css().extra().unicode_bidi != unicode_bidi_normal;
						bool empty = true;
						for(size_t j = i + 1; j < end; j++)
							empty = empty && is_edge(j);

						if(!isolate && !empty) continue;

						at.push_back(i);
						cls.push_back(bc_n);
						if(!isolate) continue;

						isolated.emplace_back(i, end);
						i = end;
					}

					// a sign between two digits is part of the number (W4)
					for(size_t k = 1; k + 1 < at.size(); k++)
					{
						if(cls[k] == bc_n && cls[k - 1] == bc_en && cls[k + 1] == bc_en && is_one_sign(at[k], ".,:/-+")) cls[k] = bc_en;
					}

					const bool base = (embedding & 1) != 0;
					const std::vector<size_t> brackets =
						forced == bc_n ? resolve_brackets(at, cls, base ? bc_r : bc_l) : std::vector<size_t>();
					resolve_weak_and_neutral(cls, base ? 1 : 0);
					for(const size_t k : brackets)
						cls[k] = -std::abs(cls[k]);

					for(size_t k = 0; k < at.size(); k++)
					{
						const int c = std::abs(cls[k]);
						const size_t i = at[k];
						m_level[i] = embedding + (base ? (c == bc_r ? 0 : 1) : c == bc_l ? 0 : c == bc_r ? 1 : 2);
						m_placed[i] = 1;

						if(is_edge(i)) continue;
						const bool other = forced != bc_n ? bidi_class_of(m_line[i]->get_el()) != bc_r : cls[k] < 0;
						m_mirrored[i] = other && (m_level[i] & 1) != 0;
					}

					for(const auto& [start, end] : isolated)
					{
						if(end < stop)
						{
							m_level[end] = m_level[start];
							m_placed[end] = 1;
						}

						const bool rtl = is_rtl(start);
						const int kind = m_line[start]->get_el()->css().extra().unicode_bidi;
						const bool override = is_one_of(kind, unicode_bidi_override, unicode_bidi_isolate_override);
						const int inner = embedding + ((embedding & 1) == (rtl ? 1 : 0) ? 2 : 1);
						resolve(start + 1, end, inner, !override ? bc_n : rtl ? bc_r : bc_l);
					}
				}

				// a box's edges go around what is in it: the start on the left, in a right-to-left box on the right
				void place_edges()
				{
					const size_t n = m_line.size();
					std::vector<char> anchor(n);
					for(size_t i = 0; i < n; i++)
					{
						if(!is_start(i)) continue;

						const size_t end = end_of(i, n);
						anchor[i] = m_placed[i];
						for(size_t j = i + 1; j < end; j++)
							anchor[i] = anchor[i] && is_edge(j);
					}
					std::erase_if(m_order, [&](size_t i) { return is_edge(i) && !anchor[i]; });

					// the inner boxes first
					for(size_t i = n; i-- > 0;)
					{
						if(!is_start(i)) continue;

						const size_t end = end_of(i, n);
						size_t first = m_order.size();
						size_t last = 0;
						for(size_t k = 0; k < m_order.size(); k++)
						{
							if(m_order[k] < i || m_order[k] >= end || (m_order[k] == i && !anchor[i])) continue;

							first = std::min(first, k);
							last = k + 1;
						}
						if(first > last) first = last = m_order.size();

						const bool rtl = is_rtl(i);
						auto put = [&](size_t item, bool left)
						{
							m_order.insert(m_order.begin() + (left ? first : last), item);
						};
						if(anchor[i])
						{
							if(end < n) put(end, rtl);
							continue;
						}

						// the right one first: it moves nothing on its left
						if(rtl)
						{
							put(i, false);
							if(end < n) put(end, true);
						}
						else
						{
							if(end < n) put(end, false);
							put(i, true);
						}
					}
				}
		};
	} // namespace

	void line_box::reorder_bidi()
	{
		m_items.front()->get_el()->src_el()->get_document()->note_rtl_text();

		item_vector items(std::make_move_iterator(m_items.begin()), std::make_move_iterator(m_items.end()));
		m_items.clear();

		const bidi_line line(items, m_rtl ? 1 : 0);
		const std::vector<size_t>& order = line.order();

		for(size_t i = 0; i < items.size(); i++)
		{
			if(auto* t = items[i]->get_type() == line_box_item::type_text_part ? items[i]->get_el()->as_text() : nullptr)
			{
				t->m_mirrored = line.mirrored(i);
				t->m_rtl = line.rtl(i);
			}
		}

		m_reordered = !std::ranges::is_sorted(order);
		for(const size_t i : order)
			m_items.push_back(std::move(items[i]));

		if(!m_reordered) return;

		pixel_t x = m_left;
		for(auto& it : m_items)
		{
			it->place_to(x, it->pos().y);
			x += it->width();
		}
	}
} // namespace yurba::html
