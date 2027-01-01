#include "html.h"
#include "element_animations.h"
#include "element_animations_internal.h"
#include "html_tag.h"
#include "document.h"
#include "render_item.h"
#include <algorithm>
#include <cmath>
#include <format>

namespace yurba::html
{
	namespace
	{
		double transition_progress(double start, double delay, double duration, const easing_function& easing, double now)
		{
			if(std::isnan(start) || duration <= 0) return 0;

			double t = (now - start - delay) / duration;
			return easing.apply(std::max(0.0, std::min(1.0, t)));
		}
	} // namespace

	bool element_animations::custom_base(const html_tag* el, string_id name, css_token_vector& out)
	{
		// without the element's own animated values; an inherited one is the base
		auto* tag = const_cast<html_tag*>(el);
		std::map<string_id, css_token_vector> saved;
		tag->animated_vars_w().swap(saved);

		bool ok = el->get_custom_property(name, out);

		tag->animated_vars_w().swap(saved);
		return ok;
	}

	namespace
	{
		// the tree of the declaration that set animation-name: the @keyframes it names are looked up there first
		// (css-scoping, tree-scoped names)
		int keyframes_tree(const html_tag* el)
		{
			switch(el->cascaded_property(_animation_name_).m_context)
			{
			case context_host:
				return el->shadow_scope();

			case context_slot:
				if(auto slot = el->parent()) return slot->tree_scope();
				break;

			case context_part:
			{
				// the tree of the host whose shadow tree the part is in
				const int own = el->tree_scope();
				for(auto host = el->parent(); host; host = host->parent())
				{
					if(host->shadow_scope() == own) return host->tree_scope();
				}

				return 0;
			}

			case context_own:
				break;
			}

			return el->tree_scope();
		}
	} // namespace

	void element_animations::add_keyframe(const html_tag* el, animation_state& anim, const keyframe& frame, document* doc) const
	{
		style st = *frame.declarations;
		st.subst_vars(el);

		// a keyframe's easing applies until the next keyframe
		easing_function easing = anim.def.easing;
		const property_value& tf = st.get_property(_animation_timing_function_);
		if(tf.is<css_token_vector>())
		{
			for(const auto& tok : tf.get<css_token_vector>())
			{
				if(parse_easing_function(tok, easing)) break;
			}
		}

		int composite = anim.def.composite;
		const property_value& comp = st.get_property(_animation_composition_);
		if(comp.is<css_token_vector>())
		{
			for(const auto& tok : comp.get<css_token_vector>())
			{
				if(tok.type == IDENT) composite = animation_composite(tok.ident());
			}
		}

		if(frame.written)
		{
			for(const auto& [name, value] : *frame.written)
			{
				if(not_animatable(name) || animated_as_value(name)) continue;

				auto& track = anim.written_tracks[_id(name)];

				written_point pt;
				pt.offset = frame.offset;
				pt.value = value;
				pt.easing = easing;
				pt.composite = composite;

				if(!track.empty() && track.back().offset == frame.offset)
					track.back() = pt;
				else
					track.push_back(pt);
			}
		}

		// registered custom properties interpolate; others are discrete
		st.for_each_custom(
			[&](string_id name, const css_token_vector& value)
			{
				custom_point pt;
				pt.offset = frame.offset;
				pt.easing = easing;

				const registered_property* reg = doc ? doc->get_registered_property(name) : nullptr;
				if(reg && reg->kind != registered_property::k_any)
				{
					if(!parse_typed_value(value, reg->kind, pt.value, doc, el->css().get_font_metrics())) return;
				}
				else
				{
					pt.tokens = value;
				}

				auto& track = anim.custom_tracks[name];
				if(!track.empty() && track.back().offset == frame.offset)
					track.back() = pt;
				else
					track.push_back(pt);
			});

		for(int p = 0; p < ap_count; p++)
		{
			anim_value value;
			if(!keyframe_value(el, st, p, value)) continue;

			auto& track = anim.tracks[p];
			if(!track.empty() && track.back().offset == frame.offset)
			{
				track.back().value = value;
				track.back().easing = easing;
				track.back().composite = composite;
			}
			else
			{
				track.push_back({frame.offset, value, easing, composite});
			}
		}
	}

