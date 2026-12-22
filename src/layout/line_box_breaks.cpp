#include "html.h"
#include "line_box_internal.h"
#include "el_text.h"
#include "render_inline.h"
#include <algorithm>
#include "utf8_strings.h"

namespace yurba::html
{
	bool line_box::is_word(const std::unique_ptr<line_box_item>& item)
	{
		if(item->get_type() != line_box_item::type_text_part) return false;

		const auto& src = item->get_el()->src_el();
		return src->is_text() && !item->get_el()->is_white_space() && !item->get_el()->is_break();
	}

	bool line_box::break_between(const std::shared_ptr<render_item>& prev, const std::shared_ptr<render_item>& next,
	                             const std::shared_ptr<render_item>& before)
	{
		if(auto* frag = next->text_fragment())
		{
			if(frag->m_frag_begin > (frag->has_piece() ? frag->m_piece_begin : 0)) return !(frag->m_frag_flags & render_text::frag_glue);
		}

		if(auto* frag = prev->text_fragment())
		{
			if(frag->m_frag_flags & render_text::frag_hyphen) return true;
		}

		if(prev->is_white_space() || next->is_white_space() || prev->is_break() || next->is_break()) return false;

		auto* pt = prev->as_text();
		auto* nt = next->as_text();

		// UAX #14 LB7, LB18; break-spaces breaks after its spaces by itself
		if(nt && nt->has_piece() && nt->m_piece != render_text::piece_word) return false;

		if(pt && pt->has_piece() && pt->m_piece != render_text::piece_word)
		{
			auto par = prev->src_el()->parent();
			return !par || par->css().get_ws_collapse() != ws_collapse_break_spaces;
		}

		if(pt && nt && pt->has_piece() && nt->has_piece() && prev->src_el() == next->src_el())
		{
			auto* text = dynamic_cast<el_text*>(next->src_el().get());
			size_t at = nt->text_fragment() ? nt->text_fragment()->m_frag_begin : nt->m_piece_begin;
			size_t end = pt->text_fragment() ? pt->text_fragment()->m_frag_end : pt->m_piece_end;
			if(end != at) return false;

			if(text)
			{
				const auto& breaks = text->line_breaks();
				if(at < breaks.size()) return breaks[at] != lb_no_break;
			}
		}

		auto par = next->src_el()->parent();

		auto word_text = [](const std::shared_ptr<render_item>& ri)
		{
			std::string ret;
			auto* piece = ri->as_text();
			auto* text = dynamic_cast<el_text*>(ri->src_el().get());
			if(piece && piece->has_piece() && text)
				ret = text->piece_text(ri.get());
			else
				ri->src_el()->get_text(ret);

			return ret;
		};

		std::string a = word_text(prev);
		const std::string b = word_text(next);
		if(a.empty() || b.empty()) return false;

		if(before && a.size() < 6) a.insert(0, word_text(before));

		std::u32string cps;
		{
			std::u32string tail;
			int i = (int) a.size();

			for(int k = 0; k < 6 && i > 0; k++)
				prev_utf8_char(a, i);

			while(i < (int) a.size())
			{
				int at = i;
				tail.push_back(read_utf8_char(a, i));
				if(i == at) i++; // NUL
			}

			if(tail.size() > 6) tail.erase(0, tail.size() - 6);
			cps = tail;
		}

		const size_t junction = cps.size();
		for(int i = 0; i < (int) b.size() && cps.size() < junction + 6;)
		{
			int at = i;
			cps.push_back(read_utf8_char(b, i));
			if(i == at) i++; // NUL
		}

		std::vector<uint8_t> out;
		line_breaks(cps, out, el_text::break_options(par.get()));

		return out[junction] != lb_no_break;
	}

	bool line_box::is_atomic(const std::shared_ptr<render_item>& ri)
	{
		return !ri->src_el()->is_text() && !ri->is_white_space() && !ri->is_break();
	}

	// Whether the white-space between two neighbours lets the line break there: the nearest common ancestor's
	// (css-text-3 §5.1), not their own. Wikipedia's reference marks are nowrap <sup> elements right after a word, and
	// stuck out of the column where Chrome wraps them.
	bool line_box::junction_wraps(const std::shared_ptr<render_item>& prev, const std::shared_ptr<render_item>& next)
	{
		auto a = prev->src_el()->parent();
		auto b = next->src_el()->parent();
		if(a != b)
		{
			auto depth = [](element::ptr e)
			{
				int n = 0;
				for(; e; e = e->parent())
					n++;

				return n;
			};

			int da = depth(a);
			int db = depth(b);

			for(; da > db; da--)
				a = a->parent();
			for(; db > da; db--)
				b = b->parent();

			while(a && a != b)
			{
				a = a->parent();
				b = b->parent();
			}
		}

		return !a || !is_one_of(a->css().get_white_space(), white_space_nowrap, white_space_pre);
	}

