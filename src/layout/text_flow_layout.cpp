// Lines filled from the texts' pieces: a line gets one box per text, with its pieces in it (render_text::line_pieces), as
// join_text would make it from the words' boxes. The rules are those of line_box::can_hold and take_tail.
#include "render_inline_context.h"
#include "document.h"
#include "formatting_context.h"
#include "text_check.h"
#include "text_flow.h"

#include <algorithm>
#include <cmath>

namespace yurba::html
{
	using item_list = std::list<std::shared_ptr<render_item>>;

	// a text's box on a line
	struct render_item_inline_context::flow_box
	{
			std::shared_ptr<render_text> box;
			std::vector<text_line_piece> pieces;
			pixel_t start_x = 0_px; // the box's when the pieces' x were set
			bool on_line = true;
			bool breaks = false;
			// what the box showed at the last layout
			std::vector<text_line_piece> was_shown;
	};

	// a text's boxes, the old ones taken again in order
	struct render_item_inline_context::flow_text
	{
			const text_flow::text* from = nullptr;
			std::vector<flow_box> made;
			std::vector<text_line_piece> collapsed; // spaces before the next box
			std::unique_ptr<text_boxes_before> before;
			std::vector<damage_state> old_damage; // of boxes not taken again
			std::vector<std::vector<text_line_piece>> old_shown;
			bool reuse = false;
			bool was_visible = false;
	};

	struct render_item_inline_context::flow_filler
	{
			render_item_inline_context& owner;
			text_flow& flow;
			std::vector<flow_text>& texts;
			const containing_block_context& self_size;
			const containing_block_context& kids;
			formatting_context* fmt_ctx;

			size_t start = 0; // the line's first token
			size_t last_text = text_flow::none;
			bool open = false;
			pixel_t width = 0_px;

			void run();

		private:
			const text_flow::token& at(size_t i) const { return flow.tokens[i]; }

			const line_box& line() const { return *owner.m_line_boxes.back(); }

			bool too_wide(pixel_t add) const { return line().left() + width + add > line().line_right() + pixel_t(1.0f / 64); }

			bool on_line(size_t i) const { return at(i).is_text() && !at(i).skip; }

			// what goes to the next line when it doesn't fit; other spaces hang
			bool moves(size_t i) const { return at(i).type == text_flow::word || flow.breaks_after_itself(at(i)); }

			size_t word_before(size_t i) const;
			bool opportunity(size_t prev, size_t next) const;
			size_t last_opportunity(size_t next, size_t from) const;
			bool holds(size_t i) const;
			size_t tail_for(size_t i) const;
			size_t tail_for_edge(size_t i) const;
			// a tab gets the width it has at the line's end
			void fit_tab(size_t i);
			void open_line(size_t from, size_t to);
			void next_line(size_t from, size_t to);
			void drop_end_spaces(size_t end, bool last);
			void emit(size_t end, bool last);
			size_t emit_text(size_t i, size_t end);
			void add_break(size_t i);
			void settle_collapsed(uint32_t source);
			text_line_piece line_piece(const text_flow::token& t, pixel_t x) const;
			flow_box take_box(uint32_t source);
	};

	size_t render_item_inline_context::flow_filler::word_before(size_t i) const
	{
		while(i > start)
		{
			i--;
			if(on_line(i)) return at(i).type != text_flow::line_break && !at(i).white ? i : text_flow::none;
		}

		return text_flow::none;
	}

	bool render_item_inline_context::flow_filler::opportunity(size_t prev, size_t next) const
	{
		if(at(prev).type == text_flow::line_break) return true;
		if(at(next).white) return false;
		if(at(prev).white) return true;

		return flow.break_between(prev, next, word_before(prev));
	}

	// the text token before `from` the line may break after, with next or a token before it following
	size_t render_item_inline_context::flow_filler::last_opportunity(size_t next, size_t from) const
	{
		size_t after = next;
		for(size_t i = from; i > start;)
		{
			i--;
			if(!on_line(i)) continue;
			if(opportunity(i, after)) return i;

			after = i;
		}

		return text_flow::none;
	}

