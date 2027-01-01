#include <cstdlib>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <unordered_map>

#include "document.h"
#include "el_svg.h"
#include "element_animations.h"
#include "html_tag.h"
#include "iterators.h"
#include "line_box.h"
#include "render_item.h"
#include "table.h"
#include "html_tag_internal.h"
#include "painted_renders.h"

namespace yurba::html
{
	// compute_styles() of one element: the style cache entry it can take, the style it had, and what the new one changes
	struct html_tag::style_pass
	{
			html_tag& self;
			const document::ptr& doc;
			const char* inline_text; // the style attribute
			std::shared_ptr<const inline_style_entry> inline_entry;
			std::shared_ptr<element> par;
			const std::shared_ptr<css_properties>& parent_css;

			std::shared_ptr<props_map> hints;
			const std::vector<std::shared_ptr<style>>* rules = nullptr;

			uint64_t cache_key = 0;
			bool cacheable = false;
			bool parent_by_value = false;
			uint64_t parent_key = 0;
			int scope = 0;

			bool hit = false;
			const style_cache_entry* hit_entry = nullptr;
			// the same but for transform and z-index (inline_style_entry::near_text)
			const style_cache_entry* near_entry = nullptr;
			uint64_t near_key = 0;
			bool near_ok = false;
			uint64_t hit_layout_sig = 0; // valid when sig_known
			bool sig_known = false;
			bool own_props = false;
			std::shared_ptr<style::subst_delta> delta;

			// The values before, for transitions: the style itself is kept (a reference), and only the properties with a
			// transition are read from it. Taking all of them first cost every restyled element (a map's markers) more
			// than the rest of its restyle.
			std::shared_ptr<pseudo_carry> carried;
			bool had_style = false;
			std::shared_ptr<css_properties> old_css;
			// the style before, whose transform near entries take over when it is the same
			std::shared_ptr<css_properties> prev_css;

			// a transform changes the scroll container's overflow without a layout
			css_transform old_transform;
			bool check_transform = false;
			int old_display = -1;
			uint32_t old_text_boxes = 0;
			uint64_t old_positioned = ~0ull;

			style_pass(html_tag& el, const document::ptr& d, const char* text, std::shared_ptr<const inline_style_entry> entry)
				: self(el), doc(d), inline_text(text), inline_entry(std::move(entry)), par(el.parent()), parent_css(css_of(par))
			{
			}

			static const std::shared_ptr<css_properties>& css_of(const std::shared_ptr<element>& el)
			{
				static const std::shared_ptr<css_properties> no_parent;
				return el ? el->css_shared() : no_parent;
			}

			bool same_parent(const style_cache_entry& e) const
			{
				return e.parent == parent_css || (parent_by_value && e.by_value && e.parent_key == parent_key);
			}

			bool same_sources(const style_cache_entry& e) const
			{
				return e.hints == hints && (rules ? e.rules == *rules : e.rules.empty()) && e.selectors.same(self.m_used_styles);
			}

			void prepare_key();
			void find_cached();
			void subst_vars();
			void keep_old_style();
			void take_near_entry();
			void build_props();
			void take_style();
			void store();
			void transform_changed();
			void run_animations();
	};