	void element_animations::compute_tracks(html_tag* el, animation_state& anim) const
	{
		for(auto& track : anim.tracks)
			track.clear();

		anim.custom_tracks.clear();
		anim.written_tracks.clear();

		auto doc = el->get_document();

		for(const auto& frame : anim.rule->frames)
			add_keyframe(el, anim, frame, doc.get());

		for(auto& [name, track] : anim.custom_tracks)
		{
			if(track.empty()) continue;

			custom_point base;
			base.easing = anim.def.easing;

			const registered_property* reg = doc ? doc->get_registered_property(name) : nullptr;
			css_token_vector tokens;
			bool has = custom_base(el, name, tokens);

			if(reg && reg->kind != registered_property::k_any)
			{
				if(!has || !parse_typed_value(tokens, reg->kind, base.value, doc.get(), el->css().get_font_metrics()))
				{
					base.value = track.front().offset > 0 ? track.front().value : track.back().value;
				}
			}
			else if(has)
			{
				base.tokens = tokens;
			}

			if(track.front().offset > 0)
			{
				base.offset = 0;
				track.insert(track.begin(), base);
			}

			if(track.back().offset < 1)
			{
				base.offset = 1;
				track.push_back(base);
			}
		}

		for(int p = 0; p < ap_count; p++)
		{
			auto& track = anim.tracks[p];
			if(track.empty()) continue;

			if(track.front().offset > 0) track.insert(track.begin(), {0, m_base[p], anim.def.easing, 2});
			if(track.back().offset < 1) track.push_back({1, m_base[p], anim.def.easing, 2});
		}
	}

	void element_animations::transitions_changed(const css_properties& css, const anim_value* new_base, const css_properties* old_css,
	                                             double now)
	{
		anim_value read_old;
		auto old = [&](int p) -> const anim_value&
		{
			get_value(*old_css, p, read_old);
			return read_old;
		};

		const auto& defs = css.get_transitions();
		uint64_t small[8];
		std::vector<uint64_t> large;
		uint64_t* masks = defs.size() <= 8 ? small : (large.resize(defs.size()), large.data());

		uint64_t covered = 0;
		for(size_t i = 0; i < defs.size(); i++)
			covered |= masks[i] = transition_mask(defs[i].property);

		for(int p = 0; p < ap_count; p++)
		{
			// neither a transition for it nor one running
			if(!(covered >> p & 1) && m_transitions.empty()) continue;

			const css_transition* def = nullptr;
			for(size_t i = 0; i < defs.size(); i++)
			{
				if(masks[i] >> p & 1) def = &defs[i];
			}

			auto running =
				std::find_if(m_transitions.begin(), m_transitions.end(), [p](const transition_state& tr) { return tr.property == p; });
			if(running != m_transitions.end())
			{
				if(!def)
				{
					m_transitions.erase(running);
					continue;
				}

				if(values_equal(p, running->to, new_base[p])) continue;
			}
			else if(!def || values_equal(p, m_has_base ? m_base[p] : old(p), new_base[p]))
			{
				continue;
			}

			if(ap_is_length(p) && !def->allow_discrete && !lengths_interpolable(old(p).length, new_base[p].length, p))
			{
				if(running != m_transitions.end()) m_transitions.erase(running);
				continue;
			}

			transition_state tr;
			tr.property = p;
			tr.from = old(p);
			tr.to = new_base[p];
			tr.duration = def->duration;
			tr.delay = def->delay;
			tr.easing = def->easing;
			tr.reversing_adjusted_start = tr.from;

			// reversing a running transition shortens it
			if(running != m_transitions.end() && values_equal(p, running->reversing_adjusted_start, new_base[p]))
			{
				double progress = transition_progress(running->start, running->delay, running->duration, running->easing, now);
				tr.reversing_factor = std::max(0.0, std::min(1.0, progress * running->reversing_factor + (1 - running->reversing_factor)));

				tr.duration *= tr.reversing_factor;
				if(tr.delay < 0) tr.delay *= tr.reversing_factor;
				tr.reversing_adjusted_start = running->to;
			}

			// a read in this task already sees it past its start
			if(tr.delay < 0) tr.start = now;

			if(running != m_transitions.end())
			{
				*running = tr;
			}
			else
			{
				m_transitions.push_back(tr);
			}
		}
	}