	bool render_item_inline_context::flow_filler::holds(size_t i) const
	{
		const auto& t = at(i);
		if(!t.is_text() || last_text == text_flow::none) return true;
		if(at(last_text).type == text_flow::line_break) return false;
		if(t.type == text_flow::line_break || !flow.wraps()) return true;

		// spaces hang at the line's end; a segment break that collapsed to one would add scrollable overflow
		const auto& piece = flow.piece_of(t);
		const bool newline = t.white && piece.kind == render_text::piece_newline;
		if(!moves(i) && !newline) return true;
		if(!too_wide(t.width)) return true;
		if(newline || piece.word_back != 0) return false;

		const auto& css = flow.texts[t.source].el->css();
		// glued to all before it, it overflows unless it may break anywhere
		return css.get_overflow_wrap() == overflow_wrap_normal && last_opportunity(i, i) == text_flow::none;
	}

	// the token the next line starts with when i doesn't fit
	size_t render_item_inline_context::flow_filler::tail_for(size_t i) const
	{
		if(!flow.wraps() || !moves(i)) return i;

		const size_t last = last_opportunity(i, i);
		if(last == text_flow::none) return i;

		size_t from = last + 1;
		while(from < i && (at(from).type == text_flow::box_end || at(from).skip))
			from++;

		for(size_t k = from; k < i; k++)
		{
			if(moves(k)) return from;
		}

		return i;
	}

	// an inline box's end edge that doesn't fit takes the word before it along; none: it stays
	size_t render_item_inline_context::flow_filler::tail_for_edge(size_t i) const
	{
		if(!flow.wraps() || at(i).width <= 0_px || last_text == text_flow::none || !too_wide(at(i).width)) return text_flow::none;
		if(!moves(last_text)) return text_flow::none;

		const size_t last = last_opportunity(last_text, last_text);
		if(last == text_flow::none) return text_flow::none;

		size_t from = last + 1;
		while(from < last_text && (at(from).type == text_flow::box_end || at(from).skip))
			from++;

		return from;
	}

	void render_item_inline_context::flow_filler::fit_tab(size_t i)
	{
		auto& t = flow.tokens[i];
		if(flow.is_tab(t)) t.width = flow.texts[t.source].el->tab_width(line().left() + width);
	}

	// tokens [from, to) are on the new line already
	void render_item_inline_context::flow_filler::open_line(size_t from, size_t to)
	{
		const auto& t = at(from);
		const auto& first = t.is_text() ? flow.texts[t.source].boxes.front() : flow.inlines[t.source];
		owner.new_box(std::make_unique<line_box_item>(first), kids, fmt_ctx);

		open = true;
		start = from;
		last_text = text_flow::none;
		width = line().width();

		for(size_t i = from; i < to; i++)
		{
			if(at(i).skip) continue;

			fit_tab(i);
			width += at(i).width;
			if(at(i).is_text()) last_text = i;
		}
	}

	void render_item_inline_context::flow_filler::next_line(size_t from, size_t to)
	{
		emit(from, false);
		open_line(from, to);
	}

	// as line_box::drop_line_end and drop_last_line_end, before the boxes are made
	void render_item_inline_context::flow_filler::drop_end_spaces(size_t end, bool last)
	{
		size_t i = end;
		bool break_dropped = false;

		for(; !last && i > start; i--)
		{
			auto& t = flow.tokens[i - 1];
			if(t.type == text_flow::line_break)
				break_dropped = true;
			else if(t.white)
				t.skip = true;
			else if(t.type != text_flow::box_start || break_dropped)
				break;
		}

		for(; i > start; i--)
		{
			auto& t = flow.tokens[i - 1];
			if(t.white)
				t.skip = true;
			else if(t.type != text_flow::line_break && t.type != text_flow::box_end && !(last && t.type == text_flow::box_start))
				break;
		}
	}

	text_line_piece render_item_inline_context::flow_filler::line_piece(const text_flow::token& t, pixel_t x) const
	{
		const auto& from = flow.piece_of(t);
		text_line_piece p;
		p.begin = from.begin;
		p.end = from.end;
		p.x = static_cast<float>(x);
		p.width = t.width;
		if(!from.part()) p.measured = from.width;

		p.word_back = from.word_back;
		p.word_ahead = from.word_ahead;
		p.kind = from.kind;
		p.part = from.part();
		p.skip = t.skip;
		p.lbi = !t.skip;
		return p;
	}

