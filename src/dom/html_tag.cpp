#include <cstdlib>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>

#include "html.h"
#include "attr_key.h"
#include "document.h"
#include "painted_renders.h"
#include "el_control.h"
#include "el_text.h"
#include "element_animations.h"
#include "html_microsyntaxes.h"
#include "html_tag.h"
#include "iterators.h"
#include "line_box.h"
#include "render_item.h"
#include "stylesheet.h"
#include "table.h"
#include "internal.h"
#include "html_tag_internal.h"

namespace yurba::html
{
	// [0] is bumped whenever any element's style attribute is set or removed, [1] whenever any attribute is. YurbaHTML-JS
	// reads them straight from memory (a typed array over them) to skip re-reading an element's style or class attribute
	// on every element.style or classList call; declared there.
	std::atomic<uint32_t> attr_generations[2] = {0, 0};

	const html_tag::rare_part& html_tag::empty_rare_part()
	{
		static const rare_part defaults;
		return defaults;
	}

	std::string html::html_tag::legacy_align(const char* value)
	{
		std::string v = lowcase(trim(std::string(value ? value : "")));

		if(v == "center" || v == "middle") return "-webkit-center";
		if(v == "left") return "-webkit-left";
		if(v == "right") return "-webkit-right";
		return v;
	}

	html::html_tag::html_tag(const std::shared_ptr<document>& doc) : element(doc)
	{
		m_kind = node_kind::tag;
	}

	html::html_tag::html_tag(const element::ptr& parent, const std::string& style) : element(parent->get_document())
	{
		m_kind = node_kind::tag;
		m_anonymous = true;

		// below display: contents a style reads more than the parent's
		const document::ptr doc = parent->css().get_display() != display_contents ? get_document() : nullptr;
		if(const auto* made = doc ? doc->find_anonymous_style(parent->css_shared().get(), style) : nullptr)
		{
			this->parent(parent);

			m_style = *made->declared;
			m_css.share(made->css);
			m_layout_sig = made->layout_sig;
			m_layout_sig_valid = true;
			m_styles_computed = true;
			m_style_epoch++;

			doc->note_style_change();
			doc->note_positioned_change();
			return;
		}

		html::style st;
		st.add(style);
		add_style(st);

		this->parent(parent);
		compute_styles();

		if(doc)
			doc->keep_anonymous_style(style, {parent->css_shared(), std::make_shared<html::style>(m_style), css_shared(), m_layout_sig});
	}

	bool html::html_tag::appendChild(const element::ptr& el)
	{
		if(el)
		{
			el->parent(shared_from_this());
			m_children.push_back(el);
			if(m_tag == _select_ || m_tag == _optgroup_) el_control::options_added(*this, *el);
			return true;
		}

		return false;
	}

	bool html::html_tag::insertBefore(const element::ptr& el, const element::ptr& before)
	{
		if(!el) return false;
		if(!before) return appendChild(el);

		auto it = m_children.find(before.get());
		if(it == m_children.end()) return false;

		el->parent(shared_from_this());
		m_children.insert(it, el);
		if(m_tag == _select_ || m_tag == _optgroup_) el_control::options_added(*this, *el);
		return true;
	}

	bool html::html_tag::removeChild(const element::ptr& el)
	{
		if(el && el->parent() == shared_from_this())
		{
			el->parent(nullptr);
			m_children.remove(el);
			if(el->tag() == _option_ || el->tag() == _optgroup_) content_removed();
			return true;
		}

		return false;
	}

	void html::html_tag::content_removed()
	{
		if(m_tag == _select_ || m_tag == _optgroup_) el_control::options_removed(*this);
	}

	void html::html_tag::remove_attr(const char* name)
	{
		if(!name) return;

		std::string lname = attr_key::encoded(name) ? name : lowcase(name);
		if(m_attrs.erase(lname) == 0) return;

		attr_generations[1].fetch_add(1, std::memory_order_relaxed);

		if(lname == "style")
		{
			m_inline_changed = true;
			attr_generations[0].fetch_add(1, std::memory_order_relaxed);
		}

		if(lname == "class")
		{
			m_classes.clear();
		}
		else if(lname == "id")
		{
			m_id = empty_id;
		}
	}

