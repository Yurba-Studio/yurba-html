#include "render_inline_context.h"
#include "document.h"
#include "inline_context_internal.h"
#include "text_check.h"
#include "text_flow.h"
#include "el_text.h"
#include "line_box_internal.h"
#include "render_inline.h"

namespace yurba::html
{
	namespace
	{
		// walks the inline content as if it was laid out on one line
		struct inline_measurer
		{
				const containing_block_context& inner;
				formatting_context* fmt_ctx;
				const bool trace;

				pixel_t min_w = 0_px;
				pixel_t max_w = 0_px;
				pixel_t line = 0_px;                      // max-content width of the current line
				pixel_t pending_space = 0_px;             // collapsible spaces, counted once content follows them on the line
				pixel_t pending_run = 0_px;               // same, within the run; white-space: nowrap spaces don't break
				bool line_content = false;                // line has content, so a collapsible space at its start is skipped
				bool edges_only = false;                  // line has only inline box edges, so a space after them is at its start
				bool after_space = false;                 // last item was a collapsible space
				pixel_t run = 0_px;                       // width since the last break opportunity
				bool break_before = true;                 // break opportunity before the next item
				std::shared_ptr<render_item> prev_word;   // adjacent previous word, see line_box::break_between
				std::shared_ptr<render_item> word_before; // and the one right before it
				bool hyphen_before = false;               // previous fragment ended at a hyphenation point, handled there
				bool glue_next = false;                   // last item was an inline box's start edge
				bool space_break = false;                 // break_before comes from a space; then it is there after a box's end edge too
				bool nowrap_space = false;                // last item was a space that doesn't break, whatever follows
				bool nonspace = false;                    // line has content other than preserved spaces
				el_text* skip_split = nullptr;            // text whose overflow fragments count as one word

				// leading pre-wrap spaces hang when alone on the line, adding no min-content
				pixel_t lead_hang = 0_px;

				// A soft hyphen that ends a text shows its hyphen when the line breaks right after it (the next content follows
				// without a space) or the block ends there; a <br> or a space after it puts the line's end elsewhere (Chrome's)
				pixel_t trailing_min = 0_px;
				pixel_t trailing_hyphen = 0_px;
				bool trailing_pending = false;
				bool trailing_spaced = false;

				static bool wraps(white_space ws) { return ws != white_space_nowrap && ws != white_space_pre; }

				void end_line();
				void add(pixel_t w, pixel_t min_piece, bool breakable_before);
				void add_indent(const css_length& indent);
				void item(const std::shared_ptr<render_item>& el, iterator_item_type type);
				void settle_trailing(const std::shared_ptr<render_item>& el);
				void trace_item(const std::shared_ptr<render_item>& el, iterator_item_type type) const;
				void add_edge(const std::shared_ptr<render_item>& el, bool start);
				void add_float(const std::shared_ptr<render_item>& el);
				void add_atomic(const std::shared_ptr<render_item>& el);
				void add_space(const std::shared_ptr<render_item>& el);

				struct space_widths
				{
						pixel_t on_line; // on the only line
						pixel_t in_run;  // with a line break at every opportunity
				};

				space_widths tab_widths(const el_text& text, bool breaks) const;
				// false: collapsed
				bool add_space(bool white, bool breaks, white_space ws, const space_widths& width);
				void add_flow(const text_flow& flow);
				void add_word(const std::shared_ptr<render_item>& el);
				void finish();
		};

		void inline_measurer::end_line()
		{
			max_w = std::max(max_w, line);
			min_w = std::max(min_w, nonspace ? run : run - lead_hang);

			lead_hang = 0_px;
			line = 0_px;
			run = 0_px;
			pending_space = 0_px;
			pending_run = 0_px;
			line_content = false;
			edges_only = false;
			nonspace = false;
			after_space = false;
			break_before = true;
			nowrap_space = false;
		}

		void inline_measurer::add(pixel_t w, pixel_t min_piece, bool breakable_before)
		{
			if(trace)
			{
				fprintf(stderr, "  item w=%.2f piece=%.2f break=%d pending=%.2f pending_run=%.2f run=%.2f line=%.2f\n", (float) w,
				        (float) min_piece, (int) breakable_before, (float) pending_space, (float) pending_run, (float) run, (float) line);
			}

			if(breakable_before)
			{
				min_w = std::max(min_w, run);
				run = 0_px;
			}
			else
			{
				run += pending_run;
			}

			pending_run = 0_px;
			line += pending_space + w;
			pending_space = 0_px;

			glue_next = false;
			space_break = false;
			nowrap_space = false;
			nonspace = true;

			run += min_piece;
			min_w = std::max(min_w, run);

			line_content = true;
			edges_only = false;
			after_space = false;
		}