	void html_tag::style_pass::prepare_key()
	{
		// Matched properties cache: same rules, style attribute and parent style give the same style.
		// skipped wherever the style depends on more than that
		rules = self.pseudo_rules();
		if(doc->style_cache_on() && par && !self.is_root() && !self.m_anonymous && self.m_tag != empty_id && self.m_tag != _body_ &&
		   self.m_tag != _legend_ && self.animated_vars().empty() && self.animated_props().empty() &&
		   par->css().get_display() != display_contents && (rules || _s(self.m_tag)[0] != '-') && !self.get_attr("lang") &&
		   !self.get_attr("xml:lang"))
		{
			static const bool off = getenv("YURBA_HTML_NO_STYLE_CACHE") != nullptr;
			cacheable = !off && !t_checking_styles;
		}

		if(cacheable && self.m_hints)
		{
			// equal hints are one map
			self.m_hints->rehome(doc->shared_styles());
			hints = self.m_hints->shared_props();
		}

		// The parent by its values (css_properties::parent_value_key), not by address: elements whose parents were
		// restyled apart (cousins, a subtree shown again) share a style. Not for SVG elements or below a preserve-3d
		// parent, which read more of the parent; an entry stored by an element that declares inherit is matched by
		// address only (style_cache_entry::by_value).
		static const bool by_address = getenv("YURBA_HTML_STYLE_CACHE_BY_ADDRESS") != nullptr;
		parent_by_value =
			cacheable && !by_address && parent_css && parent_css->extra().transform_style != 1 && !dynamic_cast<const el_svg*>(&self);
		parent_key = !cacheable ? 0 : parent_by_value ? parent_css->parent_value_key() : (uint64_t) (uintptr_t) parent_css.get();

		// trees with the same sheets are one class: the rows of a list of components share styles
		scope = scope_class_of(&self, self.tree_scope()) * 4 + (self.m_shadow_scope != 0 ? 2 : 0) + (self.m_slotted ? 1 : 0);
		near_ok = inline_entry && inline_entry->has_near;
	}

	void html_tag::style_pass::find_cached()
	{
		prepare_key();
		if(!cacheable) return;

		uint64_t h = 1469598103934665603ull;
		auto mix = [&h](uint64_t v)
		{
			h = (h ^ v) * 1099511628211ull;
		};

		mix(parent_key);
		mix((uint64_t) self.m_tag);
		mix((uint64_t) scope);
		mix((uint64_t) (uintptr_t) hints.get());

		for(const auto& us : self.m_used_styles)
			mix(((uint64_t) (uintptr_t) us.m_selector.get()) * 2 + (us.m_used ? 1 : 0));

		if(rules)
		{
			for(const auto& rule : *rules)
				mix((uint64_t) (uintptr_t) rule.get());
		}

		if(near_ok)
		{
			uint64_t base = h;
			mix(std::hash<std::string_view>()(std::string_view(inline_entry->near_text)));
			mix(0x6e656172ull); // "near"
			near_key = h;
			h = base;
		}

		if(inline_text) mix(std::hash<std::string_view>()(std::string_view(inline_text)));
		cache_key = h;

		auto& cache = doc->style_cache();
		auto it = cache.find(cache_key);

		// an element that declares inherit has an entry for each parent
		if(it != cache.end() && parent_by_value && !it->second.by_value && it->second.parent != parent_css)
		{
			mix((uint64_t) (uintptr_t) parent_css.get());
			cache_key = h;
			it = cache.find(cache_key);
		}

		if(it == cache.end() && near_ok)
		{
			auto nt = cache.find(near_key);
			if(nt != cache.end())
			{
				const auto& e = nt->second;
				if(e.is_near && !e.subst && same_parent(e) && e.tag == self.m_tag && e.scope == scope && e.replaced == self.is_replaced() &&
				   e.style_attr == inline_entry->near_text && same_sources(e))
				{
					near_entry = &e;
					// transform and z-index aren't in the layout signature (css_properties::box_signature)
					hit_layout_sig = e.layout_sig;
					sig_known = true;
				}
			}
		}

		if(it != cache.end())
		{
			const auto& e = it->second;
			bool eq = same_parent(e) && e.tag == self.m_tag && e.scope == scope && e.replaced == self.is_replaced() &&
			          e.style_attr == (inline_text ? inline_text : "") && same_sources(e);

			// ancestors' custom properties aren't in the key
			bool stale = false;
			if(eq && e.subst) stale = !(eq = style::subst_vars_still(&self, *e.subst));
			if(eq)
			{
				hit_entry = &e;
				hit_layout_sig = e.layout_sig;
				hit = sig_known = true;
			}

			// hash collision: compute without caching; an entry of a cousin that declares inherit is replaced
			cacheable = stale || (!eq && !e.by_value && e.parent != parent_css);
		}

		document::note_style_cache(hit || near_entry);
	}