	// selectors recreate pseudo-elements; form fields keep their internal elements
	void html::html_tag::reset_styles()
	{
		reset_styles_self();

		for(auto& el : m_children)
		{
			if(!keeps_style(el.get())) el->reset_styles();
		}
	}

	void html::html_tag::reset_styles_self()
	{
		m_used_styles.clear();
		m_master_styles = 0;
		m_style.clear();
		if(auto* pseudo = pseudo_element(this)) pseudo->forget_rules();
		m_var_decls.clear();

		if(m_rare_part) m_rare_part->m_first_letter_rules.clear();
		release_first_letter();

		if(m_rare_part) m_rare_part->m_first_line_rules.clear();
		release_first_line();

		// the ancestor recreates its ::first-line boxes
		for(auto it = m_children.begin(); it != m_children.end();)
		{
			if((*it)->tag() != __tag_first_line_)
			{
				++it;
				continue;
			}

			auto box = std::dynamic_pointer_cast<html_tag>(*it);
			if(auto text = box ? std::dynamic_pointer_cast<el_text>(box->rare().m_first_line_source.lock()) : nullptr)
			{
				text->set_first_line(0);
			}

			(*it)->parent(nullptr);
			it = m_children.erase(it);
		}

		if(!m_pseudo_children)
		{
			// what the last ones left was for new ones that never came
			if(m_rare_part)
			{
				m_rare_part->m_pseudo_carry[0].reset();
				m_rare_part->m_pseudo_carry[1].reset();
			}

			return;
		}

		m_pseudo_children = false;
		const auto doc = get_document();

		for(auto it = m_children.begin(); it != m_children.end();)
		{
			if((*it)->tag() == __tag_before_ || (*it)->tag() == __tag_after_)
			{
				// running animations move to the recreated pseudo-element, transitions start from the old style
				const auto old = std::dynamic_pointer_cast<html_tag>(*it);
				const bool running = old && old->m_animations && !old->m_animations->empty();
				// one that got no style yet leaves what it was to take itself
				if(running || (doc && doc->has_pseudo_transitions() && old && old->m_styles_computed))
				{
					auto carry = std::make_shared<pseudo_carry>();
					carry->css = old->m_css.shared();
					carry->written = old->rare().m_written_props;
					carry->style_read = old->m_style_read || m_style_read;

					if(running)
					{
						carry->animations = std::move(old->m_animations);
						carry->animations->m_registered = false;
					}

					rare_w().m_pseudo_carry[(*it)->tag() == __tag_before_ ? 0 : 1] = std::move(carry);
				}

				bool drawn = false;
				for(const auto& ri : (*it)->render_items())
					drawn = drawn || !ri.expired();

				if(doc && drawn) doc->pseudo_removed(shared_from_this());
				if(doc && (*it)->counter_sig()) doc->counters_changed();

				(*it)->parent(nullptr);
				it = m_children.erase(it);
			}
			else
			{
				++it;
			}
		}
	}

	void html::html_tag::clearRecursive()
	{
		for(auto& el : m_children)
		{
			el->clearRecursive();
			el->parent(nullptr);
		}

		m_children.clear();
	}

	string_id html_tag::id() const
	{
		return m_id;
	}

	const char* html_tag::get_tagName() const
	{
		return _s(m_tag).c_str();
	}

	void html_tag::set_tagName(const char* tag)
	{
		m_tag = _id(lowcase(tag));
	}

