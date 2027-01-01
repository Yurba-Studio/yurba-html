#include <optional>
#include <set>
#include "html.h"
#include "document.h"
#include "element_animations.h"
#include "el_control.h"
#include "el_meter.h"
#include "el_canvas.h"
#include "el_embed.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"
#include "html_tag_internal.h"
#include "painted_renders.h"

namespace yurba::html
{
	namespace
	{
		bool tokens_use_vars(const css_token_vector& toks, const std::set<std::string>& names)
		{
			for(const auto& t : toks)
			{
				if(t.type == IDENT && names.contains(t.str())) return true;
				if(!t.value.empty() && tokens_use_vars(t.value, names)) return true;
			}

			return false;
		}

		void changed_names(const std::map<std::string, std::string>& a, const std::map<std::string, std::string>& b,
		                   std::set<std::string>& out)
		{
			for(const auto& kv : a)
			{
				auto it = b.find(kv.first);
				if(it == b.end() || it->second != kv.second) out.insert(kv.first);
			}

			for(const auto& kv : b)
			{
				if(!a.contains(kv.first)) out.insert(kv.first);
			}
		}

		// the classes that are in only one of the two values
		void changed_classes(const std::string& old_value, const std::string& new_value, bool quirks,
		                     std::vector<std::pair<attr_select_type, string_id>>& changed)
		{
			// the classes as views of the two values (two vectors of strings were made per class write); more than
			// 32 classes in either value take the old split
			auto split_views = [](std::string_view v, std::string_view* out, size_t cap) -> size_t
			{
				size_t n = 0;
				size_t i = 0;
				auto space = [](char c)
				{
					return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f';
				};

				while(i < v.size())
				{
					while(i < v.size() && space(v[i]))
						i++;

					const size_t start = i;
					while(i < v.size() && !space(v[i]))
						i++;

					if(i == start) break;
					if(n == cap) return cap + 1;

					out[n++] = v.substr(start, i - start);
				}

				return n;
			};

			std::string_view old_views[32];
			std::string_view new_views[32];
			const size_t old_n = split_views(old_value, old_views, 32);
			const size_t new_n = split_views(new_value, new_views, 32);

			if(old_n <= 32 && new_n <= 32)
			{
				auto add_missing = [&](const std::string_view* list, size_t n, const std::string_view* other, size_t other_n)
				{
					for(size_t i = 0; i < n; i++)
					{
						if(std::find(other, other + other_n, list[i]) != other + other_n) continue;

						std::string cls(list[i]);
						changed.emplace_back(select_class, _id(quirks ? lowcase(cls) : cls));
					}
				};

				add_missing(old_views, old_n, new_views, new_n);
				add_missing(new_views, new_n, old_views, old_n);
			}
			else
			{
				auto old_classes = split_string(old_value, whitespace, "", "");
				auto new_classes = split_string(new_value, whitespace, "", "");

				for(const auto& list : {&old_classes, &new_classes})
				{
					const auto& other = list == &old_classes ? new_classes : old_classes;
					for(const auto& cls : *list)
					{
						if(std::ranges::contains(other, cls)) continue;

						changed.emplace_back(select_class, _id(quirks ? lowcase(cls) : cls));
					}
				}
			}
		}

		// what a control, a plugin or a canvas shows of the attribute itself, with no style depending on it
		void control_attribute_changed(document& doc, const element::ptr& el, const std::string& name, int& level)
		{
			// a canvas is as large as its width and height say wherever no style sizes it
			if((name == "width" || name == "height") && dynamic_cast<el_canvas*>(el.get()))
			{
				doc.mark_layout_dirty(el);
				level = std::max(level, 1);
			}

			// an <embed> or <object> that became a frame (a PDF) or stopped being one has another box. The casts here run
			// for each attribute any script sets, so only the tags the engine makes these classes for are cast
			// (create_element()): a cast is tens of ns with MSVC's RTTI.
			const string_id tag = el->tag();
			if(auto plugin = tag == _embed_ || tag == _object_ ? dynamic_cast<el_embed*>(el.get()) : nullptr;
			   plugin && plugin->attribute_changed(name))
			{
				doc.tree_changed();
				level = std::max(level, 1);
			}

			// controls display some attributes even when no style depends on them
			if(auto ctl = tag == _input_ || tag == _textarea_ || tag == _select_ ? dynamic_cast<el_control*>(el.get()) : nullptr)
			{
				if(ctl->attribute_changed(name)) level = std::max(level, 1);
			}
			else if(auto meter = tag == _progress_ || tag == _meter_ ? dynamic_cast<el_meter*>(el.get()) : nullptr)
			{
				if(meter->attribute_changed(name)) level = std::max(level, 1);
			}
			else if(el->tag() == _option_ && (name == "selected" || name == "label" || name == "value"))
			{
				for(auto p = el->parent(); p; p = p->parent())
				{
					if(auto sel = dynamic_cast<el_control*>(p.get()))
					{
						if(sel->initialized())
						{
							sel->rebuild_text();
							level = std::max(level, 1);
						}

						break;
					}
				}
			}
		}
	} // namespace

	namespace
	{
		struct read_style
		{
				std::string path;
				uint64_t layout = 0;
				uint64_t inherited = 0;
				std::vector<std::tuple<std::string, std::string>> values;
				std::string rules;
		};

		// an animated element and what is below it show values of the moment
		void read_styles(const element::ptr& el, const std::string& above, std::vector<read_style>& out)
		{
			if(el->is_comment() || el->is_animated() || !el->initialized()) return;

			read_style s;
			s.path = above + "/" + el->get_tagName();
			if(const char* cls = el->get_attr("class")) s.path += "." + std::string(cls).substr(0, 40);

			s.layout = el->css().layout_signature();
			s.inherited = el->css().inherit_signature();
			s.values = el->css().dump_get_attrs();

			// what the last layout wrote into them: render_item_image::_render, render_item_svg::layout_foreign
			if(el->is_replaced()) std::erase_if(s.values, [](const auto& value) { return std::get<0>(value) == "line_height"; });

			if(const char* tag = el->get_tagName(); tag && lowcase(tag) == "foreignobject")
			{
				s.values.clear();
				s.layout = s.inherited = 0;
			}

			// of the restyled element only: below it a rule's state can wait for a restyle of its own
			if(above.empty())
			{
				for(const auto& used : el->used_styles())
				{
					s.rules += std::to_string(used.m_selector->m_sheet) + ":" + std::to_string(used.m_selector->m_pos);
					s.rules += used.m_used ? "+ " : "- ";
				}
			}

			// what is below it is restyled when it is shown
			const bool hidden = el->css().get_display() == display_none;
			const std::string path = s.path;
			out.push_back(std::move(s));
			if(hidden) return;

			// their content can be made after the restyle
			if(is_one_of(el->tag(), __tag_before_, __tag_after_)) return;

			for(const auto& child : el->children())
				read_styles(child, path, out);
		}