	// a cache hit replays the var() substitution of the entry's element
	void html_tag::style_pass::subst_vars()
	{
		static const bool no_share = getenv("YURBA_HTML_NO_STYLE_SHARE") != nullptr;
		own_props = no_share;

		if(hit_entry && hit_entry->subst)
		{
			// what the shared declarations already have
			if(own_props) self.m_style.apply_delta(*hit_entry->subst);
		}
		else if(cacheable && !hit)
		{
			delta = std::make_shared<style::subst_delta>();
			if(!self.m_style.subst_vars(&self, *delta))
			{
				delta.reset();

				// substituted before and not put back since: what it read isn't known any more
				if(!self.m_var_decls.empty()) cacheable = false;
			}
		}
		else
		{
			self.m_style.subst_vars(&self);
		}
	}

	void html_tag::style_pass::keep_old_style()
	{
		// no transitions before the first frame: loading styles were never shown
		if(self.m_tag == __tag_before_ || self.m_tag == __tag_after_)
		{
			if(auto p = std::dynamic_pointer_cast<html_tag>(self.parent()))
			{
				if(p->m_rare_part) carried = std::move(p->m_rare_part->m_pseudo_carry[self.m_tag == __tag_before_ ? 0 : 1]);
			}
		}

		const bool read = self.m_style_read || (carried && carried->style_read);
		had_style = (self.m_styles_computed || carried) && (doc->drawn() || read) && !doc->quiet_restyle();

		if(carried)
		{
			if(had_style) old_css = carried->css;
			if(!self.m_animations) self.m_animations = std::move(carried->animations);
			if(carried->written) self.rare_w().m_written_props = std::move(carried->written);
			self.m_style_read = read;
		}
		else if(had_style)
		{
			old_css = self.m_css.shared();
		}

		check_transform = self.m_styles_computed && !self.m_animations && !self.m_renders.empty();
		if(check_transform) old_transform = self.css().get_transform();
		old_display = self.m_styles_computed ? (int) self.css().get_display() : -1;
		old_text_boxes = text_boxes_key(self.css());
		old_positioned = self.m_styles_computed ? self.css().positioned_key() : ~0ull;
	}

	// this element keeps what it built: off the scratch heap
	void html_tag::style_pass::build_props()
	{
		{
			cascade_scratch scratch; // as the cascade in add_style
			self.m_style.build();
		}

		self.m_style.rehome(doc->shared_styles());
	}

	void html_tag::style_pass::take_near_entry()
	{
		if(self.m_styles_computed) prev_css = old_css ? old_css : self.m_css.shared();

		// the rest of the style is the entry's; transform and z-index are this element's (a copy on the write)
		self.m_css.share(near_entry->result);

		// the entry's declarations with this element's transform and z-index, not a cascade of its own
		std::shared_ptr<props_map> spare;
		if(self.m_rare_part && self.m_rare_part->m_except_from == near_entry->props)
		{
			for(auto& m : self.m_rare_part->m_except_maps)
			{
				if(m && m.use_count() == 1)
				{
					spare = std::move(m);
					break;
				}
			}
		}

		if(self.m_style.share_props_except(near_entry->props, near_entry->ua_values, near_entry->state, {_transform_, _z_index_},
		                                   std::move(spare)))
		{
			auto& r = self.rare_w();
			if(r.m_except_from != near_entry->props)
			{
				r.m_except_from = near_entry->props;
				r.m_except_maps[0].reset();
				r.m_except_maps[1].reset();
			}

			auto& slot = !r.m_except_maps[0]                   ? r.m_except_maps[0]
			             : !r.m_except_maps[1]                 ? r.m_except_maps[1]
			             : r.m_except_maps[0].use_count() == 1 ? r.m_except_maps[0]
			                                                   : r.m_except_maps[1];
			slot = self.m_style.shared_props();
		}
		else
		{
			build_props();
		}

		self.m_used_styles = near_entry->selectors;
	}