	void html_tag::set_attr(const char* _name, const char* _val)
	{
		if(_name && _val)
		{
			// a name already in lower case (nearly all) is used as it is, not copied
			std::string_view name(_name);
			std::string lowered;
			if(std::any_of(name.begin(), name.end(), [](char c) { return c >= 'A' && c <= 'Z'; }) && !attr_key::encoded(name))
			{
				lowered = lowcase(_name);
				name = lowered;
			}

			// values keep their case: attribute selectors are case-sensitive even in quirks mode
			m_attrs.set(name, _val);

			attr_generations[1].fetch_add(1, std::memory_order_relaxed);

			if(name == "style")
			{
				m_inline_changed = true;
				attr_generations[0].fetch_add(1, std::memory_order_relaxed);
			}

			if(name == "class" || name == "id") read_names();
		}
	}

	void html_tag::copy_attributes(const html_tag& from)
	{
		if(from.m_attrs.empty()) return;

		m_attrs = from.m_attrs;
		attr_generations[1].fetch_add(1, std::memory_order_relaxed);

		if(m_attrs.contains("style"))
		{
			m_inline_changed = true;
			attr_generations[0].fetch_add(1, std::memory_order_relaxed);
		}

		const document::ptr doc = get_document();
		const document::ptr source = from.get_document();
		if(doc == source || (doc && source && doc->mode() == source->mode()))
		{
			m_classes = from.m_classes;
			m_id = from.m_id;
			note_class_bits();
			return;
		}

		read_names();
	}

	void html_tag::note_class_bits()
	{
		uint64_t bits = 0;
		for(string_id name : m_classes)
			bits |= class_bit(name);
		add_class_bits(bits);
	}

	void html_tag::read_names()
	{
		read_names(get_document()->mode());
	}

	void html_tag::read_names(document_mode mode)
	{
		const auto classes = m_attrs.find("class");
		const auto id = m_attrs.find("id");
		if(classes == m_attrs.end() && id == m_attrs.end()) return;

		const bool quirks = mode == quirks_mode;
		std::string lowered;
		auto name = [&](const std::string& value) -> const std::string&
		{
			if(!quirks) return value;

			lowered = value;
			lcase(lowered);
			return lowered;
		};

		if(classes != m_attrs.end())
		{
			const std::string& text = name(classes->second);

			m_classes.clear();
			for(size_t at = text.find_first_not_of(whitespace); at != std::string::npos;)
			{
				const size_t end = text.find_first_of(whitespace, at);
				const bool whole = at == 0 && end == std::string::npos;
				m_classes.push_back(whole ? _id(text) : _id(text.substr(at, end - at)));
				at = end == std::string::npos ? end : text.find_first_not_of(whitespace, end);
			}
			note_class_bits();
		}

		if(id != m_attrs.end())
		{
			m_id = _id(name(id->second));
		}
	}

	const char* html_tag::get_attr(const char* name, const char* def) const
	{
		auto attr = m_attrs.find(name);
		if(attr != m_attrs.end())
		{
			return attr->second.c_str();
		}

		// xlink:href, xml:lang, xmlns: the ones the engine asks for that may have a namespace
		if(name[0] == 'x')
		{
			if(const auto* known = attr_key::find_known(m_attrs, name)) return known->second.c_str();
		}

		return def;
	}

	html::elements_list html::html_tag::select_all(const std::string& selector)
	{
		css_selector sel;
		sel.parse(selector, get_document()->mode());

		return select_all(sel);
	}

	html::elements_list html::html_tag::select_all(const css_selector& selector)
	{
		html::elements_list res;
		select_all(selector, res);
		return res;
	}

	void html::html_tag::select_all(const css_selector& selector, elements_list& res)
	{
		if(select(selector))
		{
			res.push_back(shared_from_this());
		}

		for(auto& el : m_children)
		{
			el->select_all(selector, res);
		}
	}

	html::element::ptr html::html_tag::select_one(const std::string& selector)
	{
		css_selector sel;
		sel.parse(selector, get_document()->mode());

		return select_one(sel);
	}