		void compare_styles(FILE* f, std::vector<read_style> now, std::vector<read_style> full)
		{
			// one side can be read before its ::before is made, or while a part of it is animated: what both have is compared
			if(now.size() != full.size())
			{
				const auto keep_common = [](std::vector<read_style>& of, const std::vector<read_style>& other)
				{
					std::unordered_set<std::string> paths;
					for(const auto& style : other)
						paths.insert(style.path);

					std::erase_if(of, [&](const read_style& style) { return !paths.contains(style.path); });
				};
				keep_common(now, full);
				keep_common(full, now);
			}

			if(now.size() != full.size())
			{
				fprintf(f, "BAD %zu elements, %zu after a full restyle: %s\n", now.size(), full.size(), full[0].path.c_str());
				return;
			}

			for(size_t i = 0; i < now.size(); i++)
			{
				const auto& a = now[i];
				const auto& b = full[i];
				if(a.rules != b.rules) fprintf(f, "BAD rules of %s: %s, full %s\n", b.path.c_str(), a.rules.c_str(), b.rules.c_str());

				if(a.layout == b.layout && a.inherited == b.inherited && a.values == b.values) continue;

				fprintf(f, "BAD %s layout %d inherited %d", b.path.c_str(), a.layout == b.layout, a.inherited == b.inherited);
				for(size_t v = 0; v < a.values.size() && v < b.values.size(); v++)
				{
					if(a.values[v] == b.values[v]) continue;

					fprintf(f, " %s: %s, full %s;", std::get<0>(a.values[v]).c_str(), std::get<1>(a.values[v]).c_str(),
					        std::get<1>(b.values[v]).c_str());
				}

				fprintf(f, "\n");
			}
		}
	} // namespace

	struct document::targets_restyle
	{
			struct style_before
			{
					uint64_t inherit = 0;
					uint64_t hand = 0;                                      // css_properties::child_signature
					std::optional<std::map<std::string, std::string>> vars; // if it declares some
					bool custom_changed = false;
					std::shared_ptr<css_properties> plain; // its style, if others can take what this change makes of it
					std::string custom;                    // with it
			};

			struct top_target
			{
					element::ptr el;
					std::vector<intptr_t> display_before;
					std::vector<std::shared_ptr<const element>> pseudo_before;
			};

			document& doc;
			const std::vector<element::ptr>& targets;
			const element* stop;
			// of the targets whose rules are known without matching (document::rules_after)
			std::unordered_map<const element*, std::shared_ptr<const matched_rules>> rules;

			std::vector<top_target> tops;
			std::vector<element::ptr> custom_changed;

			// nearest marked ancestor of each target, null for the topmost ones
			std::unordered_map<const element*, const element*> nearest;
			std::unordered_map<const element*, std::vector<element::ptr>> inner;
			std::unordered_map<const element*, style_before> before;

			targets_restyle(document& d, const std::vector<element::ptr>& t, const element* s) : doc(d), targets(t), stop(s) {}

			static uint64_t inherit_sig(const element::ptr& e, uint64_t* hand = nullptr);
			void find_nesting();
			bool one_by_one() const;
			static bool takes_known(const html_tag* tag);
			void rematch();
			void recompute(const element::ptr& el, bool nested);
			void recompute_inner(const element::ptr& el, const std::unordered_set<const element*>& computed);

			static void note(const element::ptr& el);
			static bool nothing_switched(document& doc, const element::ptr& el, const matched_rules* rules, const name_changes* names,
			                             bool own);
	};

	void document::targets_restyle::note(const element::ptr& el)
	{
		static const bool on = getenv("YURBA_HTML_RESTYLE_CHECK") != nullptr;
		if(on && !t_checking_styles) t_restyled.push_back(el);
	}

	void document::check_restyled(pixel_t max_width, pixel_t& ret)
	{
		if(t_restyled.empty() || t_checking_styles) return;

		static FILE* f = fopen(getenv("YURBA_HTML_RESTYLE_CHECK"), "a");
		if(!f) return;

		std::vector<element::ptr> restyled;
		std::unordered_set<const element*> seen;
		for(const auto& weak : std::exchange(t_restyled, {}))
		{
			auto el = weak.lock();
			if(!el) continue;

			if(el->get_document().get() != this)
			{
				t_restyled.push_back(weak);
				continue;
			}

			const element* top = el.get();
			while(top->parent_ptr())
				top = top->parent_ptr();

			if(top == m_root.get() && el->initialized() && seen.insert(el.get()).second) restyled.push_back(el);
		}

		if(restyled.empty()) return;

		std::vector<std::vector<read_style>> now(restyled.size());
		for(size_t i = 0; i < restyled.size(); i++)
			read_styles(restyled[i], "", now[i]);

		const bool quiet = m_quiet_restyle;
		t_checking_styles = m_quiet_restyle = true;

		for(const auto& el : restyled)
			restyle(el);

		// a layout makes the ::first-letter and ::first-line boxes again
		ret = render_pass(max_width, render_all);
		settle_container_sizes(max_width, ret);
		settle_first_lines(max_width, ret);

		t_checking_styles = false;
		m_quiet_restyle = quiet;

		for(size_t i = 0; i < restyled.size(); i++)
		{
			std::vector<read_style> full;
			read_styles(restyled[i], "", full);
			if(!now[i].empty() && !full.empty()) compare_styles(f, now[i], full);

			// so that a run without differences can be told from one that checked nothing
			fprintf(f, "ok %zu\n", now[i].size());
		}

		fflush(f);
	}

	std::pair<uint64_t, uint64_t> document::style_signatures(const std::shared_ptr<css_properties>& css, bool whole)
	{
		// one element's alone: keeping it would make the next write to it a copy
		if(css.use_count() < 2 || !style_cache_on())
		{
			if(whole) return css->inherit_signatures();
			return {0, css->child_signature()};
		}

		auto [it, fresh] = m_shared_signatures.try_emplace(css.get());
		if(fresh) it->second = {css, css->inherit_signatures()};
		return it->second.value;
	}

	// the same rules give the same style, unless an attribute the element itself reads changed; own: the names are its own
	bool document::targets_restyle::nothing_switched(document& doc, const element::ptr& el, const matched_rules* rules,
	                                                 const name_changes* names, bool own)
	{
		if(!rules) return false;

		auto tag = el->as_html_tag();
		if(!rules->same && !same_in_use(rules->used, tag->m_used_styles)) return false;

		// the rules that are off count when their state comes
		auto keep_rules = [&]()
		{
			if(rules->same) return;

			tag->m_used_styles = rules->used;
			tag->m_master_styles = rules->master;
		};

		if(own && !std::ranges::all_of(*names, own_name))
		{
			// a checkbox only looks different
			static const string_id checked_attr = _id("checked");
			const auto control = dynamic_cast<const el_control*>(el.get());
			if(!control || !control->is_checkable()) return false;
			if(!std::ranges::all_of(*names, [&](const auto& name) { return own_name(name) || name.second == checked_attr; })) return false;

			keep_rules();
			doc.refresh_checked(el);
			return true;
		}

		keep_rules();
		note(el);
		return true;
	}

	std::shared_ptr<const matched_rules> document::rules_after(html_tag* tag, const name_changes* names)
	{
		static const bool off = getenv("YURBA_HTML_NO_RULE_CHANGES") != nullptr;
		if(off || !names || !tag || !tag->initialized()) return nullptr;

		const css* const sheets[3] = {&m_master_css, &m_styles, &m_user_css};
		return tag->changed_rules(sheets, m_rule_changes, m_style_pool, *names);
	}

	// its style is what its rules, its parent and the custom properties above it make
	bool document::targets_restyle::takes_known(const html_tag* tag)
	{
		return tag->m_styles_computed && tag->m_layout_sig_valid && !tag->m_inline_changed && !tag->m_hints && !tag->m_anonymous &&
		       !tag->m_animations && !tag->m_hidden_stale && !tag->m_children_skipped && tag->animated_vars().empty() &&
		       tag->animated_props().empty() && !tag->rare().m_except_from;
	}