	void html_tag::style_pass::take_style()
	{
		if(near_entry)
		{
			take_near_entry();
		}
		else if(hit_entry)
		{
			self.m_css.share(hit_entry->result);

			// the same rules gave the same declarations: one copy of both for all such elements
			self.m_used_styles = hit_entry->selectors;
			if(!own_props)
				self.m_style.share_props(hit_entry->props, hit_entry->ua_values, hit_entry->state);
			else
				build_props();
		}
		else
		{
			build_props();
			self.m_used_styles.rehome(doc->shared_styles());
		}

		// off the near path: its maps go
		if(!near_entry && self.m_rare_part && self.m_rare_part->m_except_from)
		{
			self.m_rare_part->m_except_from.reset();
			self.m_rare_part->m_except_maps[0].reset();
			self.m_rare_part->m_except_maps[1].reset();
		}

		if(near_entry)
			self.m_css->compute_transform_and_z(&self, doc, prev_css.get());
		else if(!hit)
			self.m_css->compute(&self, doc);

		if(self.css().get_container_type() != container_type_normal) doc->note_container_element(&self);
	}

	void html_tag::style_pass::store()
	{
		// An element that declares or substitutes a property registered with @property isn't stored (its typed
		// value may need more than the key has). The others are: YouTube has one @property rule, and with it no
		// element of the page shared a style; new content took three times as long to style as in Chrome.
		if(cacheable && !doc->registered_properties().empty())
		{
			for(const auto& p : self.m_style.properties())
			{
				if(doc->get_registered_property(p.first)) cacheable = false;
			}

			if(delta)
			{
				for(const auto& v : delta->vars)
				{
					if(doc->get_registered_property(v.first)) cacheable = false;
				}
			}
		}

		if(cacheable && !near_entry && doc->style_cache_on())
		{
			style_cache_entry e;
			e.parent = parent_css;
			e.parent_key = parent_key;
			e.by_value = parent_by_value;

			// inherit reads any of the parent's values, not only those in the key
			if(e.by_value)
			{
				for(const auto& p : self.m_style.properties())
				{
					if(p.second.is<inherit>()) e.by_value = false;
				}

				if(const auto& ua = self.m_style.shared_ua_values())
				{
					for(const auto& p : *ua)
					{
						if(p.second.is<inherit>()) e.by_value = false;
					}
				}
			}

			e.selectors = self.m_used_styles;
			e.hints = hints;
			if(rules) e.rules = *rules;

			e.props = self.m_style.shared_props();
			e.ua_values = self.m_style.shared_ua_values();
			e.state = self.m_style.state();
			e.style_attr = inline_text ? inline_text : "";
			e.tag = self.m_tag;
			e.replaced = self.is_replaced();
			e.scope = scope;
			e.result = self.m_css.shared();
			e.layout_sig = self.css().layout_signature();
			e.subst = std::move(delta);

			hit_layout_sig = e.layout_sig;
			sig_known = true;

			const bool near_too = near_ok && !e.subst;
			if(near_too)
			{
				style_cache_entry n;
				n.parent = e.parent;
				n.parent_key = e.parent_key;
				n.by_value = e.by_value;
				n.selectors = e.selectors;
				n.hints = e.hints;
				n.rules = e.rules;
				n.props = e.props;
				n.ua_values = e.ua_values;
				n.state = e.state;
				n.style_attr = inline_entry->near_text;
				n.tag = e.tag;
				n.replaced = e.replaced;
				n.scope = e.scope;
				n.result = e.result;
				n.layout_sig = e.layout_sig;
				n.is_near = true;

				doc->style_cache().insert_or_assign(near_key, std::move(n));
			}

			doc->style_cache().insert_or_assign(cache_key, std::move(e));
		}
	}