	html::element::ptr html::html_tag::select_one(const css_selector& selector)
	{
		if(select(selector))
		{
			return shared_from_this();
		}

		for(auto& el : m_children)
		{
			element::ptr res = el->select_one(selector);
			if(res)
			{
				return res;
			}
		}

		return nullptr;
	}

	void html::html_tag::get_content_size(size& sz, pixel_t max_width)
	{
		sz.height = 0;
		if(css().get_display() == display_block)
		{
			sz.width = max_width;
		}
		else
		{
			sz.width = 0;
		}
	}

	bool html_tag::get_custom_property(string_id name, css_token_vector& result) const
	{
		// @property: a value not of the registered type uses the initial value
		auto doc = get_document();
		const registered_property* reg = doc ? doc->get_registered_property(name) : nullptr;

		for(const html_tag* el = this; el;)
		{
			if(!el->animated_vars().empty())
			{
				auto it = el->animated_vars().find(name);
				if(it != el->animated_vars().end())
				{
					result = it->second;
					return true;
				}
			}

			const property_value& value = el->m_style.get_property(name);
			if(value.is<css_token_vector>())
			{
				// initial is guaranteed-invalid, so var() takes its fallback
				const auto& toks = value.get<css_token_vector>();
				const css_token* kw = nullptr;
				for(const auto& t : toks)
				{
					if(t.type == WHITESPACE) continue;

					if(kw || t.type != IDENT)
					{
						kw = nullptr;
						break;
					}

					kw = &t;
				}

				if(kw)
				{
					std::string k = lowcase(kw->ident());
					bool inherit = k == "inherit" || ((k == "unset" || k == "revert" || k == "revert-layer") && !(reg && !reg->inherits));
					if(k == "initial" || ((k == "unset" || k == "revert" || k == "revert-layer") && !inherit)) break;

					if(inherit)
					{
						auto parent = el->m_parent.lock();
						el = dynamic_cast<const html_tag*>(parent.get());
						continue;
					}
				}

				result = toks;

				bool valid = true;
				if(reg && reg->kind != registered_property::k_any &&
				   std::none_of(result.begin(), result.end(), [](const css_token& t) { return t.type == CV_FUNCTION; }))
				{
					typed_value v;
					valid = parse_typed_value(result, reg->kind, v, doc.get(), el->css().get_font_metrics());
				}

				if(valid) return true;
				break;
			}

			if(reg && !reg->inherits && !value.is<inherit>()) break;

			auto parent = el->m_parent.lock();
			el = dynamic_cast<const html_tag*>(parent.get());
		}

		if(reg && !reg->initial.empty())
		{
			result = reg->initial;
			return true;
		}

		return doc && doc->titlebar_area(name, result);
	}

	void html_tag::custom_property_names(std::vector<string_id>& out) const
	{
		for(const html_tag* el = this; el;)
		{
			for(const auto& v : el->animated_vars())
			{
				if(!std::ranges::contains(out, v.first)) out.push_back(v.first);
			}

			for(const auto& p : el->m_style.properties())
			{
				const std::string& n = _s(p.first);
				if(n.size() > 2 && n[0] == '-' && n[1] == '-' && !std::ranges::contains(out, p.first)) out.push_back(p.first);
			}

			auto parent = el->m_parent.lock();
			el = dynamic_cast<const html_tag*>(parent.get());
		}
	}

	const property_value& html_tag::declared_logical(string_id name) const
	{
		const property_value& physical = m_style.get_property(name);

		auto own = [&](string_id id, int def, int (css_properties::*get)() const)
		{
			const property_value& v = m_style.get_property(id);
			if(v.is<int>()) return v.get<int>();
			if(v.is<initial>()) return def;

			auto p = parent();
			return p ? (p->css().*get)() : def;
		};

		// in a turned vertical flow the physical sides are turned later
		int wm = own(_writing_mode_, writing_mode_horizontal_tb, &css_properties::get_writing_mode);
		const bool rtl = own(_direction_, direction_ltr, &css_properties::get_direction) == direction_rtl;

		string_id other = style::logical_counterpart(name, wm, rtl);
		if(other == empty_id) return physical;

		const property_value& logical = m_style.get_property(other);
		if(logical.is<invalid>()) return physical;
		if(physical.is<invalid>() || style::beats(logical, physical)) return logical;
		return physical;
	}