	void element_animations::animations_changed(html_tag* el, bool displayed, double now)
	{
		// an animation keeps running as long as its name stays
		std::vector<animation_state> animations;
		if(displayed)
		{
			int names_tree = -1;
			for(const auto& def : el->css().get_animations())
			{
				if(def.name.empty()) continue;

				if(names_tree < 0) names_tree = keyframes_tree(el);

				auto rule = el->get_document()->get_keyframes(def.name, names_tree);
				if(!rule) continue;

				animation_state anim;
				auto it = std::find_if(m_animations.begin(), m_animations.end(),
				                       [&](const animation_state& a) { return a.def.name == def.name; });
				if(it != m_animations.end())
				{
					anim = std::move(*it);
					m_animations.erase(it);

					const bool paused = anim.script_paused.value_or(def.paused);
					if(!std::isnan(anim.start))
					{
						if(paused && !anim.def.paused)
						{
							anim.pause_time = now;
						}
						else if(!paused && anim.def.paused && anim.pause_time >= 0)
						{
							anim.start += now - anim.pause_time;
							anim.pause_time = -1;
						}
					}
				}

				anim.def = def;
				anim.def.paused = anim.script_paused.value_or(def.paused);
				anim.rule = rule;

				compute_tracks(el, anim);
				animations.push_back(std::move(anim));
			}
		}

		// script animations stay but their em, currentcolor and inherit follow the style
		for(auto& anim : m_animations)
		{
			if(!anim.script_id) continue;

			compute_tracks(el, anim);
			animations.push_back(std::move(anim));
		}

		m_animations = std::move(animations);
	}

	void element_animations::style_changed(html_tag* el, double now, const css_properties* old_css)
	{
		t_size_keywords = el->css().extra().interpolate_size == 1;
		m_owner = el;

		const css_properties& css = el->css();
		bool not_displayed = css.get_display() == display_none;

		anim_value new_base[ap_count];
		snapshot(css, new_base);

		if(not_displayed || !old_css)
		{
			m_transitions.clear();
			m_written_transitions.clear();
		}
		else
		{
			transitions_changed(css, new_base, old_css, now);
		}

		for(int p = 0; p < ap_count; p++)
		{
			m_base[p] = new_base[p];
		}

		m_has_base = true;

		animations_changed(el, !not_displayed, now);

		if(not_displayed || !old_css)
		{
			m_custom_transitions.clear();
			m_custom_base.clear();
		}

		if(!not_displayed) custom_transitions_changed(el, now);
	}

	namespace
	{
		bool typed_equal(const typed_value& a, const typed_value& b)
		{
			return a.kind == b.kind && a.number == b.number && a.percent == b.percent && a.color == b.color;
		}

		std::string tokens_text(const css_token_vector& tokens)
		{
			std::string ret;
			for(const auto& t : tokens)
				ret += t.get_repr(true);

			return ret;
		}
	} // namespace

	void element_animations::custom_transitions_changed(html_tag* el, double now)
	{
		auto doc = el->get_document();
		if(!doc) return;

		const auto& defs = el->css().get_transitions();
		// all covers no custom properties, as in Chrome
		std::vector<string_id> names;
		for(const auto& d : defs)
		{
			if(d.property.size() > 2 && d.property[0] == '-' && d.property[1] == '-') names.push_back(_id(d.property));
		}

		std::erase_if(m_custom_transitions, [&](const custom_transition& tr) { return !std::ranges::contains(names, tr.name); });

		for(string_id name : names)
		{
			const registered_property* reg = doc->get_registered_property(name);
			if(!reg || reg->kind == registered_property::k_any) continue;

			css_token_vector tokens;
			typed_value value;
			if(!custom_base(el, name, tokens) || !parse_typed_value(tokens, reg->kind, value, doc.get(), el->css().get_font_metrics()))
			{
				m_custom_base.erase(name);
				continue;
			}

			auto old = m_custom_base.find(name);
			if(old != m_custom_base.end() && !typed_equal(old->second, value))
			{
				const css_transition* def = nullptr;
				for(const auto& d : defs)
				{
					if(_id(d.property) == name) def = &d;
				}

				auto running = std::find_if(m_custom_transitions.begin(), m_custom_transitions.end(),
				                            [&](const custom_transition& tr) { return tr.name == name; });
				bool same_target = running != m_custom_transitions.end() && typed_equal(running->to, value);

				if(def && def->duration > 0 && !same_target)
				{
					custom_transition tr;
					tr.name = name;
					tr.from = old->second;
					tr.to = value;
					tr.duration = def->duration;
					tr.delay = def->delay;
					tr.easing = def->easing;

					// Start from the value shown now.
					if(running != m_custom_transitions.end())
					{
						double t = std::isnan(running->start) ? 0 : now - running->start - running->delay;
						if(t > 0 && running->duration > 0)
						{
							tr.from =
								interpolate_typed(running->from, running->to, running->easing.apply(std::min(1.0, t / running->duration)));
						}
						else
						{
							tr.from = running->from;
						}

						*running = tr;
					}
					else
					{
						m_custom_transitions.push_back(tr);
					}
				}
				else if(!def && running != m_custom_transitions.end())
				{
					m_custom_transitions.erase(running);
				}
			}

			m_custom_base[name] = value;
		}
	}