	void html_tag::style_pass::transform_changed()
	{
		const auto& tf = self.css().get_transform();
		bool same = tf.size() == old_transform.size();
		for(size_t i = 0; same && i < tf.size(); i++)
		{
			const auto& a = tf[i];
			const auto& b = old_transform[i];
			same = a.kind == b.kind && a.tx.val() == b.tx.val() && a.tx.units() == b.tx.units() && a.ty.val() == b.ty.val() &&
			       a.ty.units() == b.ty.units() && !memcmp(a.v, b.v, sizeof(a.v));
		}

		if(same) return;

		for_painted_renders(&self,
		                    [this](const std::shared_ptr<render_item>& ri)
		                    {
								for(auto p = ri->parent(); p; p = p->parent())
								{
									if(p->has_auto_scrollbars() || p->get_scroll_view())
									{
										if(p->is_root()) break;

										// Without auto scrollbars only the scroll extent changes, so nothing is laid out. YouTube's
										// progress bar scales its parts inside an overflow: hidden list on every tick, and each
										// tick laid the player out again.
										if(!p->has_auto_scrollbars())
											doc->note_scroll_extent(p);
										else
											p->mark_layout_dirty();
										break;
									}
								}

								return true;
							});
	}

	void html_tag::style_pass::run_animations()
	{
		// the style already has the new values, so the old ones come from the first style
		bool custom_transitions = false;
		if(!doc->registered_properties().empty())
		{
			for(const auto& tr : self.css().get_transitions())
			{
				if(tr.property == "all" || tr.property.starts_with("--")) custom_transitions = true;
			}
		}

		const bool has_transitions = !self.css().get_transitions().empty();
		const bool only_transitions = !self.m_animations && self.css().get_animations().empty() && !custom_transitions;
		if(only_transitions && has_transitions && old_css && self.animated_props().empty() &&
		   element_animations::starts_nothing(&self, *old_css, self.rare().m_written_props.get()))
		{
			if(self.m_rare_part) self.m_rare_part->m_animated_vars.clear();
		}
		else if(!only_transitions || (had_style && has_transitions))
		{
			// not displayed before: nothing to start a transition from
			if(had_style && (old_css->get_display() == display_none || doc->in_undisplayed(&self))) had_style = false;

			// content: none makes it display: none only after this
			if(const auto* pseudo = had_style ? pseudo_element(&self) : nullptr; pseudo && !pseudo->has_content()) had_style = false;

			double now = doc->animation_time();
			if(!self.m_animations) self.m_animations.reset(new element_animations());

			self.m_animations->style_changed(&self, now, had_style ? old_css.get() : nullptr);
			if(had_style && self.css().get_display() != display_none && (has_transitions || self.rare().m_written_props))
				self.m_animations->written_transitions_changed(&self, self.rare().m_written_props.get(), now);

			if(self.m_animations->empty() && self.animated_props().empty())
			{
				if(self.m_animations->m_registered) self.rare_w().m_still_animated = true;
				self.m_animations.reset();
				if(self.m_rare_part) self.m_rare_part->m_animated_vars.clear();
			}
			else
			{
				self.m_animations->apply(&self, now);

				// added right away so a script reads them; one no longer written goes now too (transition: none)
				if(self.m_animations->m_props_changed)
				{
					self.m_animations->m_props_changed = false;
					if(self.m_animations->m_props_removed)
					{
						self.m_animations->m_props_removed = false;
						self.drop_animated_props();
					}

					self.add_animated_props();
					self.m_style.subst_vars(&self);
					self.m_css->compute(&self, doc);
					self.m_animations->apply(&self, now);
				}

				doc->add_animated(std::static_pointer_cast<html_tag>(self.shared_from_this()));
				if(had_style && self.m_animations->m_custom_changed) doc->note_vars_animated(self);

				if(self.m_animations->has_scroll_timelines())
					doc->add_scroll_animated(std::static_pointer_cast<html_tag>(self.shared_from_this()));

				// so a size read right after starting the animation sees it
				uint64_t sig = self.css().layout_signature();
				if(self.m_layout_sig_valid && sig != self.m_layout_sig) self.m_layout_style_changed = true;
				self.m_layout_sig = sig;
			}
		}

		if(has_transitions && is_one_of(self.m_tag, __tag_before_, __tag_after_)) doc->note_pseudo_transitions();

		if(has_transitions)
			self.rare_w().m_written_props = self.m_style.shared_props();
		else if(self.m_rare_part)
			self.m_rare_part->m_written_props.reset();
	}