	int html_tag::turned_flow_dir() const
	{
		auto dir = [](const css_properties& c)
		{
			return c.vertical_direction();
		};

		const int d = dir(css());
		if(!d || is_one_of(css().get_position(), element_position_absolute, element_position_fixed)) return 0;

		element::ptr root;
		for(auto e = parent(); e; e = e->parent())
		{
			if(dir(e->css()) != d) break;

			auto pp = e->parent();
			if(!pp || dir(pp->css()) != d)
			{
				root = e;
				break;
			}
		}

		if(!root || root->is_root() || root->is_replaced()) return 0;

		if(!is_one_of(root->css().get_display(), display_block, display_inline_block, display_flex, display_inline_flex, display_grid,
		              display_inline_grid, display_list_item, display_table_cell, display_flow_root))
		{
			return 0;
		}

		return d;
	}

	bool html_tag::can_share_styles() const
	{
		if(m_animations || !m_styles_computed) return false;
		if(!css().get_animations().empty()) return false;
		if(css().get_field_sizing() == field_sizing_content || has_auto_dir()) return false;

		for(const auto& child : m_children)
		{
			if(!is_one_of(child->tag(), __tag_before_, __tag_after_)) continue;
			if(const html_tag* pseudo = child->as_html_tag(); pseudo && !pseudo->can_share_styles()) return false;
		}

		return rare().m_first_letter_rules.empty() && rare().m_first_line_rules.empty();
	}

	void html_tag::share_pseudo_elements_from(const html_tag& src, const std::function<void(const element::ptr&)>& apply)
	{
		for(const auto& child : src.m_children)
		{
			bool before = child->tag() == __tag_before_;
			if(!before && child->tag() != __tag_after_) continue;

			auto pseudo = std::dynamic_pointer_cast<html_tag>(child);
			if(!pseudo) continue;

			element::ptr el = before ? add_pseudo_before(pseudo->m_style) : add_pseudo_after(pseudo->m_style);
			auto tag = std::dynamic_pointer_cast<html_tag>(el);
			if(!tag) continue;

			tag->add_style(pseudo->m_style);
			tag->share_styles_from(*pseudo);
			if(auto *to = pseudo_element(tag.get()), *from = pseudo_element(pseudo.get()); to && from)
			{
				to->take_rules(*from);
				to->fill_quotes();
			}

			tag->set_initialized(true);

			for(const auto& content : tag->children())
				apply(content);
		}
	}

	void html_tag::positioned_changed(document* doc)
	{
		doc->note_positioned_change();
		for_painted_renders(this,
		                    [](const std::shared_ptr<render_item>& ri)
		                    {
								ri->note_positioned_below();
								return true;
							});
	}

	void html_tag::share_styles_from(const html_tag& src)
	{
		if(m_rare_part) m_rare_part->m_has_results.clear();

		if(auto doc = get_document())
		{
			doc->note_style_change();
			positioned_changed(doc.get());
		}

		m_style = src.m_style;
		m_var_decls = src.m_var_decls;
		m_used_styles = src.m_used_styles;
		m_master_styles = src.m_master_styles;
		m_css.share(src.m_css.shared());
		m_text_css = src.m_text_css;
		m_styles_computed = true;
		if(!css().get_transitions().empty()) rare_w().m_written_props = m_style.shared_props();

		if(auto doc = get_document(); doc && css().get_container_type() != container_type_normal) doc->note_container_element(this);

		m_layout_sig = src.m_layout_sig;
		m_layout_sig_valid = src.m_layout_sig_valid;
		m_structure_flags |= src.m_structure_flags;

		for_painted_renders(this,
		                    [](const std::shared_ptr<render_item>& ri)
		                    {
								ri->note_restyled();
								return true;
							});
	}