	const known_restyle* document::find_known_restyle(const html_tag* tag, const std::shared_ptr<const matched_rules>& rules) const
	{
		if(m_known_restyles.empty() || !style_cache_on() || m_counter_text || !targets_restyle::takes_known(tag)) return nullptr;

		const element* parent = tag->parent_ptr();
		if(!parent) return nullptr;

		for(const auto& known : m_known_restyles)
		{
			if(known.rules != rules || known.before != tag->css_shared() || known.parent != parent->css_shared()) continue;

			const auto* use = rules_with_vars::of(known);
			return !use || style::subst_vars_still(tag, *use->reads) ? &known : nullptr;
		}

		return nullptr;
	}

	void document::keep_known_restyle(html_tag* tag, const std::shared_ptr<const matched_rules>& rules,
	                                  const std::shared_ptr<css_properties>& before)
	{
		static const bool off = getenv("YURBA_HTML_NO_KNOWN_RESTYLES") != nullptr;
		if(off || !style_cache_on() || t_checking_styles || m_counter_text || !m_registered_properties.empty()) return;

		// before: one reference is the caller's; without another no element has that style
		if(m_known_restyles.size() >= 32 || before.use_count() < 2) return;

		// as it was before the transitions of this element
		const std::shared_ptr<css_properties> after = t_made_style.style;
		if(!after) return;

		// what targets_restyle::takes_known asks for, but for the transitions that began now
		if(tag->m_inline_changed || tag->m_hints || tag->m_anonymous || tag->m_hidden_stale || tag->m_children_skipped) return;
		if(tag->rare().m_except_from) return;

		// what is below reads its custom properties
		const bool uses_vars = !tag->m_var_decls.empty();
		if(uses_vars && !t_made_style.reads) return;
		if(tag->m_style.custom_properties_text() != t_made_style.custom_before) return;
		if(!tag->animated_vars().empty() || !tag->animated_props().empty()) return;

		const element* parent = tag->parent_ptr();
		if(!parent || tag->is_root() || tag->tag() == _body_ || parent->css().get_display() == display_contents) return;

		// the names of the attributes are the same for all with these rules
		if(tag->get_attr("style") || tag->get_attr("lang") || tag->get_attr("xml:lang")) return;

		// those whose compute_styles does more
		if(tag->is_replaced() || is_one_of(tag->tag(), _input_, _textarea_, _select_, _button_, _option_, _optgroup_, _progress_, _meter_,
		                                   _style_, _svg_, __tag_before_, __tag_after_))
		{
			return;
		}

		const auto& above = parent->css_shared();
		if(std::ranges::any_of(m_known_restyles, [&](const known_restyle& known)
		                       { return known.rules == rules && known.before == before && known.parent == above; }))
		{
			return;
		}

		const css_properties& now = *after;
		if(!now.get_animations().empty() || now.get_container_type() != container_type_normal) return;
		if(!now.get_transform().empty() || !before->get_transform().empty()) return;
		if(now.get_display() != before->get_display() || now.get_white_space() != before->get_white_space()) return;
		if(text_boxes_key(now) != text_boxes_key(*before)) return;
		if(now.positioned_key() != before->positioned_key()) return;

		const style::build_state state = tag->m_style.state();
		if(state.has_vars && !uses_vars) return;

		const uint64_t layout_sig = tag->m_animations ? after->layout_signature() : tag->m_layout_sig;
		known_restyle made;
		made.rules = rules;
		made.parent = parent->css_shared();
		made.before = before;
		made.after = after;
		made.used = tag->m_used_styles;
		made.props = tag->m_style.shared_props();
		made.ua_values = tag->m_style.shared_ua_values();
		made.state = state;
		made.layout_sig = layout_sig;
		made.change = before->layout_signature() == layout_sig ? known_restyle::change_paint : known_restyle::change_layout;

		const auto old_values = before->inherit_signatures();
		const auto new_values = after->inherit_signatures();
		made.same_inherited = old_values.second == new_values.second;
		made.same_for_children = old_values == new_values;

		if(uses_vars)
		{
			static_cast<const rules_with_vars&>(*rules).var_uses.push_back(
				{after, before.get(), above.get(), tag->m_var_decls.get(), t_made_style.reads});
		}

		m_known_restyles.push_back(std::move(made));
	}

	// whether the elements in it keep their styles
	static bool children_keep(const element* el, const known_restyle& known)
	{
		if(known.same_for_children) return true;

		// only its box changed, which a child reads through inherit
		const bool box_only = known.same_inherited && el->css().get_display() != display_inline;
		return std::ranges::none_of(el->children(),
		                            [&](const element::ptr& child)
		                            {
										const html_tag* tag = child->as_html_tag();
										return tag && (!box_only || tag->reads_parent_box() || child->tag() == _body_ ||
			                                           is_one_of(child->tag(), __tag_before_, __tag_after_));
									});
	}

	bool document::restyle_as_known(const element::ptr& el, const known_restyle& known)
	{
		if(!children_keep(el.get(), known)) return false;

		const bool same_inherited = known.same_inherited;
		const bool same_for_children = known.same_for_children;

		note_styled("element-known", el, false);
		note_svg_restyled(el.get());
		el->as_html_tag()->take_known(known);

		// the box of an inline element is what its texts are drawn with
		const bool texts = el->css().get_display() == display_inline ? !same_for_children : !same_inherited;
		if(texts)
		{
			for(const auto& child : el->children())
				child->compute_styles();
		}

		if(auto parent = el->parent(); parent && block_in_inline_context(el)) children_changed(parent);

		mark_restyled(el, texts, same_inherited);
		targets_restyle::note(el);
		return true;
	}

	void document::restyle_element(const element::ptr& el, const name_changes* names, bool own)
	{
		restyle_reason_scope reason_scope(this, "restyle_element");
		if(!m_finalized || !el || !m_root) return;

		auto tag = el->as_html_tag();
		if(!tag || !el->initialized())
		{
			restyle(el);
			return;
		}

		if(defer_hidden(el)) return;

		const auto rules = rules_after(tag, names);
		if(targets_restyle::nothing_switched(*this, el, rules.get(), names, own))
		{
			note_styled("element-same-rules", el, false);
			return;
		}

		restyle_by_rules(el, rules);
	}