		void inline_measurer::add_indent(const css_length& indent)
		{
			if(!indent.is_predefined() && !indent.has_percentage() && indent.calc_percent(0_px) > 0_px)
			{
				pixel_t w = indent.calc_percent(0_px);
				line += w;
				run += w;
			}
		}

		// percentages are cyclic here and resolve against 0
		pixel_t edge_width(const std::shared_ptr<render_item>& r, bool start)
		{
			const auto& c = r->src_el()->css();

			auto len = [](const css_length& l)
			{
				return l.is_predefined() ? 0_px : l.calc_percent(0_px);
			};

			return start ? len(c.get_margins().left) + len(c.get_borders().left.width) + len(c.get_padding().left)
			             : len(c.get_margins().right) + len(c.get_borders().right.width) + len(c.get_padding().right);
		}

		void inline_measurer::settle_trailing(const std::shared_ptr<render_item>& el)
		{
			if(el->is_break())
				trailing_pending = false;
			else if(el->is_white_space())
				trailing_spaced = true;
			else
			{
				if(!trailing_spaced) min_w = std::max(min_w, trailing_min);
				trailing_pending = false;
			}
		}

		void inline_measurer::trace_item(const std::shared_ptr<render_item>& el, iterator_item_type type) const
		{
			const auto& src = el->src_el();
			const auto& c = src->css();
			std::string t;
			src->get_text(t);

			fprintf(stderr, "INTRINSIC-TRACE <%s> type %d display %d space %d/%d break %d ws %d break_before %d \"%s\"\n",
			        src->get_tagName(), (int) type, (int) c.get_display(), (int) el->is_space(), (int) el->is_white_space(),
			        (int) el->is_break(), (int) c.get_white_space(), (int) break_before, t.substr(0, 30).c_str());
		}

		void inline_measurer::add_edge(const std::shared_ptr<render_item>& el, bool start)
		{
			pixel_t w = edge_width(el, start);
			if(w == 0_px) return;

			// an end edge stays with the word before it; a space between them breaks after the edge
			if(start && break_before && line_content)
			{
				min_w = std::max(min_w, run);
				run = 0_px;
			}
			else
			{
				run += pending_run;
			}

			pending_run = 0_px;

			line += w;
			run += w;
			min_w = std::max(min_w, run);

			if(!line_content) edges_only = true;
			line_content = true;
			if(start || !space_break) break_before = space_break = false;
			glue_next = start;
		}

		void inline_measurer::add_float(const std::shared_ptr<render_item>& el)
		{
			auto s = el->intrinsic(inner, fmt_ctx);
			min_w = std::max(min_w, s.min_content);

			if(el->src_el()->css().get_clear() != clear_none)
			{
				max_w = std::max(max_w, line);
				line = 0_px;
			}

			line += s.max_content;
		}

		void inline_measurer::add_atomic(const std::shared_ptr<render_item>& el)
		{
			const auto& src = el->src_el();
			auto s = el->intrinsic(inner, fmt_ctx);
			bool wrap = wraps(src->parent() ? src->parent()->css().get_white_space() : white_space_normal);

			// between two elements it is the white-space of their common ancestor, not the parent's
			const bool junction = prev_word && line_box::junction_wraps(prev_word, el);
			add(s.max_content, s.min_content, (wrap || junction) && line_content && !glue_next && !nowrap_space);

			glue_next = false;
			break_before = wrap;
			prev_word.reset();
		}

		void inline_measurer::add_space(const std::shared_ptr<render_item>& el)
		{
			const auto& src = el->src_el();
			const white_space ws = src->css().get_white_space();

			size sz;
			auto* t = dynamic_cast<el_text*>(src.get());
			if(t)
				t->piece_size(el, sz);
			else
				src->get_content_size(sz, 0_px);

			const bool breaks = breaks_after_itself(el);
			space_widths width{sz.width, sz.width};
			if(t && !el->is_white_space() && el->as_text() && el->as_text()->m_piece == render_text::piece_tab)
				width = tab_widths(*t, breaks);

			if(add_space(el->is_white_space(), breaks, ws, width)) prev_word.reset();
		}

		inline_measurer::space_widths inline_measurer::tab_widths(const el_text& text, bool breaks) const
		{
			return {text.tab_width(line + pending_space), text.tab_width(breaks && break_before ? 0_px : run)};
		}