	html_tag::kept_styles html_tag::keep_styles() const
	{
		return {m_tag,          m_style,    m_var_decls,  m_used_styles,      m_master_styles,
		        m_css.shared(), m_text_css, m_layout_sig, m_layout_sig_valid, m_structure_flags};
	}

	void html_tag::take_styles(const kept_styles& from, document& doc)
	{
		doc.note_style_change();
		positioned_changed(&doc);

		m_style = from.declared;
		m_var_decls = from.vars;
		m_used_styles = from.used;
		m_master_styles = from.master;
		m_css.share(from.css);
		m_text_css = from.text_css;
		if(!css().get_transitions().empty()) rare_w().m_written_props = m_style.shared_props();
		m_layout_sig = from.layout_sig;
		m_layout_sig_valid = from.layout_sig_valid;
		m_structure_flags |= from.structure_flags;
		m_styles_computed = true;

		if(css().get_container_type() != container_type_normal) doc.note_container_element(this);
	}

	void html_tag::add_animated_props()
	{
		if(animated_props().empty()) return;

		auto doc = get_document();
		int rank = m_style.cascade_rank();

		// animations override normal declarations
		m_style.set_cascade_rank(cascade_animation);
		for(const auto& [name, value] : animated_props())
		{
			const property_value& under = m_style.get_property(name);
			if(under.m_cascade != cascade_animation) rare_w().m_props_underlying[name] = under;

			m_style.add_property(name, value, "", false, doc ? doc->container() : nullptr);
		}

		m_style.set_cascade_rank(rank);
	}

	void html_tag::drop_animated_props()
	{
		std::vector<string_id> gone;
		for(const auto& [name, value] : m_style.properties())
		{
			if(value.m_cascade == cascade_animation && animated_props().find(name) == animated_props().end()) gone.push_back(name);
		}

		for(string_id name : gone)
		{
			const auto& under = rare().m_props_underlying;
			auto it = under.find(name);
			if(it != under.end())
			{
				m_style.set_parsed(name, it->second);
			}
			else
			{
				m_style.erase_properties([name](string_id n) { return n == name; });
			}
		}
	}

	bool html::html_tag::is_white_space() const
	{
		return false;
	}

	bool html::html_tag::presentational_attribute(const std::string& name) const
	{
		auto one_of = [&](std::initializer_list<const char*> names)
		{
			for(const char* n : names)
			{
				if(name == n) return true;
			}

			return false;
		};

		switch(m_tag)
		{
		case _img_:
		case _object_:
			return one_of({"width", "height", "border", "align", "hspace", "vspace"});
		case _embed_:
			return one_of({"width", "height", "align", "hspace", "vspace"});
		case _iframe_:
			return one_of({"width", "height", "frameborder", "align", "hspace", "vspace"});
		case _hr_:
			return one_of({"width", "size", "color", "noshade", "align"});
		case _h1_:
		case _h2_:
		case _h3_:
		case _h4_:
		case _h5_:
		case _h6_:
		case _legend_:
			return one_of({"align"});
		case _ul_:
		case _ol_:
		case _li_:
			return one_of({"type"});
		case _thead_:
		case _tbody_:
		case _tfoot_:
			return one_of({"align", "valign"});
		case _td_:
		case _th_:
			return one_of({"width", "height", "background", "bgcolor", "align", "valign"});
		case _tr_:
			return one_of({"height", "align", "valign", "bgcolor"});
		case _table_:
			return one_of({"width", "height", "cellspacing", "border", "bordercolor", "bgcolor"});
		case _font_:
			return one_of({"color", "face", "size"});
		case _p_:
		case _div_:
			return one_of({"align"});
		case _input_:
			return one_of({"size", "type"});
		case _textarea_:
			return one_of({"cols", "rows"});
		default:
			return false;
		}
	}