	void element_animations::start_pending(double now)
	{
		for(auto& tr : m_transitions)
		{
			if(std::isnan(tr.start)) tr.start = now;
		}

		for(auto& tr : m_custom_transitions)
		{
			if(std::isnan(tr.start)) tr.start = now;
		}

		for(auto& anim : m_animations)
		{
			if(std::isnan(anim.start))
			{
				anim.start = now;
				if(anim.def.paused) anim.pause_time = now;
			}
		}
	}

	web_color element_animations::shown_color(double now, size box) const
	{
		anim_value shown = m_base[ap_color];

		for(const auto& anim : m_animations)
		{
			anim_value value;
			if(!anim.tracks[ap_color].empty() && animation_value(anim, ap_color, now, box, shown, shown.color, value)) shown = value;
		}

		for(const auto& tr : m_transitions)
		{
			if(tr.property != ap_color) continue;

			const double t = std::isnan(tr.start) ? 0 : now - tr.start - tr.delay;
			if(t <= 0)
				shown = tr.from;
			else if(t < tr.duration)
				shown = interpolate(ap_color, tr.from, tr.to, tr.easing.apply(t / tr.duration), box);
			else
				shown = m_base[ap_color];
		}

		return shown.color;
	}

	bool element_animations::animation_value(const animation_state& anim, int prop, double now, size box, const anim_value& underlying,
	                                         const web_color& current, anim_value& out) const
	{
		const auto& track = anim.tracks[prop];

		double progress;
		if(!animation_progress(anim, now, progress)) return false;

		size_t i = 0;
		while(i + 2 < track.size() && track[i + 1].offset <= progress)
			i++;

		const track_point& k1 = track[i];
		const track_point& k2 = track[i + 1];
		double span = k2.offset - k1.offset;
		double t = span > 0 ? (progress - k1.offset) / span : 1;

		if(!k1.composite && !k2.composite)
		{
			out = interpolate(prop, k1.value, k2.value, k1.easing.apply(t), box, current);
			return true;
		}

		auto composed = [&](const track_point& k)
		{
			return k.composite == 2 ? underlying : k.composite == 1 ? add_value(prop, underlying, k.value) : k.value;
		};

		t_keep_size = k1.composite == 1 || k2.composite == 1;
		out = interpolate(prop, composed(k1), composed(k2), k1.easing.apply(t), box, current);
		t_keep_size = false;
		return true;
	}

	// false if the animation has no effect now
	bool element_animations::animation_progress(const animation_state& anim, double now, double& progress) const
	{
		if(anim.script_id)
		{
			progress = anim.script_progress;
			return !std::isnan(progress);
		}

		if(anim.cancelled) return false;

		const auto& def = anim.def;
		double duration = def.duration;
		double time = std::isnan(anim.start) ? 0 : (anim.pause_time >= 0 ? anim.pause_time : now) - anim.start;
		double elapsed = time - def.delay;
		double active = def.duration > 0 && def.iterations > 0 ? def.duration * def.iterations : 0;
		double iterations = def.iterations;

		if(def.scroll_driven())
		{
			// the scroll range is one iteration with no delay, end included
			double t;
			if(!m_owner || !scroll_progress(m_owner, def, t)) return false;

			if(!std::isfinite(iterations)) iterations = 1;
			duration = 1;
			active = iterations;
			elapsed = t * iterations;

			if(t >= 1 && t < 1 + 1e-9)
			{
				double overall = iterations;
				double it = std::floor(overall);
				progress = overall - it;
				if(progress == 0 && overall > 0)
				{
					progress = 1;
					it -= 1;
				}

				bool odd = std::fmod(it, 2.0) >= 1;
				if(def.direction == css_animation::reverse || (def.direction == css_animation::alternate && odd) ||
				   (def.direction == css_animation::alternate_reverse && !odd))
				{
					progress = 1 - progress;
				}

				return true;
			}
		}

		double iteration;
		if(elapsed < 0)
		{
			if(def.fill_mode != css_animation::fill_backwards && def.fill_mode != css_animation::fill_both) return false;

			progress = 0;
			iteration = 0;
		}
		else if(elapsed >= active)
		{
			if(def.fill_mode != css_animation::fill_forwards && def.fill_mode != css_animation::fill_both) return false;

			double overall = iterations;
			iteration = std::floor(overall);
			// an infinite 0s animation would give inf - inf
			progress = std::isfinite(overall) ? overall - iteration : 0;
			if(progress == 0 && overall > 0)
			{
				progress = 1;
				iteration -= 1;
			}
		}
		else
		{
			double overall = elapsed / duration;
			iteration = std::floor(overall);
			progress = overall - iteration;
		}

		bool odd = std::fmod(iteration, 2.0) >= 1;

		switch(def.direction)
		{
		case css_animation::reverse:
			progress = 1 - progress;
			break;

		case css_animation::alternate:
			if(odd) progress = 1 - progress;
			break;

		case css_animation::alternate_reverse:
			if(!odd) progress = 1 - progress;
			break;

		default:
			break;
		}

		return true;
	}