		bool inline_measurer::add_space(bool white, bool breaks, white_space ws, const space_widths& width)
		{
			if(breaks)
			{
				add(width.on_line, width.in_run, break_before);
				break_before = space_break = true;
				return true;
			}

			if(white)
			{
				// a wrapping space after a non-wrapping one still breaks
				if(!line_content || edges_only || after_space)
				{
					if(line_content && !edges_only && wraps(ws))
					{
						break_before = true;
						space_break = true;
						nowrap_space = false;
						pending_run = 0_px;
					}

					return false;
				}

				after_space = true;
				pending_space += width.on_line;
				nowrap_space = !wraps(ws);

				if(wraps(ws))
				{
					break_before = true;
					space_break = true;
				}
				else
				{
					pending_run += width.in_run;
					break_before = false;
				}
			}
			else
			{
				line += pending_space + width.on_line;
				pending_space = 0_px;
				line_content = true;
				edges_only = false;

				// spaces at a line start don't break
				if(ws == white_space_pre || !nonspace)
				{
					run += width.in_run;
					if(ws == white_space_pre)
						min_w = std::max(min_w, run);
					else
						lead_hang += width.in_run;

					break_before = false;
				}
				else
				{
					break_before = true;
					space_break = true;
				}

				nowrap_space = ws == white_space_pre;
			}

			return true;
		}

		// as item() for each box
		void inline_measurer::add_flow(const text_flow& flow)
		{
			size_t prev = text_flow::none;
			size_t before = text_flow::none;

			for(size_t i = 0; i < flow.tokens.size(); i++)
			{
				const auto& t = flow.tokens[i];
				switch(t.type)
				{
				case text_flow::box_start:
				case text_flow::box_end:
					add_edge(flow.inlines[t.source], t.type == text_flow::box_start);
					break;

				case text_flow::line_break:
					end_line();
					break;

				case text_flow::space:
				{
					const bool breaks = flow.breaks_after_itself(t);
					const auto width = flow.is_tab(t) ? tab_widths(*flow.texts[t.source].el, breaks) : space_widths{t.width, t.width};
					if(add_space(t.white, breaks, flow.spaces, width)) prev = text_flow::none;
					break;
				}

				case text_flow::word:
					add(t.width, t.width, break_before || (prev != text_flow::none && flow.wraps() && flow.break_between(prev, i, before)));
					break_before = false;
					before = prev;
					prev = i;
					break;
				}
			}
		}

		void inline_measurer::add_word(const std::shared_ptr<render_item>& el)
		{
			const auto& src = el->src_el();
			const white_space ws = src->css().get_white_space();
			auto* text = dynamic_cast<el_text*>(src.get());

			pixel_t w = 0_px;
			pixel_t hyphen = 0_px;
			bool hyphen_after = false;
			bool ends_text = false; // a fragment with a hyphen at the text's end (a trailing soft hyphen)
			bool glued = false;
			bool inner_break = false; // fragment after a break opportunity inside the word (word-break: break-all)

			if(text && skip_split == text && el->text_fragment() && (el->text_fragment()->m_frag_flags & render_text::frag_glue))
			{
				return;
			}

			skip_split = nullptr;
			if(el->text_fragment() && el->text_fragment()->m_overflow_split)
			{
				skip_split = text;

				size sz;
				text->piece_size(el, sz);
				w = sz.width;
				hyphen_before = false;
			}
			else if(auto* frag = el->text_fragment())
			{
				text->measure_fragment(*frag);
				w = frag->m_frag_size.width;
				hyphen_after = (frag->m_frag_flags & render_text::frag_hyphen) != 0;
				ends_text = frag->m_frag_end >= (frag->has_piece() ? frag->m_piece_end : text->display_text().size());
				hyphen = frag->m_hyphen_width;
				glued = (frag->m_frag_flags & render_text::frag_glue) != 0;
				inner_break = frag->m_frag_begin > (frag->has_piece() ? frag->m_piece_begin : 0) && !glued && !hyphen_before;
				hyphen_before = hyphen_after;
			}
			else
			{
				size sz;
				if(text)
					text->piece_size(el, sz);
				else
					src->get_content_size(sz, 0_px);

				w = sz.width;
				hyphen_before = false;
			}

			// the space's own white-space decides the opportunity after it
			bool breakable =
				!glued && (break_before || (inner_break && wraps(ws)) ||
			               (prev_word && line_box::junction_wraps(prev_word, el) && line_box::break_between(prev_word, el, word_before)));

			if(text && wraps(ws) && text->wraps_in_min_content(el.get()))
			{
				add(w, std::min(w, text->widest_character_width(el.get())), true);
				run = 0_px;
				break_before = true;
			}
			else
			{
				add(w, w, breakable);
				break_before = false;

				if(hyphen_after && wraps(ws))
				{
					if(ends_text)
					{
						trailing_min = run + hyphen;
						trailing_hyphen = hyphen;
						trailing_pending = true;
						trailing_spaced = false;
					}
					else
					{
						min_w = std::max(min_w, run + hyphen);
					}

					run = 0_px;
					break_before = true;
				}
			}

			word_before = std::move(prev_word);
			prev_word = el;
		}