	void html::html_tag::remake_presentational_hints()
	{
		// parse_attributes() writes the hints into the style of an element that has none yet: this one's is put
		// aside for the call
		style kept(m_style);
		m_style.clear();

		t_own_hints_only = true;
		parse_attributes();
		t_own_hints_only = false;

		if(m_style.empty())
			m_hints.reset();
		else
			m_hints = std::make_shared<style>(m_style);

		m_style = kept;
	}

	// align of an image or a frame: to a side, or against the line
	static void hint_image_align(html_tag& el, const std::string& align)
	{
		if(align == "left" || align == "right")
		{
			el.add_presentational_hint(_float_, align);
			el.add_presentational_hint(_vertical_align_, "top");
			return;
		}

		static constexpr std::pair<const char*, const char*> values[] = {
			{"top", "top"},          {"texttop", "text-top"}, {"middle", "-webkit-baseline-middle"}, {"center", "-webkit-baseline-middle"},
			{"absmiddle", "middle"}, {"absbottom", "bottom"},
		};

		for(const auto& [name, value] : values)
		{
			if(align == name) el.add_presentational_hint(_vertical_align_, value);
		}
	}

	static void hint_list_type(html_tag& el, const char* type)
	{
		static constexpr std::pair<const char*, const char*> numbers[] = {
			{"1", "decimal"}, {"a", "lower-alpha"}, {"A", "upper-alpha"}, {"i", "lower-roman"}, {"I", "upper-roman"}};
		for(const auto& [name, value] : numbers)
		{
			if(el.tag() != _ul_ && strcmp(type, name) == 0) el.add_presentational_hint(_list_style_type_, value);
		}

		for(const char* name : {"none", "disc", "circle", "square"})
		{
			if(el.tag() != _ol_ && _stricmp(type, name) == 0) el.add_presentational_hint(_list_style_type_, name);
		}
	}

	static void hint_rule(html_tag& el, const std::string& align)
	{
		if(align == "left" || align == "right" || align == "center")
		{
			el.add_presentational_hint(_margin_left_, align == "left" ? "0px" : "auto");
			el.add_presentational_hint(_margin_right_, align == "right" ? "0px" : "auto");
		}

		const char* color = el.get_attr("color");
		if(!color && el.get_attr("noshade")) color = "gray";
		if(color)
		{
			el.add_presentational_hint(_border_style_, "solid");
			el.add_presentational_hint(_border_color_, color);
			el.add_presentational_hint(_background_color_, color);
		}

		// with both borders
		int size = 0;
		const char* str = el.get_attr("size");
		if(!str || !html_parse_non_negative_integer(str, size)) return;

		if(size <= 1)
			el.add_presentational_hint(_border_bottom_width_, "0px");
		else
			el.add_presentational_hint(_height_, std::to_string(size - 2) + "px");
	}

	void html::html_tag::parse_attributes()
	{
		auto align = [this]
		{
			return lowcase(trim(std::string(get_attr("align", ""))));
		};

		switch(m_tag)
		{
		case _img_:
		case _object_:
		case _embed_:
		case _iframe_:
			hint_image_align(*this, align());
			if(const char* space = get_attr("hspace"))
			{
				map_to_dimension_property(_margin_left_, space);
				map_to_dimension_property(_margin_right_, space);
			}
			if(const char* space = get_attr("vspace"))
			{
				map_to_dimension_property(_margin_top_, space);
				map_to_dimension_property(_margin_bottom_, space);
			}
			break;

		case _hr_:
			hint_rule(*this, align());
			if(const char* width = get_attr("width")) map_to_dimension_property(_width_, width);
			break;

		case _h1_:
		case _h2_:
		case _h3_:
		case _h4_:
		case _h5_:
		case _h6_:
		case _legend_:
			if(!get_attr("align")) break;
			if(const std::string to = align(); is_one_of(to, "left", "center", "right", "justify"))
				add_presentational_hint(_text_align_, to);
			break;

		case _ul_:
		case _ol_:
		case _li_:
			if(const char* type = get_attr("type")) hint_list_type(*this, type);
			break;

		case _thead_:
		case _tbody_:
		case _tfoot_:
			if(const char* to = get_attr("align")) add_presentational_hint(_text_align_, legacy_align(to));
			if(const char* valign = get_attr("valign")) add_presentational_hint(_vertical_align_, valign);
			break;

		default:
			break;
		}

		if(m_tag == _img_ || m_tag == _object_)
		{
			const char* border = get_attr("border");
			char* end = nullptr;
			long width = border ? std::strtol(border, &end, 10) : -1;

			if(width >= 0 && end != border)
			{
				add_presentational_hint(_border_width_, std::to_string(width) + "px");
				add_presentational_hint(_border_style_, "solid");
			}
		}

		if(t_own_hints_only) return;

		for(auto& el : m_children)
		{
			if(!keeps_style(el.get())) el->parse_attributes();
		}
	}