	// rules: null if they have to be matched
	void document::restyle_by_rules(const element::ptr& el, const std::shared_ptr<const matched_rules>& rules)
	{
		auto tag = el->as_html_tag();
		const known_restyle* known = rules ? find_known_restyle(tag, rules) : nullptr;
		if(known && restyle_as_known(el, *known)) return;

		note_styled(rules ? "element-changed-rules" : "element", el, false);
		note_svg_restyled(el.get());

		// descendants are found by m_display_changed
		borrowed_list<intptr_t> displays(m_display_lists[0]);
		auto& display_before = displays.list;
		collect_display(el, display_before, nullptr, 1);

		std::vector<std::shared_ptr<const element>> pseudo_before;
		collect_pseudo(el, pseudo_before, false);

		size_t children_before = el->children().size();

		const bool computed_before = tag->m_styles_computed;
		std::string custom_before = tag->m_style.custom_properties_text();
		std::optional<std::map<std::string, std::string>> vars_before;
		if(computed_before && tag->m_style.has_custom()) vars_before = custom_values(tag);

		uint64_t hand_before = 0;
		uint64_t hand = 0;
		const uint64_t sig_before = computed_before ? tag->children_style_signature(&hand_before) : 0;
		const uint64_t layout_before = computed_before && render_item::layout_log_on() ? tag->css().layout_signature() : 0;

		bool computed_subtree = true;

		// matched again it gave its parts new rules
		const bool parts_changed =
			!rules && !known && std::ranges::any_of(el->children(), [](const element::ptr& child) { return is_field_part(child->tag()); });

		const std::shared_ptr<css_properties> plain_before =
			rules && !known && targets_restyle::takes_known(tag) ? tag->css_shared() : nullptr;

		if(known)
		{
			// taken whole below
		}
		else if(rules)
		{
			tag->take_rules(*rules);
		}
		else
		{
			rematch_scope scope;
			tag->match_rules(m_master_css, m_styles, m_user_css);
		}

		const bool custom_changed = tag->m_style.custom_properties_text() != custom_before;
		if(computed_before)
		{
			const int display_was = (int) tag->css().get_display();
			if(known)
			{
				tag->take_known(*known);
			}
			else
			{
				if(plain_before)
				{
					t_made_style.el = tag;
					t_made_style.custom_before = custom_before;
				}

				el->compute_styles(false);
			}

			if(plain_before)
			{
				keep_known_restyle(tag, rules, plain_before);
				t_made_style = {};
			}

			bool same = tag->children_style_signature(&hand) == sig_before;
			const bool skipped = !same && (skip_hidden_children(tag, display_was) || unhidden_pending(tag));

			if(!same && render_item::layout_log_on())
				log_rebuild(tag->css().layout_signature() != layout_before ? "children restyled: layout signature"
				                                                           : "children restyled: inherited",
				            el);

			if(skipped)
			{
				computed_subtree = false;
			}
			else if(!same)
			{
				// descendants substituted var() with the old values
				if(custom_changed)
				{
					tag->restore_vars();

					for(const auto& child : el->children())
						child->compute_styles();
				}
				else if(tag->css().get_display() != display_inline && hand == hand_before)
				{
					// Only the box changed, which a child reads only through inherit (background: inherit): those
					// children are restyled the same way, so their subtrees are restyled only if what they hand down
					// changed. YouTube's menus set body { position: fixed }, and every element below <body> was
					// restyled on each open and close.
					const elements_list children(el->children().begin(), el->children().end());
					for(const auto& child : children)
					{
						auto ct = child->as_html_tag();
						const bool pseudo =
							is_one_of(child->tag(), __tag_before_, __tag_after_) || (parts_changed && is_field_part(child->tag()));
						if(!pseudo && (!ct || (!ct->reads_parent_box() && child->tag() != _body_))) continue;

						if(!pseudo && ct->initialized() && child->parent() == el)
							restyle_element(child);
						else
							child->compute_styles();
					}

					computed_subtree = parts_changed; // the children restyled report their own changes
				}
				else
				{
					for(const auto& child : el->children())
						child->compute_styles();
				}
			}
			else
			{
				// only descendants that use a changed custom property
				bool vars_changed = false;
				if(custom_changed)
				{
					std::set<std::string> vars;
					changed_names(vars_before ? *vars_before : std::map<std::string, std::string>(), custom_values(tag), vars);

					vars_changed = !vars.empty();
					if(vars_changed) restyle_var_users(el, vars);
				}

				for(const auto& child : el->children())
				{
					if(is_one_of(child->tag(), __tag_before_, __tag_after_) || (parts_changed && is_field_part(child->tag())))
						child->compute_styles();
				}

				computed_subtree = vars_changed || parts_changed;
			}
		}
		else
		{
			if(custom_changed) tag->restore_vars();
			el->compute_styles();
		}

		if(el->children().size() != children_before)
		{
			children_changed(el);
			mark_restyled(el, computed_subtree, computed_before && hand == hand_before);
		}
		else
		{
			layout_changed(el, display_before, &pseudo_before, false, 1, computed_subtree, computed_before && hand == hand_before);
		}

		targets_restyle::note(el);
	}

	// A container got another size: the elements below it with a value in cq units or where an @container rule now
	// matches differently. Google's AI answer resized its containers while it streamed, and restyling their whole
	// subtrees took most of each frame.
	void document::restyle_container_rules(const element::ptr& container)
	{
		const int matched =
			select_match | select_match_with_before | select_match_with_after | select_match_first_letter | select_match_first_line;

		std::vector<element::ptr> targets;

		std::function<void(const element::ptr&)> walk = [&](const element::ptr& parent)
		{
			for(const auto& child : parent->children())
			{
				auto tag = child->as_html_tag();
				if(!tag || !child->initialized()) continue;

				if(child->css().uses_container_units())
				{
					targets.push_back(child);
					walk(child);
					continue;
				}

				for(const auto& used : child->used_styles())
				{
					const css_selector& sel = *used.m_selector;
					if(!sel.containers()) continue;

					bool now = sel.is_media_valid() && tag->container_queries_match(sel) && (child->select(sel, true) & matched) != 0;
					if(now == used.m_used) continue;

					targets.push_back(child);
					break;
				}

				walk(child);
			}
		};

		walk(container);

		if(targets.size() == 1)
			restyle_element(targets[0]);
		else if(!targets.empty())
			restyle_targets(targets, container.get());
	}

	// restyles only what el's changed names can affect, not its whole subtree
	namespace
	{
		// the elements below parent a selector with one of the keys can match
		void find_keyed(const element::ptr& parent, const key_set& keys, std::vector<element::ptr>& out)
		{
			for(const auto& child : parent->children())
			{
				auto tag = child->as_html_tag();
				if(!tag) continue;

				if(tag->has_selector_key(keys)) out.push_back(child);
				find_keyed(child, keys, out);
			}
		}

		// el and all below it that a rule can match for an element of the tree scope: those of the tree itself, those in a slot
		// and the ones named by ::part(). False if there are more than most.
		bool collect_all(const element::ptr& el, int scope, std::vector<element::ptr>& out, size_t most)
		{
			if(!el->as_html_tag()) return true;

			if(el->tree_scope() == scope || el->is_slotted() || el->get_attr("part"))
			{
				if(out.size() >= most) return false;
				out.push_back(el);
			}

			return std::ranges::all_of(el->children(), [&](const element::ptr& child) { return collect_all(child, scope, out, most); });
		}

		// no selector matches ::before, ::after and the parts of fields: they get their rules with their element
		void drop_pseudo(std::vector<element::ptr>& targets)
		{
			std::erase_if(targets, [](const element::ptr& t)
			              { return is_one_of(t->tag(), __tag_before_, __tag_after_) || is_field_part(t->tag()); });
		}
	} // namespace