	// in anim_property order
	static const char* transition_property_name(int prop)
	{
		static const char* const names[] = {"opacity",
		                                    "transform",
		                                    "color",
		                                    "background-color",
		                                    "border-top-color",
		                                    "border-right-color",
		                                    "border-bottom-color",
		                                    "border-left-color",
		                                    "box-shadow",
		                                    "visibility",
		                                    "width",
		                                    "height",
		                                    "min-width",
		                                    "min-height",
		                                    "max-width",
		                                    "max-height",
		                                    "left",
		                                    "right",
		                                    "top",
		                                    "bottom",
		                                    "margin-left",
		                                    "margin-right",
		                                    "margin-top",
		                                    "margin-bottom",
		                                    "padding-left",
		                                    "padding-right",
		                                    "padding-top",
		                                    "padding-bottom",
		                                    "row-gap",
		                                    "column-gap",
		                                    "flex-basis",
		                                    "flex-grow",
		                                    "flex-shrink"};

		return names[prop];
	}

	namespace animation_detail
	{
		// a pseudo-element's events fire on its owning element
		void add_animation_event(html_tag* el, const char* type, const std::string& name, double elapsed_ms)
		{
			animation_event ev;
			string_id tag = el->tag();

			if(tag == __tag_before_)
			{
				ev.pseudo = "::before";
			}
			else if(tag == __tag_after_)
			{
				ev.pseudo = "::after";
			}

			ev.target = ev.pseudo.empty() ? el->shared_from_this() : el->parent();
			ev.type = type;
			ev.name = name;
			ev.elapsed = elapsed_ms / 1000;

			auto doc = el->get_document();
			if(ev.target && doc)
			{
				doc->add_animation_event(std::move(ev));
			}
		}
	} // namespace animation_detail

	void element_animations::apply_custom(html_tag* el, double now)
	{
		std::map<string_id, css_token_vector> vars;

		for(const auto& anim : m_animations)
		{
			if(anim.custom_tracks.empty()) continue;

			double progress;
			if(!animation_progress(anim, now, progress)) continue;

			for(const auto& [name, track] : anim.custom_tracks)
			{
				if(track.size() < 2) continue;

				size_t i = 0;
				while(i + 2 < track.size() && track[i + 1].offset <= progress)
					i++;

				const custom_point& k1 = track[i];
				const custom_point& k2 = track[i + 1];
				double span = k2.offset - k1.offset;
				double t = k1.easing.apply(span > 0 ? (progress - k1.offset) / span : 1);

				if(k1.value.kind != registered_property::k_any && k2.value.kind != registered_property::k_any)
				{
					vars[name] = typed_to_tokens(interpolate_typed(k1.value, k2.value, t));
				}
				else
				{
					const auto& tokens = t < 0.5 ? k1.tokens : k2.tokens;
					if(!tokens.empty()) vars[name] = tokens;
				}
			}
		}

		// Transitions apply over animations.
		for(auto& tr : m_custom_transitions)
		{
			double t = std::isnan(tr.start) ? 0 : now - tr.start - tr.delay;

			if(!tr.run_sent && !std::isnan(tr.start))
			{
				tr.run_sent = true;
				add_animation_event(el, "transitionrun", _s(tr.name), 0);
			}

			if(!tr.start_sent && !std::isnan(tr.start) && t >= 0)
			{
				tr.start_sent = true;
				add_animation_event(el, "transitionstart", _s(tr.name), 0);
			}

			if(t >= tr.duration && !std::isnan(tr.start))
			{
				tr.finished = true;
				add_animation_event(el, "transitionend", _s(tr.name), tr.duration);
				continue;
			}

			typed_value v = t <= 0 ? tr.from : interpolate_typed(tr.from, tr.to, tr.easing.apply(t / tr.duration));
			vars[tr.name] = typed_to_tokens(v);
		}

		std::erase_if(m_custom_transitions, [](const custom_transition& tr) { return tr.finished; });

		bool changed = vars.size() != el->animated_vars().size();
		if(!changed)
		{
			for(const auto& [name, tokens] : vars)
			{
				auto it = el->animated_vars().find(name);
				if(it == el->animated_vars().end() || tokens_text(it->second) != tokens_text(tokens))
				{
					changed = true;
					break;
				}
			}
		}

		if(changed)
		{
			el->animated_vars_w() = std::move(vars);
			m_custom_changed = true;
		}
	}