	render_item_inline_context::flow_box render_item_inline_context::flow_filler::take_box(uint32_t source)
	{
		auto& text = texts[source];
		const auto& from = flow.texts[source];
		const size_t k = text.made.size();

		flow_box b;
		if(text.reuse && k < from.boxes.size())
		{
			b.box = std::static_pointer_cast<render_text>(from.boxes[k]);
			b.was_shown = std::move(text.old_shown[k]);
		}
		else
		{
			b.box = new_render<render_text>(from.el);
			b.box->parent(from.holder);
		}

		if(text.before && k < text.before->lines.size())
		{
			b.box->adopt_damage(text.before->lines[k].damage);
			b.was_shown = std::move(text.before->lines[k].shown);
		}

		auto& box = *b.box;
		if(box.line_pieces()) box.set_line_pieces({});
		box.clear_glue();
		box.m_frag_begin = 0;
		box.m_frag_end = std::string::npos;
		box.m_frag_flags = render_text::frag_none;
		box.m_overflow_split = false;
		box.m_glued_width = 0_px;
		box.m_hyphen_width = 0_px;
		return b;
	}

	// collapsed spaces no box follows on the line go with the box before them, or get one that shows nothing
	void render_item_inline_context::flow_filler::settle_collapsed(uint32_t source)
	{
		auto& text = texts[source];
		if(text.collapsed.empty()) return;

		if(!text.made.empty() && !text.made.back().breaks)
		{
			auto& pieces = text.made.back().pieces;
			pieces.insert(pieces.end(), text.collapsed.begin(), text.collapsed.end());
		}
		else
		{
			flow_box b = take_box(source);
			b.on_line = false;
			b.pieces = std::move(text.collapsed);
			b.box->m_piece = static_cast<render_text::piece_kind>(b.pieces.front().kind);
			b.box->m_piece_begin = b.pieces.front().begin;
			b.box->m_piece_end = b.pieces.back().end;
			b.box->pos() = position();
			text.made.push_back(std::move(b));
		}

		text.collapsed.clear();
	}

	void render_item_inline_context::flow_filler::add_break(size_t i)
	{
		const auto& t = at(i);
		settle_collapsed(t.source);

		flow_box b = take_box(t.source);
		b.breaks = true;
		b.pieces.push_back(line_piece(t, line().left() + line().width()));
		b.start_x = line().left() + line().width();
		b.box->m_piece = render_text::piece_newline;
		b.box->m_piece_begin = b.pieces.front().begin;
		b.box->m_piece_end = b.pieces.front().end;
		b.box->m_extra_above = 0_px;
		b.box->pos() = position();

		auto item = std::make_unique<line_box_item>(b.box);
		item->set_rendered_min_width(0_px);
		item->set_rendered_natural_width(0_px);
		texts[t.source].made.push_back(std::move(b));
		owner.m_line_boxes.back()->add_item(std::move(item));
	}