	// a break opportunity between two neighbours on the line
	bool line_box::opportunity(const std::shared_ptr<render_item>& prev, const std::shared_ptr<render_item>& next,
	                           const std::shared_ptr<render_item>& before, bool wraps_after)
	{
		if(prev->is_break()) return true;
		if(next->is_white_space()) return false;

		// the space's own white-space decides, also when a nowrap inline ends with it and wrapping text follows
		if(prev->is_space() || prev->is_white_space())
		{
			if(is_one_of(break_white_space(prev), white_space_nowrap, white_space_pre)) return wraps_after;
			if(prev->is_white_space()) return true;
		}

		if(!junction_wraps(prev, next)) return false;

		return is_atomic(prev) || is_atomic(next) || break_between(prev, next, before);
	}

	// the word right before an item, null when a space, a break or an atomic inline is there
	std::shared_ptr<render_item> line_box::word_before(std::list<std::unique_ptr<line_box_item>>::const_iterator it) const
	{
		while(it != m_items.begin())
		{
			--it;
			if((*it)->get_type() == line_box_item::type_text_part) return is_word(*it) ? (*it)->get_el() : nullptr;
		}

		return nullptr;
	}

	bool line_box::has_break_before(const std::shared_ptr<render_item>& next) const
	{
		std::shared_ptr<render_item> after = next;
		for(auto it = m_items.end(); it != m_items.begin();)
		{
			--it;
			if((*it)->get_type() != line_box_item::type_text_part) continue;

			if(opportunity((*it)->get_el(), after, word_before(it), (*it)->m_wraps_after)) return true;

			after = (*it)->get_el();
		}

		return false;
	}

	// items after the last break opportunity that the next word is glued to; empty means it overflows
	std::list<std::unique_ptr<line_box_item>> line_box::take_glued_tail(const std::unique_ptr<line_box_item>& next)
	{
		if(!is_word(next) && !is_atomic(next->get_el())) return {};

		return take_tail(next->get_el(), m_items.end());
	}

	std::list<std::unique_ptr<line_box_item>> line_box::take_tail_for_edge(pixel_t edge)
	{
		if(m_left + m_width + edge <= m_right + pixel_t(1.0f / 64)) return {};

		for(auto it = m_items.end(); it != m_items.begin();)
		{
			--it;
			if((*it)->get_type() != line_box_item::type_text_part) continue;

			// after a space the edge hangs with it
			const auto& el = (*it)->get_el();
			if(el->is_space() || el->is_white_space() || el->is_break()) return {};

			return take_tail(el, it);
		}

		return {};
	}

	std::list<std::unique_ptr<line_box_item>> line_box::take_tail(std::shared_ptr<render_item> after,
	                                                              std::list<std::unique_ptr<line_box_item>>::iterator it)
	{
		std::list<std::unique_ptr<line_box_item>> tail;
		bool found = false;

		while(it != m_items.begin())
		{
			auto prev = std::prev(it);
			const auto& li = *prev;
			if(li->get_type() == line_box_item::type_text_part)
			{
				if(opportunity(li->get_el(), after, word_before(prev), li->m_wraps_after))
				{
					found = true;
					break;
				}

				after = li->get_el();
			}

			it = prev;
		}

		while(found && it != m_items.end() && (*it)->get_type() == line_box_item::type_inline_end)
			++it;

		// nothing glued: the word breaks off alone; no opportunity: it overflows
		if(!found || it == m_items.end()) return tail;

		if(std::none_of(it, m_items.end(), [](const std::unique_ptr<line_box_item>& li)
		                { return is_word(li) || (li->get_type() == line_box_item::type_text_part && is_atomic(li->get_el())); }))
		{
			return tail;
		}

		// inline box starts right after it go with the words
		tail.splice(tail.begin(), m_items, it, m_items.end());

		m_width = 0_px;
		m_height = 0_px;
		for(const auto& li : m_items)
		{
			m_width += li->width();
			m_height = std::max(m_height, li->get_el()->height());
		}

		return tail;
	}
} // namespace yurba::html