	bool element_animations::inherit_base(int prop, const anim_value& value)
	{
		if(m_has_base) m_base[prop] = value;

		for(auto& tr : m_transitions)
		{
			if(tr.property == prop) tr.to = value;
		}

		return !m_overridden[prop];
	}

	namespace
	{
		// empty: a value of several parts
		std::string value_text(int property, const anim_value& value)
		{
			auto number = [](float v)
			{
				return std::format("{:g}", v);
			};

			if(ap_is_length(property))
			{
				const css_length& length = value.length;
				if(length.is_predefined() || length.calc()) return "";
				return number(length.val()) + (length.units() == css_units_percentage ? "%" : "px");
			}

			if(is_one_of(property, ap_opacity, ap_flex_grow, ap_flex_shrink)) return number(value.number);
			if(property == ap_visibility) return value.number > 0 ? "visible" : "hidden";
			if(property < ap_color || property > ap_border_left_color) return "";

			const web_color& c = value.color;
			const std::string parts = std::format("{}, {}, {}", c.red, c.green, c.blue);
			return c.alpha == 255 ? "rgb(" + parts + ")" : "rgba(" + parts + ", " + std::format("{:.3g}", c.alpha / 255.0) + ")";
		}
	} // namespace

	template<class Call>
	void element_animations::each_transition(const Call& call)
	{
		for(auto& tr : m_transitions)
			call(tr, transition_property_name(tr.property));
		for(auto& tr : m_custom_transitions)
			call(tr, _s(tr.name));
		for(auto& tr : m_written_transitions)
			call(tr, _s(tr.name));
	}