	bool html_tag::style_is_plain() const
	{
		return m_styles_computed && m_layout_sig_valid && !m_inline_changed && !m_hints && !m_anonymous && !m_animations &&
		       !m_hidden_stale && !m_children_skipped && m_var_decls.empty() && !m_style.has_custom() && animated_vars().empty() &&
		       animated_props().empty() && !rare().m_except_from;
	}

	void html_tag::take_known(const known_restyle& known)
	{
		const document::ptr doc = get_document();

		const int old_display = m_styles_computed ? (int) css().get_display() : -1;

		// the style is the same for all, the transitions are the element's own
		std::optional<style_pass> transitions;
		if(!known.after->get_transitions().empty())
		{
			transitions.emplace(*this, doc, nullptr, nullptr);
			transitions->had_style = (doc->drawn() || m_style_read) && !doc->quiet_restyle();
			if(transitions->had_style) transitions->old_css = m_css.shared();
		}

		m_text_css.reset();
		m_css.share(known.after);
		if(old_display == display_none && css().get_display() != display_none) doc->note_shown(this);
		m_used_styles = known.used;
		m_master_styles = known.rules->master;
		m_style.share_props(known.props, known.ua_values, known.state);

		if(const auto* use = rules_with_vars::of(known))
			m_var_decls.get_w() = use->decls;
		else
			m_var_decls.clear();

		m_style_epoch++;
		doc->note_style_change();

		for_painted_renders(this,
		                    [](const std::shared_ptr<render_item>& ri)
		                    {
								ri->note_restyled();
								return true;
							});

		if(known.layout_sig != m_layout_sig) m_layout_style_changed = true;
		m_layout_sig = known.layout_sig;

		if(transitions)
			transitions->run_animations();
		else if(m_rare_part)
			m_rare_part->m_written_props.reset();
	}

	void html::html_tag::compute_styles(bool recursive)
	{
		// recompute without rebuild (inherited values changed) after the style attribute changed
		if(m_inline_changed && m_styles_computed) refresh_styles(false);

		const char* style = get_attr("style");
		document::ptr doc = get_document();
		document::style_cache_scope cache_scope(doc.get());

		m_text_css.reset();

		static const bool stats_on = getenv("YURBA_HTML_RESTYLE_STATS") != nullptr;
		if(stats_on)
		{
			std::string what = _s(m_tag);
			if(const char* c = get_attr("class")) what += "." + std::string(c).substr(0, 30);
			if(auto p = parent()) what += " in " + std::string(_s(p->tag()));

			document::note_computed(this, what);
		}

		std::shared_ptr<const inline_style_entry> inline_entry;
		if(style)
		{
			int rank = m_style.cascade_rank();
			m_style.set_cascade_rank(cascade_order(cascade_origin_author, cascade_unlayered));
			m_style.set_element_attached(true);

			{
				// parsed once per text (document::inline_style); the stored cascade ranks are the ones add() gives
				inline_entry = doc->inline_style(style);
				m_style.queue(inline_entry->parsed, context_own);
			}

			m_style.set_element_attached(false);
			m_style.set_cascade_rank(rank);
		}

		add_animated_props();

		if(m_style.queued() && m_style.vars_queued())
		{
			cascade_scratch scratch; // as the cascade in add_style
			m_style.build();
		}

		m_style.save_vars(m_var_decls.get_w());
		m_var_decls.shrink();

		style_pass pass(*this, doc, style, std::move(inline_entry));

		pass.find_cached();
		pass.subst_vars();
		pass.keep_old_style();
		pass.take_style();
		if(t_made_style.el == this) t_made_style.reads = pass.hit_entry ? pass.hit_entry->subst : pass.delta;

		pass.store();

		if(is_root()) doc->clear_style_cache();
		if(pass.old_display != -1 && pass.old_display != (int) css().get_display()) m_display_changed = true;
		if(pass.old_display == display_none && css().get_display() != display_none) doc->note_shown(this);

		if(pass.old_display != -1 && pass.old_text_boxes != text_boxes_key(css()))
			m_spaces_changed = std::any_of(m_children.begin(), m_children.end(), [](const element::ptr& c) { return c->is_text(); });

		if(doc->has_counter_text())
		{
			const bool toggled = pass.old_display != -1 && (pass.old_display == display_none) != (css().get_display() == display_none);
			const uint64_t declared = counter_declarations();

			if(toggled || declared != counter_sig()) doc->counters_changed();
			set_counter_sig(declared);
		}

		m_styles_computed = true;
		m_style_epoch++;
		doc->note_style_change();
		if(css().positioned_key() != pass.old_positioned) positioned_changed(doc.get());

		if(pass.check_transform) pass.transform_changed();

		for_painted_renders(this,
		                    [](const std::shared_ptr<render_item>& ri)
		                    {
								ri->note_restyled();
								return true;
							});

		{
			uint64_t sig = pass.sig_known ? pass.hit_layout_sig : css().layout_signature();
			if(m_layout_sig_valid && sig != m_layout_sig) m_layout_style_changed = true;
			m_layout_sig = sig;
			m_layout_sig_valid = true;
		}

		if(t_made_style.el == this) t_made_style.style = m_css.shared();
		pass.run_animations();

		if(m_hidden_stale && css().get_display() != display_none) doc->note_unhidden(shared_from_this());

		// shown again: the restyle that shows it recomputes the children (their parent's display changed)
		if(m_children_skipped && css().get_display() != display_none) m_children_skipped = false;

		if(recursive)
		{
			for(const auto& el : m_children)
			{
				if(!keeps_style(el.get())) el->compute_styles();
			}

			if(m_rare_part)
			{
				m_rare_part->m_pseudo_carry[0].reset();
				m_rare_part->m_pseudo_carry[1].reset();
			}
		}
	}

