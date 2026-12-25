#include "html.h"
#include "line_box_internal.h"
#include "el_text.h"
#include "render_inline.h"
#include <algorithm>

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
			if(it->get_type() != line_box_item::type_text_part) continue;

			const auto& src = it->get_el()->src_el();
			if(!src->is_text()) continue;
			if(static_cast<const el_text*>(src.get())->has_rtl()) return true;
		}

		return false;
	}

	namespace
	{
		bidi_class classify_text(const std::string& s)
		{
			bool digits = false;
			for(size_t i = 0; i < s.size();)
			{
				unsigned char b = static_cast<unsigned char>(s[i]);

				char32_t c;
				int k = b < 0x80 ? 0 : b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : b >= 0xC0 ? 1 : 0;
				c = k ? (b & (0x3F >> k)) : b;

				if(i + k >= s.size() + (k ? 0 : 1)) break;

				for(int j = 1; j <= k; j++)
					c = (c << 6) | (static_cast<unsigned char>(s[i + j]) & 0x3F);

				i += size_t(k) + 1;
				if(bidi_strong_rtl(c)) return bc_r;

				if((c >= '0' && c <= '9') || (c >= 0x0660 && c <= 0x0669) || (c >= 0x06F0 && c <= 0x06F9))
				{
					digits = true;
					continue;
				}

				if((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) return bc_l;

				// letters of other scripts are left-to-right
				if(c >= 0xC0 && !(c >= 0x2000 && c <= 0x2BFF) && !(c >= 0x3000 && c <= 0x303F) && c != 0xD7 && c != 0xF7 &&
				   !(c >= 0xFE00 && c <= 0xFE6F) && !(c >= 0xFF00 && c <= 0xFF20) && !(c >= 0x1F000 && c <= 0x1FAFF))
					return bc_l;
			}

			return digits ? bc_en : bc_n;
		}

	} // namespace

	bidi_class bidi_class_of(const std::shared_ptr<render_item>& item)
	{
		const auto& src = item->src_el();
		if(!src->is_text() || item->is_white_space()) return bc_n;

		const auto* text = dynamic_cast<const el_text*>(src.get());
		return text ? classify_text(text->piece_text(item.get())) : bc_n;
	}

	namespace
	{
		using item_vector = std::vector<std::unique_ptr<line_box_item>>;

		// true if there is right-to-left text
		bool classify_items(const item_vector& items, std::vector<int>& cls)
		{
			bool any_r = false;

			for(size_t i = 0; i < items.size(); i++)
			{
				if(items[i]->get_type() != line_box_item::type_text_part) continue;

				cls[i] = bidi_class_of(items[i]->get_el());
				if(cls[i] == bc_r) any_r = true;
			}

			return any_r;
		}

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

		// inline box edges take the level of their content
		void set_edge_levels(const item_vector& items, std::vector<int>& level)
		{
			const size_t n = items.size();

			auto marker = [&](size_t i)
			{
				return items[i]->get_type() != line_box_item::type_text_part;
			};

			for(size_t i = 0; i < n; i++)
			{
				if(!marker(i)) continue;

				bool start = items[i]->get_type() != line_box_item::type_inline_end;
				int found = -1;

				if(start)
				{
					for(size_t j = i + 1; j < n && found < 0; j++)
						if(!marker(j)) found = level[j];
					for(size_t j = i; j-- > 0 && found < 0;)
						if(!marker(j)) found = level[j];
				}
				else
				{
					for(size_t j = i; j-- > 0 && found < 0;)
						if(!marker(j)) found = level[j];
					for(size_t j = i + 1; j < n && found < 0; j++)
						if(!marker(j)) found = level[j];
				}

				if(found >= 0) level[i] = found;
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

		// reversed inline box edges are put back, start on the left
		void restore_edges(const item_vector& items, std::vector<size_t>& order)
		{
			const size_t n = items.size();

			std::vector<line_box_item*> visual(n);
			for(size_t i = 0; i < n; i++)
				visual[i] = items[order[i]].get();

			for(size_t i = 0; i < n; i++)
			{
				if(visual[i]->get_type() != line_box_item::type_inline_end) continue;

				for(size_t j = i + 1; j < n; j++)
				{
					if(visual[j]->get_el() == visual[i]->get_el() && (visual[j]->get_type() == line_box_item::type_inline_start ||
					                                                  visual[j]->get_type() == line_box_item::type_inline_continue))
					{
						std::swap(order[i], order[j]);
						std::swap(visual[i], visual[j]);
						break;
					}
				}
			}
		}
	} // namespace

	void line_box::reorder_bidi()
	{
		std::vector<std::unique_ptr<line_box_item>> items;
		items.reserve(m_items.size());
		for(auto& it : m_items)
			items.push_back(std::move(it));

		m_items.clear();

		const size_t n = items.size();
		const int base = m_rtl ? 1 : 0;
		std::vector<int> cls(n, bc_n);
		std::vector<int> level(n, base);

		const bool any_r = classify_items(items, cls);

		if(!any_r && !m_rtl)
		{
			for(auto& it : items)
				m_items.push_back(std::move(it));

			return;
		}

		resolve_weak_and_neutral(cls, base);

		// I1, I2
		int max_level = base;
		for(size_t i = 0; i < n; i++)
		{
			int c = cls[i] < 0 ? -cls[i] : cls[i];
			if(base == 0)
				level[i] = c == bc_l ? 0 : c == bc_r ? 1 : 2;
			else
				level[i] = c == bc_r ? 1 : 2;

			max_level = std::max(max_level, level[i]);
		}

		set_tab_levels(items, level, base);
		set_edge_levels(items, level);

		std::vector<size_t> order = visual_order(level, max_level);
		restore_edges(items, order);

		bool changed = false;
		for(size_t i = 0; i < n; i++)
			changed = changed || order[i] != i;

		for(size_t i = 0; i < n; i++)
			m_items.push_back(std::move(items[order[i]]));

		if(!changed) return;

		m_reordered = true;

		pixel_t x = m_left;
		for(auto& it : m_items)
		{
			it->place_to(x, it->pos().y);
			x += it->width();
		}
	}
} // namespace yurba::html