	bool element_animations::apply(html_tag* el, double now, uint64_t* changed_props)
	{
		t_size_keywords = el->css().extra().interpolate_size == 1;
		m_owner = el;

		// a paused transition keeps its place: its start moves along
		each_transition(
			[&](auto& tr, const std::string&)
			{
				if(tr.pause_time < 0) return;
				tr.start += now - tr.pause_time;
				tr.pause_time = now;
			});

		size box = border_box_size(el);
		const web_color current = shown_color(now, box);
		anim_value values[ap_count];
		bool animated[ap_count] = {};

		for(auto& anim : m_animations)
		{
			// Scroll-driven animations have no time-based events.
			if(std::isnan(anim.start) || anim.def.name.empty() || anim.def.scroll_driven()) continue;

			double time = (anim.pause_time >= 0 ? anim.pause_time : now) - anim.start;
			double elapsed = time - anim.def.delay;
			if(elapsed < 0) continue;

			if(anim.event_phase == 0)
			{
				anim.event_phase = 1;
				add_animation_event(el, "animationstart", anim.def.name, 0);
			}

			double duration = anim.def.duration;
			if(duration > 0)
			{
				// one event even if many iterations ended since the last frame
				double ended = std::min(std::floor(elapsed / duration), std::ceil(anim.def.iterations) - 1);
				if(anim.iterations_sent < ended)
				{
					anim.iterations_sent = ended;
					add_animation_event(el, "animationiteration", anim.def.name, anim.iterations_sent * duration);
				}
			}

			double active = duration > 0 ? duration * anim.def.iterations : 0;
			if(anim.event_phase == 1 && elapsed >= active)
			{
				anim.event_phase = 2;
				add_animation_event(el, "animationend", anim.def.name, active);
			}
		}

		for(const auto& anim : m_animations)
		{
			for(int p = 0; p < ap_count; p++)
			{
				if(anim.tracks[p].empty()) continue;

				anim_value value;
				if(animation_value(anim, p, now, box, animated[p] ? values[p] : m_base[p], current, value))
				{
					values[p] = std::move(value);
					animated[p] = true;
				}
			}
		}

		m_script_dirty = false;

		// Transitions apply over animations.
		for(auto& tr : m_transitions)
		{
			double t = std::isnan(tr.start) ? 0 : now - tr.start - tr.delay;

			if(!tr.run_sent && !std::isnan(tr.start))
			{
				tr.run_sent = true;
				add_animation_event(el, "transitionrun", transition_property_name(tr.property), 0);
			}

			if(!tr.start_sent && !std::isnan(tr.start) && t >= 0)
			{
				tr.start_sent = true;
				add_animation_event(el, "transitionstart", transition_property_name(tr.property), 0);
			}

			if(t >= tr.duration && !std::isnan(tr.start))
			{
				tr.finished = true;
				add_animation_event(el, "transitionend", transition_property_name(tr.property), tr.duration);
				continue;
			}

			if(t <= 0)
			{
				values[tr.property] = tr.from;
			}
			else
			{
				values[tr.property] = interpolate(tr.property, tr.from, tr.to, tr.easing.apply(t / tr.duration), box, current);
			}

			animated[tr.property] = true;
		}

		std::erase_if(m_transitions, [](const transition_state& tr) { return tr.finished; });

		uint64_t mask = 0;
		for(int p = 0; p < ap_count; p++)
		{
			if(animated[p])
			{
				m_overridden[p] = true;
				if(set_value(el->css_w(), p, values[p])) mask |= uint64_t(1) << p;
			}
			else if(m_overridden[p])
			{
				m_overridden[p] = false;
				if(set_value(el->css_w(), p, m_base[p])) mask |= uint64_t(1) << p;
			}
		}

		apply_custom(el, now);
		apply_written(el, now);

		if(changed_props) *changed_props = mask;
		return mask != 0;
	}

	void element_animations::script_set(html_tag* el, int id, const keyframes_rule::ptr& rule)
	{
		auto it = std::find_if(m_animations.begin(), m_animations.end(), [id](const animation_state& a) { return a.script_id == id; });
		if(it == m_animations.end())
		{
			m_animations.emplace_back();
			it = m_animations.end() - 1;
			it->script_id = id;
			it->start = 0;
			it->def.easing.kind = easing_function::k_linear;
		}

		it->rule = rule;
		compute_tracks(el, *it);
		m_script_dirty = true;
	}

	void element_animations::script_progress(int id, double progress)
	{
		for(auto& anim : m_animations)
		{
			if(anim.script_id != id) continue;

			anim.script_progress = progress;
			m_script_dirty = true;
		}
	}

	void element_animations::script_control(const std::string& name, bool transition, script_action action, double value, double now)
	{
		m_script_dirty = true;

		if(transition)
		{
			if(action == script_action::cancel || action == script_action::finish)
			{
				std::erase_if(m_transitions, [&](const transition_state& tr) { return transition_property_name(tr.property) == name; });
				std::erase_if(m_custom_transitions, [&](const custom_transition& tr) { return _s(tr.name) == name; });
				std::erase_if(m_written_transitions, [&](const written_transition& tr) { return _s(tr.name) == name; });
				return;
			}

			each_transition(
				[&](auto& tr, const std::string& property)
				{
					if(property != name) return;
					if(std::isnan(tr.start)) tr.start = now;

					if(action == script_action::seek)
						tr.start = now - value;
					else if(action == script_action::pause)
						tr.pause_time = now;
					else
						tr.pause_time = -1;
				});
			return;
		}

		for(auto& anim : m_animations)
		{
			if(anim.script_id || anim.def.name != name) continue;

			if(action == script_action::cancel)
			{
				anim.cancelled = true;
				continue;
			}

			if(std::isnan(anim.start)) anim.start = now;

			if(action == script_action::pause)
			{
				if(anim.pause_time < 0) anim.pause_time = now;
				anim.script_paused = anim.def.paused = true;
			}
			else if(action == script_action::play)
			{
				if(anim.pause_time >= 0) anim.start += now - anim.pause_time;
				anim.pause_time = -1;
				anim.script_paused = anim.def.paused = false;
				anim.cancelled = false;
			}
			else if(action == script_action::seek)
			{
				anim.start = now - value;
				if(anim.pause_time >= 0) anim.pause_time = now;
			}
			else
			{
				const double active = anim.def.duration > 0 && anim.def.iterations > 0 ? anim.def.duration * anim.def.iterations : 0;
				anim.start = now - anim.def.delay - active;
				anim.pause_time = -1;
			}
		}
	}