	element_animations* html_tag::scripted_animations()
	{
		if(!m_animations)
		{
			m_animations.reset(new element_animations());
			m_animations->style_changed(this, get_document()->animation_time());
		}

		return m_animations.get();
	}

	bool html_tag::is_animated() const
	{
		return element::is_animated() || (m_animations && !m_animations->empty());
	}

	// overlapping boxes become the one around them
	static void merge_boxes(std::vector<position>& boxes)
	{
		for(size_t i = 0; i < boxes.size(); i++)
		{
			for(size_t j = i + 1; j < boxes.size(); j++)
			{
				if(boxes[i].does_intersect(&boxes[j]))
				{
					pixel_t left = std::min(boxes[i].left(), boxes[j].left());
					pixel_t top = std::min(boxes[i].top(), boxes[j].top());
					pixel_t right = std::max(boxes[i].right(), boxes[j].right());
					pixel_t bottom = std::max(boxes[i].bottom(), boxes[j].bottom());

					boxes[i] = position(left, top, right - left, bottom - top);
					boxes.erase(boxes.begin() + j);
					j = i;
				}
			}
		}
	}

	bool html_tag::update_animations(double now, const std::function<void(const position&)>& redraw_box, bool& layers_changed)
	{
		if(!m_animations) return false;

		auto is_layer = [this]()
		{
			return css().get_opacity() < 1.0f || !css().get_transform().empty();
		};

		bool was_layer = is_layer();
		web_color old_color = css().get_color();
		visibility old_visibility = css().get_visibility();

		std::vector<position> boxes;
		auto add_box = [&](const position& pos)
		{
			boxes.push_back(pos);
		};

		for_painted_renders(this,
		                    [&](const std::shared_ptr<render_item>& ri)
		                    {
								ri->get_rendering_boxes(add_box);
								return true;
							});

		m_animations->start_pending(now);

		std::map<string_id, std::string> vars_before;
		for(const auto& [name, tokens] : animated_vars())
			vars_before.emplace(name, get_repr(tokens));

		uint64_t changed = 0;
		bool applied = m_animations->apply(this, now, &changed);

		if(m_animations->m_custom_changed || m_animations->m_props_changed)
		{
			const bool vars_only = !m_animations->m_props_changed;
			m_animations->m_custom_changed = false;
			m_animations->m_props_changed = false;
			m_animations->m_props_removed = false;

			auto self = shared_from_this();
			if(auto doc = get_document())
			{
				std::set<std::string> names;
				if(vars_only)
				{
					for(const auto& [name, text] : vars_before)
					{
						auto it = animated_vars().find(name);
						if(it == animated_vars().end() || get_repr(it->second) != text) names.insert(_s(name));
					}

					for(const auto& [name, tokens] : animated_vars())
					{
						if(!vars_before.contains(name)) names.insert(_s(name));
					}
				}

				if(!vars_only || !doc->restyle_animated_vars(self, names)) doc->refresh_style(self, true);
			}

			if(!m_animations) return false;
		}

		const bool effects_only = (changed & ~((uint64_t(1) << ap_opacity) | (uint64_t(1) << ap_transform))) == 0;
		if(applied && effects_only && css().get_color() == old_color && css().get_visibility() == old_visibility)
		{
			// the host composites this layer; nothing repaints
			auto doc = get_document();
			if(doc && doc->composited_effects(this))
			{
				for(const auto& weak_ri : m_renders)
				{
					if(auto ri = weak_ri.lock()) ri->invalidate_ink();
				}

				doc->note_effect_change(shared_from_this());
				if(is_layer() != was_layer) layers_changed = true;
				return m_animations->is_running(now);
			}
		}

		if(applied && (changed & ap_layout_mask))
		{
			if(auto doc = get_document()) doc->mark_layout_dirty(shared_from_this());
		}

		if(applied)
		{
			invalidate_paint(effects_only);

			for_painted_renders(this,
			                    [&](const std::shared_ptr<render_item>& ri)
			                    {
									ri->invalidate_ink();
									ri->get_rendering_boxes(add_box);
									return true;
								});

			merge_boxes(boxes);

			bool shown = true;
			for(auto p = parent(); p && shown; p = p->parent())
			{
				if(p->css().get_opacity() <= 0) shown = false;
			}

			if(shown)
			{
				for(const auto& box : boxes)
					redraw_box(box);
			}

			if(css().get_color() != old_color || css().get_visibility() != old_visibility)
			{
				if(auto doc = get_document()) doc->invalidate_content();
				propagate_animated_values(old_color, old_visibility);
			}

			if(is_layer() != was_layer) layers_changed = true;
		}

		return m_animations->is_running(now);
	}