	// one text's pieces from i on that are of one height; returns the token after them
	size_t render_item_inline_context::flow_filler::emit_text(size_t i, size_t end)
	{
		const uint32_t source = at(i).source;
		auto& text = texts[source];
		const auto& first = flow.piece_of(at(i));

		flow_box b = take_box(source);
		b.pieces = std::move(text.collapsed);
		text.collapsed.clear();
		b.start_x = line().left() + line().width();

		pixel_t across = 0_px;
		pixel_t widest = 0_px;
		size_t shown = 0;
		size_t shown_end = 0;

		size_t same = i;
		while(same < end && at(same).is_text() && at(same).source == source && at(same).type != text_flow::line_break)
			same++;

		b.pieces.reserve(b.pieces.size() + (same - i));

		for(; i < end; i++)
		{
			const auto& t = at(i);
			if(!t.is_text() || t.source != source || t.type == text_flow::line_break) break;

			const auto& p = flow.piece_of(t);
			if(!t.skip && (p.above != first.above || p.below != first.below)) break;

			b.pieces.push_back(line_piece(t, b.start_x + across));
			if(t.skip) continue;

			shown++;
			shown_end = p.end;
			across += t.width;
			if(!t.white) widest = std::max(widest, t.width);
		}

		auto& box = *b.box;
		const auto& css = box.css();
		box.m_piece = shown == 1 ? static_cast<render_text::piece_kind>(first.kind) : render_text::piece_word;
		box.m_piece_begin = first.begin;
		box.m_piece_end = shown_end;
		box.m_piece_font = css.get_font();
		box.m_extra_above = pixel_t(first.above);
		box.pos() = position(0_px, 0_px, across, css.get_font_metrics().height + (pixel_t(first.above) + pixel_t(first.below)));

		auto item = std::make_unique<line_box_item>(b.box);
		item->set_rendered_min_width(widest);
		item->set_rendered_natural_width(across);
		text.made.push_back(std::move(b));
		owner.m_line_boxes.back()->add_item(std::move(item));
		return i;
	}

	// the line's boxes, from tokens [start, end)
	void render_item_inline_context::flow_filler::emit(size_t end, bool last)
	{
		drop_end_spaces(end, last);

		for(size_t i = start; i < end;)
		{
			const auto& t = at(i);
			if(t.type == text_flow::box_start)
			{
				owner.m_line_boxes.back()->add_item(std::make_unique<lbi_start>(flow.inlines[t.source]));
				i++;
			}
			else if(t.type == text_flow::box_end)
			{
				owner.m_line_boxes.back()->add_item(std::make_unique<lbi_end>(flow.inlines[t.source]));
				i++;
			}
			else if(t.skip)
			{
				texts[t.source].collapsed.push_back(line_piece(t, line().left() + line().width()));
				i++;
			}
			else if(t.type == text_flow::line_break)
			{
				add_break(i);
				i++;
			}
			else
			{
				i = emit_text(i, end);
			}
		}

		start = end;
	}

	void render_item_inline_context::flow_filler::run()
	{
		for(auto& t : flow.tokens)
		{
			if(t.is_text()) continue;

			const auto& box = flow.inlines[t.source];
			if(t.type == text_flow::box_start)
			{
				box->clear_inline_boxes();
				box->calc_outlines(self_size.render_width);
			}

			t.width = t.type == text_flow::box_start ? box->content_offset_left() : box->content_offset_right();
		}

		const bool collapses = flow.collapses();
		bool was_space = false;

		for(size_t i = 0; i < flow.tokens.size(); i++)
		{
			auto& t = flow.tokens[i];
			if(t.is_text() && collapses)
			{
				t.skip = t.white && was_space;
				was_space = t.type != text_flow::word;
				if(t.skip) continue;
			}

			if(!open)
			{
				open_line(i, i);
			}
			else if(t.type == text_flow::box_end)
			{
				const size_t from = tail_for_edge(i);
				if(from != text_flow::none) next_line(from, i);
			}

			fit_tab(i);
			if(!holds(i))
			{
				next_line(tail_for(i), i);
				fit_tab(i);

				// the word a space took along fills the line
				if(flow.breaks_after_itself(t) && !holds(i))
				{
					next_line(i, i);
					fit_tab(i);
				}
			}

			// a space starts no line
			if(t.white && last_text == text_flow::none)
			{
				t.skip = true;
				continue;
			}

			width += t.width;
			if(t.is_text()) last_text = i;
		}

		emit(flow.tokens.size(), true);
		owner.finish_last_box(true, self_size);

		for(uint32_t i = 0; i < texts.size(); i++)
			settle_collapsed(i);
	}