	void element_animations::script_remove(int id)
	{
		std::erase_if(m_animations, [id](const animation_state& a) { return a.script_id == id; });
		m_script_dirty = true;
	}

	bool element_animations::is_running(double now) const
	{
		if(!m_transitions.empty() || !m_custom_transitions.empty() || !m_written_transitions.empty() || m_script_dirty) return true;

		for(const auto& anim : m_animations)
		{
			if(anim.script_id) continue;

			// Scroll-driven animations change on scroll, not with time.
			if(anim.def.scroll_driven()) continue;

			if(std::isnan(anim.start)) return true;
			if(anim.pause_time >= 0) continue;

			const auto& def = anim.def;
			double active = def.duration > 0 && def.iterations > 0 ? def.duration * def.iterations : 0;
			if(now - anim.start < def.delay + active) return true;
		}

		return false;
	}

	void element_animations::describe(std::vector<info>& out, double now) const
	{
		for(const auto& anim : m_animations)
		{
			if(anim.script_id || anim.cancelled) continue;

			info i;
			i.name = anim.def.name;
			i.start = anim.pause_time >= 0 ? anim.start + now - anim.pause_time : anim.start;
			i.duration = anim.def.duration;
			i.delay = anim.def.delay;
			i.iterations = anim.def.iterations;
			i.direction = (int) anim.def.direction;
			i.fill = (int) anim.def.fill_mode;
			i.paused = anim.pause_time >= 0 || anim.def.paused;

			double active = anim.def.duration > 0 && anim.def.iterations > 0 ? anim.def.duration * anim.def.iterations : 0;
			i.finished = !anim.def.scroll_driven() && !std::isnan(anim.start) && !i.paused && now - anim.start >= anim.def.delay + active;

			out.push_back(i);
		}

		const size_t first = out.size();
		for(const auto& tr : m_transitions)
		{
			info i;
			i.transition = true;
			i.name = transition_property_name(tr.property);
			i.start = tr.pause_time >= 0 ? tr.start + now - tr.pause_time : std::isnan(tr.start) ? NAN : tr.start;
			i.paused = tr.pause_time >= 0;
			i.duration = tr.duration;
			i.delay = tr.delay;
			i.finished = tr.finished;

			out.push_back(i);
		}

		auto add_named = [&](const auto& list)
		{
			for(const auto& tr : list)
			{
				info i;
				i.transition = true;
				i.name = _s(tr.name);
				i.start = tr.pause_time >= 0 ? tr.start + now - tr.pause_time : std::isnan(tr.start) ? NAN : tr.start;
				i.paused = tr.pause_time >= 0;
				i.duration = tr.duration;
				i.delay = tr.delay;
				i.finished = tr.finished;

				out.push_back(i);
			}
		};
		add_named(m_custom_transitions);
		add_named(m_written_transitions);

		// those that started together by name
		std::sort(out.begin() + first, out.end(),
		          [now](const info& a, const info& b)
		          {
					  const double a_start = std::isnan(a.start) ? now : a.start;
					  const double b_start = std::isnan(b.start) ? now : b.start;
					  return a_start != b_start ? a_start < b_start : a.name < b.name;
				  });
	}

	bool element_animations::transition_ends(const std::string& name, std::string& from, std::string& to) const
	{
		for(const auto& tr : m_transitions)
		{
			if(transition_property_name(tr.property) != name) continue;

			from = value_text(tr.property, tr.from);
			to = value_text(tr.property, tr.to);
			return !from.empty() && !to.empty();
		}

		for(const auto& tr : m_custom_transitions)
		{
			if(_s(tr.name) != name) continue;

			from = tokens_text(typed_to_tokens(tr.from));
			to = tokens_text(typed_to_tokens(tr.to));
			return true;
		}

		for(const auto& tr : m_written_transitions)
		{
			if(_s(tr.name) != name) continue;

			from = tr.from;
			to = tr.to;
			return true;
		}

		return false;
	}

	void element_animations_deleter::operator()(element_animations* p) const
	{
		delete p;
	}
} // namespace yurba::html
