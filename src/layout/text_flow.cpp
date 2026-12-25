#include "text_flow.h"
#include "document.h"
#include "line_box.h"

#include <algorithm>
#include <cstdlib>

namespace yurba::html
{
	bool text_flow::enabled()
	{
		static const bool off = []
		{
			const char* v = getenv("YURBA_HTML_TEXT_FLOW");
			return v && *v == '0';
		}();

		return !off;
	}

	bool text_flow::collect(const std::shared_ptr<render_item>& context)
	{
		spaces = context->css().get_white_space();
		break_spaces = spaces == white_space_pre_wrap && context->css().get_ws_collapse() == ws_collapse_break_spaces;

		return collect_children(context) && !texts.empty() && add_pieces();
	}

	bool text_flow::collect_children(const std::shared_ptr<render_item>& holder)
	{
		const auto same_spaces = [this](const css_properties& c)
		{
			return c.get_white_space() == spaces &&
			       (spaces != white_space_pre_wrap || (c.get_ws_collapse() == ws_collapse_break_spaces) == break_spaces);
		};

		const auto& kids = std::as_const(*holder).children();
		for(auto it = kids.begin(); it != kids.end();)
		{
			const auto& child = *it;
			const auto& src = child->src_el();
			const auto& c = src->css();

			if(child->as_text())
			{
				auto el = std::dynamic_pointer_cast<el_text>(src);
				if(!el || c.get_white_space() != spaces) return false;

				// a text's own style has no white-space-collapse
				const element* par = src->parent_ptr();
				if(!par || !same_spaces(par->css())) return false;

				text t{el, holder};
				for(; it != kids.end() && (*it)->src_el() == src; ++it)
					t.boxes.push_back(*it);

				// boxes elsewhere: a text is laid out in one place only
				if(std::ranges::count_if(el->render_items(), [](const auto& w) { return !w.expired(); }) != std::ssize(t.boxes))
					return false;

				tokens.push_back({.type = word, .source = static_cast<uint32_t>(texts.size())});
				texts.push_back(std::move(t));
				continue;
			}

			++it;
			if(c.get_display() == display_none) continue;

			if(c.get_display() != display_inline || c.get_float() != float_none || !same_spaces(c) ||
			   !is_one_of(c.get_position(), element_position_static, element_position_relative) || src->is_replaced() || src->is_break() ||
			   !dynamic_cast<render_item_inline*>(child.get()))
			{
				return false;
			}

			const auto at = static_cast<uint32_t>(inlines.size());
			inlines.push_back(child);
			tokens.push_back({.type = box_start, .source = at});
			if(!collect_children(child)) return false;

			tokens.push_back({.type = box_end, .source = at});
		}

		return true;
	}

	// each text's token becomes one per piece
	bool text_flow::add_pieces()
	{
		std::vector<token> order;
		order.swap(tokens);

		size_t count = order.size();
		for(auto& t : texts)
		{
			t.pieces = t.el->flow_pieces();
			if(!t.pieces || t.pieces->empty()) return false;

			count += t.pieces->size();
		}

		tokens.reserve(count);

		const bool white = collapses();
		const bool newline_breaks = is_one_of(spaces, white_space_pre, white_space_pre_line, white_space_pre_wrap);

		for(const auto& at : order)
		{
			if(!at.is_text())
			{
				tokens.push_back(at);
				continue;
			}

			const auto& pieces = *texts[at.source].pieces;
			for(size_t i = 0; i < pieces.size(); i++)
			{
				const auto& p = pieces[i];
				token t = at;
				t.piece = static_cast<uint32_t>(i);
				t.width = p.width;

				if(p.kind == render_text::piece_newline && newline_breaks)
					t.type = line_break;
				else if(p.kind != render_text::piece_word)
				{
					t.type = space;
					t.white = white;
				}

				tokens.push_back(t);
			}
		}

		return true;
	}

	// the whole word a part belongs to
	std::string text_flow::word_text(const token& t) const
	{
		const auto& p = piece_of(t);
		return texts[t.source].el->piece_text(p.kind, p.begin - p.word_back, p.end + p.word_ahead, t.white);
	}

	bool text_flow::break_between(size_t prev, size_t next, size_t before) const
	{
		const auto& a = tokens[prev];
		const auto& b = tokens[next];
		if(breaks_after_itself(a)) return b.type != line_break;
		if(b.type != word) return false;
		if(piece_of(b).word_back != 0) return true;
		if(a.type == line_break || a.white) return false;

		if(a.type == space) return true;

		if(a.source == b.source)
		{
			if(piece_of(a).end != piece_of(b).begin) return false;

			const auto& breaks = texts[b.source].el->line_breaks();
			return piece_of(b).begin < breaks.size() && breaks[piece_of(b).begin] != lb_no_break;
		}

		return line_box::text_breaks(word_text(a), word_text(b), before == none ? std::string() : word_text(tokens[before]),
		                             texts[b.source].el->parent().get());
	}
} // namespace yurba::html