	void document::restyle_invalidated(const element::ptr& el, const invalidation_set& set, const name_changes* names)
	{
		restyle_reason_scope reason_scope(this, "restyle_invalidated");
		style_source_scope src_scope("restyle_invalidated");

		if(set.whole && set.whole_depth <= 0)
		{
			restyle(el);
		}
		else
		{
			std::vector<element::ptr> targets;
			if(set.self) targets.push_back(el);

			if(set.whole)
			{
				std::function<void(const element::ptr&, int)> levels = [&](const element::ptr& parent, int depth)
				{
					for(const auto& child : parent->children())
					{
						if(!child->as_html_tag()) continue;

						targets.push_back(child);
						if(depth > 1) levels(child, depth - 1);
					}
				};

				levels(el, set.whole_depth);
			}

			if(set.slotted)
			{
				std::function<void(const element::ptr&)> slotted = [&](const element::ptr& parent)
				{
					for(const auto& child : parent->children())
					{
						if(!child->as_html_tag()) continue;

						if(child->is_slotted()) targets.push_back(child);
						slotted(child);
					}
				};

				slotted(el);
			}

			if(!set.keys.empty()) find_keyed(el, set.keys, targets);

			if(render_item::layout_log_on())
			{
				std::string k = "  targets " + std::to_string(targets.size()) + " keys:";
				for(auto key : set.keys)
				{
					// kind in the high bits
					k += " " + std::to_string((unsigned long long) (key >> 32)) + ":" + std::string(_s((string_id) (key & 0xffffffff)));
				}

				log_rebuild(k.c_str(), el);
			}

			if((set.whole || set.slotted) && targets.size() > 1)
			{
				std::unordered_set<const element*> seen;
				std::erase_if(targets, [&](const element::ptr& t) { return !seen.insert(t.get()).second; });
			}

			drop_pseudo(targets);
			if(targets.size() == 1)
			{
				restyle_element(targets[0], names, targets[0] == el);
			}
			else if(!targets.empty())
			{
				restyle_targets(targets, el->parent_ptr(), names, el.get());
			}
		}

		if((set.siblings || !set.sibling_keys.empty()) && el->parent())
		{
			std::vector<element::ptr> targets;
			std::vector<element::ptr> all;
			bool after = false;
			for(const auto& sibling : el->parent()->children())
			{
				if(auto tag = after ? sibling->as_html_tag() : nullptr)
				{
					if(set.siblings)
					{
						// the names tell which of them a rule switched for
						all.clear();
						if(names && collect_all(sibling, el->tree_scope(), all, 4096))
							targets.insert(targets.end(), all.begin(), all.end());
						else
							restyle(sibling);
					}
					else
					{
						if(tag->has_selector_key(set.sibling_keys)) targets.push_back(sibling);
						find_keyed(sibling, set.sibling_keys, targets);
					}
				}

				if(sibling == el) after = true;
			}

			drop_pseudo(targets);
			if(targets.size() == 1)
				restyle_element(targets[0], names, false);
			else if(!targets.empty())
				restyle_targets(targets, el->parent_ptr(), names, el.get());
		}
	}

	// restyles many elements in one pass: each target is re-matched, and each subtree recomputed once (a target
	// under another one is recomputed with it); stop: where the ancestor search for marked targets ends
	void document::restyle_targets(const std::vector<element::ptr>& all, const element* stop, const name_changes* names,
	                               const element* changed)
	{
		std::vector<element::ptr> targets;
		std::unordered_map<const element*, std::shared_ptr<const matched_rules>> known;
		{
			rematch_scope scope;
			for(const auto& t : all)
			{
				if(defer_hidden(t)) continue;

				auto rules = rules_after(t->as_html_tag(), names);
				if(targets_restyle::nothing_switched(*this, t, rules.get(), names, t.get() == changed)) continue;

				if(rules) known.emplace(t.get(), std::move(rules));
				targets.push_back(t);
			}
		}

		if(targets.empty()) return;

		const bool all_known = known.size() == targets.size();
		targets_restyle pass(*this, targets, stop);
		pass.rules = std::move(known);
		pass.find_nesting();

		// one by one they take what the same change made of another element (find_known_restyle)
		if(all_known && pass.one_by_one())
		{
			for(const auto& t : targets)
				restyle_by_rules(t, pass.rules[t.get()]);

			return;
		}

		pass.rematch();

		for(auto& top : pass.tops)
		{
			pass.recompute(top.el, false);
			layout_changed(top.el, top.display_before, &top.pseudo_before, true);
		}

		for(const auto& target : pass.custom_changed)
		{
			restyle(target);
		}

		for(const auto& top : pass.tops)
			targets_restyle::note(top.el);
	}

	uint64_t document::targets_restyle::inherit_sig(const element::ptr& e, uint64_t* hand)
	{
		auto t = e->as_html_tag();
		if(!t || !t->m_styles_computed) return 0;
		return t->children().empty() ? 0 : t->children_style_signature(hand);
	}

	void document::targets_restyle::find_nesting()
	{
		std::unordered_set<const element*> marked;
		for(const auto& target : targets)
			marked.insert(target.get());

		nearest.reserve(targets.size());
		for(const auto& target : targets)
		{
			const element* found = nullptr;
			for(auto p = target->parent(); p && p.get() != stop; p = p->parent())
			{
				if(marked.contains(p.get()))
				{
					found = p.get();
					break;
				}
			}

			nearest[target.get()] = found;
		}

		for(const auto& target : targets)
		{
			if(const element* n = nearest[target.get()]) inner[n].push_back(target);
		}
	}

	// whether no target needs to be computed with another: those above others have known results that leave these alone
	bool document::targets_restyle::one_by_one() const
	{
		return std::ranges::all_of(inner,
		                           [&](const auto& item)
		                           {
									   const element* above = item.first;
									   if(nearest.at(above)) return false;

									   const known_restyle* known = doc.find_known_restyle(above->as_html_tag(), rules.at(above));
									   return known && children_keep(above, *known);
								   });
	}

	void document::targets_restyle::rematch()
	{
		rematch_scope scope;
		for(const auto& target : targets)
		{
			bool nested = nearest[target.get()] != nullptr;
			if(!nested)
			{
				top_target top{target, {}, {}};
				collect_display(target, top.display_before);
				collect_pseudo(target, top.pseudo_before, true);
				tops.push_back(std::move(top));
			}

			auto tag = target->as_html_tag();
			if(!tag->initialized())
			{
				custom_changed.push_back(target);
				continue;
			}

			style_before& was = before[target.get()];
			was.inherit = inherit_sig(target, &was.hand);
			if(was.inherit && tag->m_style.has_custom()) was.vars = custom_values(tag);

			std::string custom_before = tag->m_style.custom_properties_text();

			if(auto it = rules.find(target.get()); it != rules.end())
			{
				if(takes_known(tag))
				{
					was.plain = tag->css_shared();
					was.custom = custom_before;
				}

				tag->take_rules(*it->second);
			}
			else
			{
				tag->match_rules(doc.m_master_css, doc.m_styles, doc.m_user_css);
			}

			if(tag->m_style.custom_properties_text() != custom_before)
			{
				was.custom_changed = true;
				tag->restore_vars();
			}
		}
	}

	// the targets nested in el, but for those already computed with a child of it
	void document::targets_restyle::recompute_inner(const element::ptr& el, const std::unordered_set<const element*>& computed)
	{
		auto in = inner.find(el.get());
		if(in == inner.end()) return;

		for(const auto& target : in->second)
		{
			bool done = false;
			if(!computed.empty())
			{
				for(const element* p = target.get(); p && p != el.get() && !done; p = p->parent_ptr())
					done = computed.contains(p);
			}

			if(!done) recompute(target, true);
		}
	}

	void document::targets_restyle::recompute(const element::ptr& el, bool nested)
	{
		doc.note_svg_restyled(el.get());

		auto tag = el->as_html_tag();
		const auto found = before.find(el.get());

		// A nested target whose custom properties changed: the var() declarations of everything below were put back
		if(!tag || found == before.end() || !found->second.inherit || (nested && found->second.custom_changed))
		{
			el->compute_styles();
			return;
		}

		const style_before& was = found->second;
		if(was.plain)
		{
			t_made_style.el = tag;
			t_made_style.custom_before = was.custom;
		}

		el->compute_styles(false);

		if(was.plain)
		{
			doc.keep_known_restyle(tag, rules.at(tag), was.plain);
			t_made_style = {};
		}

		// only the box changed, which children read through inherit (as in restyle_element)
		uint64_t hand = 0;
		const bool same = inherit_sig(el, &hand) == was.inherit;
		static const bool box_off = getenv("YURBA_HTML_NO_BOX_RESTYLE") != nullptr;
		const bool box_only = !same && !box_off && tag->css().get_display() != display_inline && hand == was.hand;

		if(!same && !box_only)
		{
			// recomputed inside the recursive call, so transitions see no change
			for(const auto& child : el->children())
				child->compute_styles();

			return;
		}

		// custom properties: only their users below
		if(was.vars || tag->m_style.has_custom())
		{
			std::set<std::string> vars;
			changed_names(was.vars ? *was.vars : std::map<std::string, std::string>(), custom_values(tag), vars);
			if(!vars.empty()) restyle_var_users(el, vars);
		}

		const bool matched = !rules.contains(el.get()); // and so gave its parts new rules
		static const std::unordered_set<const element*> none;
		std::optional<std::unordered_set<const element*>> computed;
		for(const auto& child : el->children())
		{
			const bool pseudo = is_one_of(child->tag(), __tag_before_, __tag_after_) || (matched && is_field_part(child->tag()));
			auto ct = box_only && !pseudo ? child->as_html_tag() : nullptr;

			// <body> takes the viewport's overflow from the root's
			if(!pseudo && (!ct || (!ct->reads_parent_box() && child->tag() != _body_))) continue;

			child->compute_styles();
			if(pseudo) continue;

			if(!computed) computed.emplace();
			computed->insert(child.get());
		}

		recompute_inner(el, computed ? *computed : none);
	}