	void html_tag::propagate_animated_values(web_color old_color, visibility old_visibility)
	{
		// a child restyled in the middle of the animation may show another value than the parent did
		auto follows = [](const property_value& declared, bool same)
		{
			if(declared.is<invalid>() || declared.is<inherit>() || declared.is<unset>()) return true;
			return same && !declared.is<web_color>() && !declared.is<int>();
		};

		for(const auto& child : m_children)
		{
			auto tag = dynamic_cast<html_tag*>(child.get());
			if(!tag) continue;

			web_color child_color = tag->css().get_color();
			visibility child_visibility = tag->css().get_visibility();
			bool changed = false;

			if(follows(tag->m_style.get_property(_color_), child_color == old_color))
			{
				anim_value value;
				value.color = css().get_color();

				if((!tag->m_animations || tag->m_animations->inherit_base(ap_color, value)) && child_color != value.color)
				{
					tag->m_css->set_color(value.color);
					changed = true;
				}
			}

			if(follows(tag->m_style.get_property(_visibility_), child_visibility == old_visibility))
			{
				anim_value value;
				value.number = static_cast<float>(css().get_visibility());

				if((!tag->m_animations || tag->m_animations->inherit_base(ap_visibility, value)) &&
				   child_visibility != css().get_visibility())
				{
					tag->m_css->set_visibility(css().get_visibility());
					changed = true;
				}
			}

			// the lines of the boxes around it may be in the colour that changed
			if(const text_decorations lines = tag->css().get_text_decorations())
			{
				tag->m_css->refresh_text_decorations(get_document().get(), &css());
				if(!style_same(lines, tag->css().get_text_decorations())) changed = true;
			}

			if(changed) tag->propagate_animated_values(child_color, child_visibility);
		}
	}
} // namespace yurba::html