	void html::html_tag::get_text(std::string& text) const
	{
		for(auto& el : m_children)
		{
			el->get_text(text);
		}
	}

	bool html::html_tag::is_body() const
	{
		return false;
	}

	void html::html_tag::set_data(const char* /*data*/)
	{
	}

	bool html::html_tag::is_replaced() const
	{
		return false;
	}

	std::string html_tag::dump_get_name()
	{
		if(m_tag == empty_id)
		{
			return "anon [html_tag]";
		}

		return _s(m_tag) + " [html_tag]";
	}

	void html_tag::map_to_pixel_length_property(string_id prop_name, const std::string& attr_value)
	{
		int n;
		if(html_parse_non_negative_integer(attr_value, n))
		{
			css_token tok(DIMENSION, static_cast<float>(n), css_number_integer, "px");
			m_style.add_property(prop_name, {tok});
		}
	}

	void html_tag::map_to_pixel_length_property_with_default_value(string_id prop_name, const std::string& attr_value, int default_value)
	{
		int n = default_value;
		html_parse_non_negative_integer(attr_value, n);

		css_token tok(DIMENSION, static_cast<float>(n), css_number_integer, "px");
		m_style.add_property(prop_name, {tok});
	}

	void html_tag::map_to_dimension_property(string_id prop_name, const std::string& attr_value)
	{
		float x = 0;
		html_dimension_type type = html_length;
		if(!html_parse_dimension_value(attr_value, x, type))
		{
			return;
		}

		css_token tok;
		if(type == html_length)
		{
			tok = {DIMENSION, x, css_number_number, "px"};
		}
		else
		{
			tok = {PERCENTAGE, x, css_number_number};
		}

		m_style.add_property(prop_name, {tok});
	}

	void html_tag::map_to_dimension_property_ignoring_zero(string_id prop_name, const std::string& attr_value)
	{
		float x = 0;
		html_dimension_type type = html_length;
		if(!html_parse_nonzero_dimension_value(attr_value, x, type))
		{
			return;
		}

		css_token tok;
		if(type == html_length)
		{
			tok = {DIMENSION, x, css_number_number, "px"};
		}
		else
		{
			tok = {PERCENTAGE, x, css_number_number};
		}

		m_style.add_property(prop_name, {tok});
	}

	bool html_tag::from_presentational_hint(string_id name) const
	{
		if(!m_hints) return false;

		const property_value& hint = m_hints->get_property(name);
		if(hint.is<invalid>()) return false;

		// combine keeps a hint's cascade rank, which no rule of the cascade has
		return m_style.get_property(name).m_cascade == hint.m_cascade;
	}

	element::ptr html_tag::find_placeholder() const
	{
		for(const auto& child : m_children)
		{
			if(child->tag() == __tag_placeholder_) return child;

			if(child->tag() == __tag_field_text_)
			{
				for(const auto& sub : child->children())
				{
					if(sub->tag() == __tag_placeholder_) return sub;
				}
			}
		}

		return nullptr;
	}
} // namespace yurba::html