	int document::pseudo_class_changed(const element::ptr& el, string_id cls)
	{
		if(!el || !m_finalized || !el->initialized() || !m_root) return 0;

		const std::string name = ":" + _s(cls);
		const std::pair<attr_select_type, string_id> changed[] = {{select_attr, _id(name)}};
		return names_changed(el, changed, name);
	}

	document::pending_restyle& document::pending_restyle_for(const element::ptr& el, bool by_names)
	{
		auto idx = m_pending_restyle_index.find(el.get());
		if(idx != m_pending_restyle_index.end() && idx->second < m_pending_restyles.size() &&
		   m_pending_restyles[idx->second].el.lock() == el)
		{
			auto& pending = m_pending_restyles[idx->second];
			pending.by_names = pending.by_names && by_names;
			return pending;
		}

		m_pending_restyle_index[el.get()] = m_pending_restyles.size();
		m_pending_restyles.push_back({el, {}});
		m_pending_restyles.back().by_names = by_names;
		return m_pending_restyles.back();
	}

	int document::names_changed(const element::ptr& el, std::span<const std::pair<attr_select_type, string_id>> changed,
	                            const std::string& name)
	{
		// :has() subjects are checked at the next render
		if(m_has_subjects)
		{
			int use = 0;
			for(const auto& [type, id] : changed)
			{
				use = std::max({use, m_styles.used_in_has(type, id), m_master_css.used_in_has(type, id), m_user_css.used_in_has(type, id)});
			}

			if(use) m_pending_structure.push_back({el, {}, {}, use == 2, ++m_structure_clock});
		}

		// 1 restyles the element, 2 other elements too
		int level = 0;
		for(const auto& [type, id] : changed)
		{
			level = std::max({level, m_master_css.dependency(type, id), m_styles.dependency(type, id), m_user_css.dependency(type, id)});
		}

		if(level >= 1)
		{
			invalidation_set set;

			if(level == 1)
				set.self = true;
			else
			{
				for(const auto& [type, id] : changed)
				{
					for(const css* sheet : {&m_master_css, &m_styles, &m_user_css})
					{
						sheet->invalidation_of(type, id, set);
					}
				}
			}

			if(render_item::layout_log_on())
			{
				std::string why = "attr " + name + " whole=" + std::to_string(set.whole) + " keys=" + std::to_string(set.keys.size()) +
				                  " siblings=" + std::to_string(set.siblings) + " [";

				for(const auto& [type, id] : changed)
					why += std::string(_s(id)) + " ";

				why += "]";
				log_rebuild(why.c_str(), el);
			}

			// deferred to the next render; indexed because the pending list can be long
			pending_restyle* same = &pending_restyle_for(el, true);
			for(const auto& name : changed)
			{
				if(!std::ranges::contains(same->names, name)) same->names.push_back(name);
			}

			if(set.whole)
			{
				int a = same->set.whole ? same->set.whole_depth : -1;
				int b = set.whole_depth == -1 ? 0 : set.whole_depth;
				same->set.whole_depth = a == -1 ? b : (a == 0 || b == 0) ? 0 : std::max(a, b);
			}

			same->set.whole = same->set.whole || set.whole;
			same->set.siblings = same->set.siblings || set.siblings;
			same->set.slotted = same->set.slotted || set.slotted;
			same->set.self = same->set.self || set.self;
			same->set.keys.insert(set.keys.begin(), set.keys.end());
			same->set.sibling_keys.insert(set.sibling_keys.begin(), set.sibling_keys.end());

			if(stats() && same->why.size() < 160)
			{
				for(const auto& [type, id] : changed)
				{
					same->why += type == select_class ? " ." : type == select_id ? " #" : " @";
					same->why += _s(id);
				}
			}

			m_layout_dirty = true;

			// Its ::backdrop is a box of its own just before it, styled by the rules of the element: a class added
			// to an open dialog changed the dialog and left the backdrop as it was.
			if(in_top_layer(el.get()))
			{
				element::ptr backdrop;
				if(auto par = el->parent())
				{
					for(const auto& child : par->children())
					{
						if(child == el) break;

						backdrop = child;
					}
				}

				if(backdrop && backdrop->tag() == __tag_backdrop_) pending_restyle_for(backdrop).set.self = true;
			}
		}

		return level;
	}

	bool document::sheets_read_attr(string_id name) const
	{
		return m_styles.dependency(select_attr, name) != 0 || m_user_css.dependency(select_attr, name) != 0 ||
		       m_styles.used_in_has(select_attr, name) != 0 || m_user_css.used_in_has(select_attr, name) != 0 ||
		       m_master_css.dependency(select_attr, name) > 1;
	}

	namespace
	{
		int disabled_changed(document& doc, const element::ptr& el)
		{
			int level = 0;
			for(string_id cls : {_disabled_, _enabled_, _read_only_, _read_write_})
				level = std::max(level, doc.pseudo_class_changed(el, cls));

			return level;
		}
	} // namespace

	int document_detail::fields_disabled_changed(document& doc, const element::ptr& el)
	{
		int level = 0;
		for(const auto& child : el->children())
		{
			if(!child->as_html_tag()) continue;

			// one with the attribute stays disabled
			if(is_one_of(child->tag(), _input_, _button_, _select_, _textarea_, _option_, _optgroup_, _fieldset_) &&
			   !child->get_attr("disabled"))
			{
				level = std::max({level, disabled_changed(doc, child), doc.validity_changed(child)});
			}

			level = std::max(level, fields_disabled_changed(doc, child));
		}

		return level;
	}