	bool render_item_inline_context::can_flow(text_flow& flow, const containing_block_context& self_size, const formatting_context* fmt_ctx)
	{
		const auto& c = css();
		if(!text_flow::enabled() || m_balancing || !fmt_ctx || fmt_ctx->has_floats() || c.get_direction() == direction_rtl ||
		   c.get_writing_mode() != writing_mode_horizontal_tb || fx().m_vertical != 0 || fx().m_in_vertical ||
		   is_one_of(c.get_text_wrap(), text_wrap_balance, text_wrap_pretty) || c.get_text_align() == text_align_justify)
		{
			return false;
		}

		// line-clamp marks the words at its end
		for(render_item* p = this; p; p = p->m_parent.lock().get())
		{
			if(p->css().get_line_clamp() != 0) return false;
			if(p != this && p->src_el()->is_block_formatting_context()) break;
		}

		if(!flow.collect(shared_from_this())) return false;

		// overflow-wrap cuts a word wider than the line
		return !flow.wraps() || std::ranges::none_of(flow.tokens,
		                                             [&](const text_flow::token& t)
		                                             {
														 return t.type == text_flow::word && t.width > self_size.render_width &&
			                                                    !flow.piece_of(t).part() &&
			                                                    flow.texts[t.source].el->css().get_overflow_wrap() != overflow_wrap_normal;
													 });
	}

	void render_item_inline_context::lay_out_flow(text_flow& flow, const containing_block_context& self_size,
	                                              const containing_block_context& kids, formatting_context* fmt_ctx)
	{
		// the holders' children as the last damage check saw them
		std::vector<std::pair<render_item*, size_t>> holders{{this, dmg_children_sig(nullptr)}};
		for(const auto& box : flow.inlines)
			holders.emplace_back(box.get(), box->dmg_children_sig(nullptr));

		std::vector<flow_text> texts(flow.texts.size());
		for(size_t i = 0; i < texts.size(); i++)
		{
			auto& t = texts[i];
			const auto& boxes = flow.texts[i].boxes;
			t.from = &flow.texts[i];
			t.before = boxes.front()->as_text()->take_before();
			t.reuse = std::ranges::none_of(boxes, [](const auto& b) { return b->as_text()->m_scratch; });
			t.was_visible = std::ranges::any_of(boxes, [](const auto& b) { return !b->m_skip; });

			for(const auto& b : boxes)
			{
				if(t.reuse)
					t.old_shown.push_back(b->as_text()->shown_pieces());
				else if(!b->m_skip)
					t.old_damage.push_back(b->damage_snapshot());
			}

			if(t.before && t.before->lines.empty()) t.old_damage = std::move(t.before->pieces);
		}

		flow_filler{*this, flow, texts, self_size, kids, fmt_ctx}.run();

		bool replaced = false;
		for(size_t i = 0; i < texts.size(); i++)
			replaced = settle_flow_text(texts[i]) || replaced;

		// a kept positioned list may hold a box that is gone
		if(replaced) s_created.fetch_add(1, std::memory_order_relaxed);

		for(auto& [holder, sig] : holders)
		{
			if(holder->bx().m_dmg_children != sig) continue;

			// a text that came to show nothing is found by its missing box
			bool vanished = false;
			for(size_t i = 0; i < texts.size(); i++)
			{
				vanished = vanished || (flow.texts[i].holder.get() == holder && texts[i].was_visible &&
				                        std::ranges::none_of(texts[i].made, [](const flow_box& b) { return b.on_line; }));
			}

			if(!vanished) holder->bx_set(&box_part::m_dmg_children, holder->dmg_children_sig(nullptr));
		}

		// split_text gives the words back; the queue drops the pieces' sizes once the layout stays
		m_text_joined = true;
		m_flowed = true;
		m_laid_out_ms = document::join_clock_ms();
		if(!m_join_queued)
		{
			m_join_queued = true;
			src_el()->get_document()->queue_text_join(shared_from_this());
		}
	}

	// what a box that is gone painted, to be repainted with one that stays
	void render_item_inline_context::claim_area(render_item& box, const damage_state& old)
	{
		if(old.epoch == 0 || old.hidden || old.self.width <= 0_px || old.self.height <= 0_px) return;

		if(box.m_dmg_epoch == 0)
		{
			box.adopt_damage(old);
		}
		else if(box.m_dmg_epoch == old.epoch && box.m_dmg_in_fixed == old.in_fixed)
		{
			position& to = box.m_dmg_self;
			if(to.width <= 0_px || to.height <= 0_px)
			{
				to = old.self;
			}
			else
			{
				const pixel_t r = std::max(to.right(), old.self.right());
				const pixel_t b = std::max(to.bottom(), old.self.bottom());
				to.x = std::min(to.x, old.self.x);
				to.y = std::min(to.y, old.self.y);
				to.width = r - to.x;
				to.height = b - to.y;
			}
		}

		box.note_restyled();
		box.invalidate_ink();
	}