		void inline_measurer::item(const std::shared_ptr<render_item>& el, iterator_item_type type)
		{
			if(trailing_pending && type == iterator_item_type_child) settle_trailing(el);
			if(trace) trace_item(el, type);

			// a <br> comes as a start and an end
			if(el->is_break() && type != iterator_item_type_child)
			{
				if(type == iterator_item_type_start_parent) end_line();
				return;
			}

			if(type == iterator_item_type_start_parent || type == iterator_item_type_end_parent)
			{
				add_edge(el, type == iterator_item_type_start_parent);
				return;
			}

			const auto& c = el->src_el()->css();
			if(c.get_position() == element_position_absolute || c.get_position() == element_position_fixed) return;

			if(c.get_float() != float_none)
				add_float(el);
			else if(el->is_break())
				end_line();
			else if(c.get_display() != display_inline_text)
				add_atomic(el);
			else if(el->is_space())
				add_space(el);
			else
				add_word(el);
		}

		void inline_measurer::finish()
		{
			if(trailing_pending)
			{
				min_w = std::max(min_w, trailing_min);
				line += trailing_hyphen;
			}

			end_line();
		}
	} // namespace

	// css-sizing-3 §5 intrinsic widths without a layout
	void render_item_inline_context::compute_intrinsic(const containing_block_context& cb, formatting_context* fmt_ctx,
	                                                   pixel_t& min_content, pixel_t& max_content, pixel_t& content_min)
	{
		text_flow flow;
		const bool vertical = css().get_writing_mode() != writing_mode_horizontal_tb || vertical_flow() != 0 || fx().m_in_vertical;
		const bool flows = !vertical && text_flow::enabled() && !intrinsic_trace() && flow.collect(shared_from_this());
		if(!flows) split_for_layout();

		if(vertical)
		{
			render_item::compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
			return;
		}

		for(const auto& child : m_children)
		{
			const auto& c = child->src_el()->css();
			if(!child->src_el()->is_inline() && c.get_float() == float_none && c.get_position() != element_position_absolute &&
			   c.get_position() != element_position_fixed)
			{
				render_item::compute_intrinsic(cb, fmt_ctx, min_content, max_content, content_min);
				return;
			}
		}

		calc_outlines(cb.render_width);

		// children's percentages of this width are cyclic
		containing_block_context inner =
			calculate_containing_block_context(cb).new_width(0_px, containing_block_context::size_mode_content);
		inner.intrinsic = true;

		// exactly zero: a negative width would leave overflow-wrap words split
		inner.width = 0_px;
		inner.render_width = 0_px;

		// YURBA_HTML_INTRINSIC_TRACE=<class or id> prints that box's items
		bool trace = false;
		if(const char* t = render_item::intrinsic_trace())
		{
			const char* id = src_el()->get_attr("id");
			const char* cls = src_el()->get_attr("class");
			trace = (id && strstr(id, t)) || (cls && strstr(cls, t));

			if(t[0] == '/')
			{
				std::string p = intrinsic_path(src_el());
				size_t n = strlen(t);
				trace = p.size() >= n && p.compare(p.size() - n, n, t) == 0;
			}
		}

		inline_measurer m{inner, fmt_ctx, trace};
		const bool indented = has_first_line();
		if(indented) m.add_indent(css().get_text_indent());

		go_inside_inline go_inside;
		inline_or_positioned_selector select;
		elements_iterator iter(true, &go_inside, &select);

		if(flows)
			m.add_flow(flow);
		else
			iter.process(shared_from_this(), [&](const std::shared_ptr<render_item>& el, iterator_item_type type) { m.item(el, type); });

		m.finish();

		if(flows && text_check::on())
		{
			split_for_layout();
			inline_measurer words{inner, fmt_ctx, false};
			if(indented) words.add_indent(css().get_text_indent());
			iter.process(shared_from_this(),
			             [&](const std::shared_ptr<render_item>& el, iterator_item_type type) { words.item(el, type); });

			words.finish();
			text_check::compare_widths(*src_el(), words.min_w, words.max_w, m.min_w, m.max_w);
		}

		finish_intrinsic(m.min_w, m.max_w, min_content, max_content, content_min);
	}
} // namespace yurba::html