	int document::attribute_changed(const element::ptr& el, const std::string& name, const std::string& old_value,
	                                const std::string& new_value)
	{
		if(!el) return 0;

		if(name == "checked") join_radio_groups();
		validity_inputs_changed(el, name);

		// not styled yet: before the first render, or queued by queue_inserted, which styles it as it is then
		if(!m_finalized || !el->initialized())
		{
			if(auto ctl = dynamic_cast<el_control*>(el.get()))
				ctl->attribute_changed(name);
			else if(auto meter = el->tag() == _progress_ || el->tag() == _meter_ ? dynamic_cast<el_meter*>(el.get()) : nullptr)
			{
				meter->attribute_changed(name);
			}
			else if(el->tag() == _option_ && (name == "selected" || name == "label" || name == "value"))
			{
				// a script chooses an option while the page is parsed, or right after it wrote the <select>
				for(auto p = el->parent(); p; p = p->parent())
				{
					if(auto sel = dynamic_cast<el_control*>(p.get()))
					{
						sel->refresh_text();
						break;
					}
				}
			}

			return 0;
		}

		if(!m_root) return 0;

		// one vector per thread, reused: a call per attribute write allocated one (a nested call, which the work below
		// doesn't make today, gets its own)
		static thread_local std::vector<std::pair<attr_select_type, string_id>> t_changed;
		static thread_local int t_depth = 0;
		std::vector<std::pair<attr_select_type, string_id>> own_changed;
		auto& changed = t_depth == 0 ? t_changed : own_changed;
		changed.clear();
		t_depth++;

		struct depth_guard
		{
				~depth_guard() { t_depth--; }
		} guard;

		bool quirks = mode() == quirks_mode;
		if(name == "class")
		{
			changed_classes(old_value, new_value, quirks, changed);
		}
		else if(name == "id")
		{
			if(!old_value.empty()) changed.emplace_back(select_id, _id(quirks ? lowcase(old_value) : old_value));
			if(!new_value.empty()) changed.emplace_back(select_id, _id(quirks ? lowcase(new_value) : new_value));
		}
		else
		{
			changed.emplace_back(select_attr, _id(name));
		}

		// the browser's own rules for "checked" name only the control itself
		const bool only_control = name == "checked" && el->tag() == _input_ && !in_top_layer(el.get()) && !sheets_read_attr(_id(name));

		int level = 1;
		if(only_control)
			queue_inline_style(el, true);
		else
			level = names_changed(el, changed, name);

		// a presentational attribute: the element's hints are made again and it is restyled
		if(auto tag = el->as_html_tag(); tag && tag->presentational_attribute(name))
		{
			tag->remake_presentational_hints();

			pending_restyle_for(el).set.self = true;
			m_layout_dirty = true;
			level = std::max(level, 1);
		}

		// content: attr(): the restyle makes the pseudo-elements again
		if(el->may_have_pseudo_children() && m_content_attrs.contains(_id(name)))
		{
			pending_restyle_for(el).set.self = true;
			m_layout_dirty = true;
			level = std::max(level, 1);
		}

		// :dir() of everything inside follows the attribute
		if(name == "dir")
		{
			static const string_id dir_class = _id(":dir");
			if(std::max({m_master_css.dependency(select_attr, dir_class), m_styles.dependency(select_attr, dir_class),
			             m_user_css.dependency(select_attr, dir_class)}) > 0)
			{
				auto& set = pending_restyle_for(el).set;
				set.self = true;
				set.whole = true;
				set.whole_depth = 0;

				m_layout_dirty = true;
				level = std::max(level, 2);
			}
		}

		// its text gets boxes, or loses them
		if(name == "open" && el->tag() == _details_)
		{
			children_changed(el);
			level = std::max(level, 2);
		}

		if(name == "disabled")
		{
			level = std::max(level, disabled_changed(*this, el));
			if(is_one_of(el->tag(), _fieldset_, _select_, _optgroup_)) level = std::max(level, fields_disabled_changed(*this, el));
		}

		control_attribute_changed(*this, el, name, level);

		return level;
	}

	std::map<std::string, std::string> document::custom_values(const html_tag* t)
	{
		std::map<std::string, std::string> out;
		t->m_style.for_each_custom([&](string_id name, const css_token_vector& v) { out[_s(name)] = get_repr(v); });
		return out;
	}

	bool document::declarations_use_vars(const html_tag* t, const std::set<std::string>& names)
	{
		for(const auto& d : t->m_var_decls)
		{
			if(d.second.is<css_token_vector>() && tokens_use_vars(d.second.get<css_token_vector>(), names)) return true;
		}

		return false;
	}

	namespace
	{
		void note_subtree(const element::ptr& el, std::vector<std::pair<element::ptr, int>>* out)
		{
			out->emplace_back(el, (int) el->css().get_display());
			for(const auto& c : el->children())
				note_subtree(c, out);
		}
	} // namespace

	// restyles only descendants whose declarations use the changed custom properties
	void document::restyle_var_users(const std::shared_ptr<element>& parent, const std::set<std::string>& names, var_users* restyled)
	{
		for(const auto& child : parent->children())
		{
			auto t = child->as_html_tag();
			if(!t || !t->m_styles_computed) continue;

			// keyframes can use var() too and aren't in m_var_decls
			if(t->m_animations != nullptr || declarations_use_vars(t, names))
				restyle_var_user(child, names, restyled);
			else
				restyle_var_users(child, names, restyled);
		}
	}

	void document::restyle_var_user(const std::shared_ptr<element>& el, const std::set<std::string>& names, var_users* restyled)
	{
		auto t = el->as_html_tag();
		if(!t) return;

		if(auto doc = el->get_document()) doc->note_svg_restyled(el.get());

		uint64_t sig_before = t->children_style_signature();
		auto custom_before = custom_values(t);

		if(restyled) restyled->emplace_back(el, (int) el->css().get_display());

		t->m_style.restore_vars(t->m_var_decls.get());
		el->compute_styles(false);

		if(t->children_style_signature() != sig_before)
		{
			t->restore_vars();
			for(const auto& c : el->children())
			{
				if(restyled) note_subtree(c, restyled);
				c->compute_styles();
			}

			return;
		}

		std::set<std::string> next = names;
		changed_names(custom_before, custom_values(t), next);
		restyle_var_users(el, next, restyled);
	}

	// var() reads the ancestors' current values, so only the elements whose declarations use the changed properties
	// restyle, and only they are laid out again; the damage check repaints what they changed. Google's AI-mode input
	// bar animates two angles of a conic-gradient glow, and every frame re-matched and laid out the whole bar.
	bool document::restyle_animated_vars(const element::ptr& el, const std::set<std::string>& names)
	{
		if(!m_finalized || !el || !el->initialized()) return true;

		auto tag = el->as_html_tag();
		if(!tag || !tag->m_styles_computed) return false;

		restyle_reason_scope reason_scope(this, "animated vars");
		style_source_scope src_scope("animated vars");
		style_cache_scope cache(this);

		var_users restyled;

		// its keyframes set the properties; its own declarations may read them
		if(declarations_use_vars(tag, names))
			restyle_var_user(el, names, &restyled);
		else
			restyle_var_users(el, names, &restyled);

		for(const auto& [user, display] : restyled)
		{
			// a new box or none: the full way
			if((int) user->css().get_display() != display) return false;
		}

		for(const auto& [user, display] : restyled)
		{
			user->invalidate_paint();
			mark_layout_dirty(user);
		}

		if(!restyled.empty())
		{
			paint_changed();
			invalidate_content();
		}

		return true;
	}