	static bool same_shown(const std::vector<text_line_piece>& a, const std::vector<text_line_piece>& b)
	{
		return std::ranges::equal(a, b, [](const text_line_piece& p, const text_line_piece& q)
		                          { return p.begin == q.begin && p.end == q.end && std::abs(p.x - q.x) < 1.0f / 64; });
	}

	// the boxes' final state, and the text's boxes in the tree; true when some box was replaced
	bool render_item_inline_context::settle_flow_text(flow_text& text)
	{
		const auto& from = *text.from;
		std::vector<std::shared_ptr<render_item>> made;
		made.reserve(text.made.size());

		const element* par = from.el->parent_ptr();
		const bool pattern = text.made.size() > 1 && par && has_line_pattern(par->css().get_text_decorations());
		bool changed = false;

		for(auto& b : text.made)
		{
			auto& box = *b.box;
			made.push_back(b.box);

			if(!b.on_line) box.skip(true);

			if(b.pieces.size() == 1)
			{
				const auto& p = b.pieces.front();
				box.m_piece = static_cast<render_text::piece_kind>(p.kind);
				box.m_piece_begin = p.begin - p.word_back;
				box.m_piece_end = p.end + p.word_ahead;
				box.m_piece_font = 0;
				if(p.part)
				{
					box.m_frag_begin = p.begin;
					box.m_frag_end = p.end;
					box.m_frag_size = size(box.m_pos.width, box.m_pos.height);
				}
				else if(!b.breaks)
				{
					box.m_piece_width = pixel_t(p.measured);
					box.m_piece_font = box.css().get_font();
				}
			}
			else
			{
				// moved with the line since
				const float dx = static_cast<float>(box.m_pos.x - b.start_x);
				for(auto& p : b.pieces)
					p.x += dx;

				if(b.on_line) box.m_piece = render_text::piece_word;
				box.set_line_pieces(std::move(b.pieces));
			}

			if(b.was_shown.empty() ? box.shows_pieces() : !same_shown(b.was_shown, box.shown_pieces()))
			{
				box.note_restyled();
				box.invalidate_ink();
				changed = true;
			}
		}

		// dots, dashes and waves run on through all the text's boxes on a line
		for(auto& b : text.made)
		{
			if(!pattern || !changed) break;

			b.box->note_restyled();
			b.box->invalidate_ink();
		}

		const auto shown = std::ranges::find_if(text.made, [](const flow_box& b) { return b.on_line; });
		if(shown != text.made.end())
		{
			auto& first = *shown->box;
			for(const auto& old : text.old_damage)
				claim_area(first, old);

			for(size_t i = made.size(); text.reuse && i < from.boxes.size(); i++)
			{
				if(!from.boxes[i]->m_skip) claim_area(first, from.boxes[i]->damage_snapshot());
			}

			for(size_t i = made.size(); text.before && i < text.before->lines.size(); i++)
				claim_area(first, text.before->lines[i].damage);
		}

		if(made == from.boxes) return false;

		auto& kids = from.holder->m_children;
		auto it = std::ranges::find(kids, from.boxes.front());
		for(size_t i = 0; i < from.boxes.size(); i++)
			it = kids.erase(it);

		kids.insert(it, made.begin(), made.end());
		replace_boxes(*from.el, from.boxes, made);
		return true;
	}

	void render_item_inline_context::drop_piece_tables(const render_item& holder)
	{
		for(const auto& child : holder.m_children)
		{
			if(!child->m_text_leaf)
			{
				if(dynamic_cast<render_item_inline*>(child.get())) drop_piece_tables(*child);
			}
			else if(auto* text = dynamic_cast<el_text*>(child->m_element.get()))
			{
				text->drop_piece_table();
			}
		}
	}
} // namespace yurba::html