	// Only el's style attribute changed: the matched rules are the same, and the subtree restyles only if inherited
	// values did.
	void document::refresh_inline_style(const element::ptr& el, html_tag* tag)
	{
		uint64_t sig_before = tag->children_style_signature();
		const uint64_t child_before = stats() ? tag->css().child_signature() : 0;
		auto custom_before = custom_values(tag);
		const int display_was = (int) tag->css().get_display();

		el->refresh_styles(false);
		el->compute_styles(false);

		bool same = tag->children_style_signature() == sig_before;
		const bool skip = !same && (skip_hidden_children(tag, display_was) || unhidden_pending(tag));

		if(stats())
		{
			std::string key = same ? "inline-same" : "inline-diff ";
			if(!same)
			{
				key += _s(tag->tag());
				if(const char* c = tag->get_attr("class")) key += "." + std::string(c).substr(0, 40);
				if(const char* st = tag->get_attr("style")) key += " {" + std::string(st).substr(0, 80) + "}";
				key += tag->children_style_signature() == tag->css().inherit_signature() ? " [full" : " [child";
				key += tag->css().child_signature() != child_before ? " changed]" : " same]";
			}

			note_styled(key.c_str(), el, !same);
		}

		std::set<std::string> vars;
		changed_names(custom_before, custom_values(tag), vars);

		// Only inherited values changed, so the matched rules are the same: recompute from the declared values with
		// var() restored instead of re-matching every descendant. Container style() queries can test an ancestor's
		// custom properties, so such documents re-match.
		static const bool rematch_env = getenv("YURBA_HTML_INHERIT_REMATCH") != nullptr;
		const bool rematch = rematch_env || m_container_queries;
		for(const auto& child : el->children())
		{
			if(skip) break;

			bool pseudo = child->tag() == __tag_before_ || child->tag() == __tag_after_;

			if(!same && !pseudo && rematch) child->refresh_styles();

			if(!same || pseudo)
			{
				if(!vars.empty() || (!same && !rematch))
				{
					if(auto ct = child->as_html_tag())
					{
						if(!ct->m_var_decls.empty()) ct->m_style.restore_vars(ct->m_var_decls.get());
						ct->restore_vars();
					}
				}

				child->compute_styles();
			}
		}

		if(same && !vars.empty()) restyle_var_users(el, vars);
	}

	namespace
	{
		// false only when nothing the selector tests depends on whether a control is checked
		bool reads_checked(const css_selector& sel)
		{
			static const string_id checked_attr = _id("checked");
			if(sel.m_cross_scope) return true;

			for(css_compound_ref ref = sel.chain(); ref; ref = ref.left())
			{
				for(const auto& attr : ref.attrs())
				{
					if(attr.type == select_attr && attr.name == checked_attr) return true;

					// the others can: :checked, :default, :indeterminate, :invalid and more
					if(attr.type == select_pseudo_class && attr.selector_list().empty() &&
					   !is_one_of(attr.name, _hover_, _active_, _focus_, _focus_visible_, _focus_within_, _disabled_, _enabled_))
					{
						return true;
					}

					for(const auto& nested : attr.selector_list())
					{
						if(reads_checked(*nested)) return true;
					}
				}
			}

			return false;
		}
	} // namespace

	void document::refresh_checked(const element::ptr& el)
	{
		static const bool off = getenv("YURBA_HTML_NO_CHECKED_STYLES") != nullptr;
		style_cache_scope cache(this);

		auto tag = el->as_html_tag();
		auto control = dynamic_cast<el_control*>(el.get());

		// all else its style is made from stays, and nothing hangs on the change: no transitions, no ::before
		auto only_look = [&]()
		{
			if(off || !m_finalized || !control || !control->is_checkable() || !el->initialized() || !style_cache_on()) return false;
			if(!tag->m_styles_computed || tag->m_inline_changed || tag->m_animations || !el->children().empty()) return false;

			const auto& css = el->css();
			if(!css.get_transitions().empty() || !css.get_animations().empty()) return false;

			return std::ranges::all_of(tag->m_used_styles,
			                           [&](const used_selector& used)
			                           {
										   const css_selector& sel = *used.m_selector;
										   if(sel.containers()) return false;
										   if(!reads_checked(sel)) return true;

										   const bool now = sel.is_media_valid() && tag->select(sel, true) != select_no_match;
										   return now == used.m_used;
									   });
		};

		const bool look = only_look();
		if(look && el->css().get_appearance() == appearance_none)
		{
			// it shows nothing of its own
			note_styled("checked-no-look", el, false);
			targets_restyle::note(el);
			return;
		}

		const std::shared_ptr<css_properties> before = el->css_shared();
		const int state = look ? control->look_state() : 0;

		if(look && !defer_hidden(el))
		{
			for(const auto& known : m_checked_styles)
			{
				if(known.before != before || known.state != state) continue;

				note_styled("checked-same-rules", el, false);
				targets_restyle::note(el);

				el->m_css.share(known.after);
				el->m_text_css.reset();
				tag->m_style_epoch++;
				note_style_change();

				for_painted_renders(el.get(),
				                    [](const std::shared_ptr<render_item>& ri)
				                    {
										ri->note_restyled();
										return true;
									});

				m_layout_dirty = true;
				return;
			}
		}

		refresh_style(el, true, false, true);

		// other controls had the same style
		if(look && before.use_count() > 1 && m_checked_styles.size() < 16) m_checked_styles.push_back({before, state, el->css_shared()});
	}

	void document::refresh_style(const element::ptr& el, bool layout, bool layer_only, bool inline_only)
	{
		g_last_restyle =
			!layout ? (layer_only ? "layer" : (inline_only ? "paint inline" : "paint")) : (inline_only ? "layout inline" : "layout");

		restyle_reason_scope reason_scope(this, "refresh_style");
		style_source_scope src_scope("refresh_style");
		style_cache_scope cache(this);

		// a still-queued inserted element picks up its current inline style when the queue is flushed
		if(!m_finalized || !el || !el->initialized()) return;
		if(defer_hidden(el)) return;

		std::vector<intptr_t> display_before;
		std::vector<std::shared_ptr<const element>> pseudo_before;

		const size_t max_boxes = 512;
		auto add_boxes = [&]()
		{
			for_painted_renders(el.get(),
			                    [&](const std::shared_ptr<render_item>& ri)
			                    {
									ri->get_rendering_boxes(
										[&](const position& box)
										{
											if(m_paint_boxes.size() < max_boxes)
												m_paint_boxes.push_back(box);
											else
												mark_paint_all();
										});
									return true;
								});
		};

		auto is_layer = [&]()
		{
			return el->css().get_opacity() < 1.0f || !el->css().get_transform().empty();
		};

		bool was_layer = is_layer();
		if(layout)
		{
			collect_display(el, display_before);
			collect_pseudo(el, pseudo_before, true);
		}
		else
		{
			add_boxes();
		}

		// matched rules are unchanged; the subtree restyles only if inherited values did
		auto tag = el->as_html_tag();
		if(inline_only && tag && tag->m_styles_computed)
		{
			refresh_inline_style(el, tag);
		}
		else
		{
			el->refresh_styles();
			el->compute_styles();
		}

		if(layout)
		{
			layout_changed(el, display_before, &pseudo_before, true);
		}
		else if(layer_only)
		{
			// stacking contexts change only when it becomes or stops being a layer
			el->invalidate_paint(true);
			el->set_layer_dynamic();
			for_painted_renders(el.get(),
			                    [](const std::shared_ptr<render_item>& ri)
			                    {
									ri->invalidate_ink();
									return true;
								});

			if(is_layer() != was_layer)
			{
				m_paint_generation++;
				invalidate_all_positioned();
			}

			add_boxes();
		}
		else
		{
			el->invalidate_paint();
			paint_changed();
			add_boxes();
		}

		// the root's (or body's) background paints the whole canvas
		if(paints_canvas(el)) mark_paint_all();
	}

	void document::restyle_all()
	{
		restyle_reason_scope reason_scope(this, "restyle_all");
		style_source_scope src_scope("restyle_all");

		// restyle_new_siblings' kept styles are the old ones.
		clear_share_sources();
		m_new_selectors.clear();
		m_regrouped.clear();
		m_new_keyframes.clear();
		m_new_font_families.clear();

		if(!m_finalized || !m_root) return;

		m_root->reset_styles();
		update_media_lists(m_media);
		apply_styles(m_root);

		m_tree_dirty = m_layout_dirty = true;
	}
} // namespace yurba::html
