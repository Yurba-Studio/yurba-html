#include <algorithm>
#include <array>
#include <cstring>
#include <set>
#include "attr_key.h"
#include "document.h"
#include "document_container.h"
#include "el_control.h"
#include "el_image.h"
#include "el_media.h"
#include "el_meter.h"
#include "el_svg.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"
#include "html_tag_internal.h"

namespace yurba::html
{
	namespace
	{
		bool compound_can_match(const css_element_selector& c, string_id tag, string_id id, const id_list& classes)
		{
			if(c.m_tag != star_id && c.m_tag != tag) return false;

			for(const auto& a : c.m_attrs)
			{
				if(a.type == select_class && !std::ranges::contains(classes, a.name)) return false;
				if(a.type == select_id && a.name != id) return false;
			}

			return true;
		}

		// :has() or a sibling position other than first/last/only child, nested ones included
		bool compound_positional(const css_element_selector& c, string_id tag, string_id id, const id_list& classes)
		{
			for(const auto& a : c.m_attrs)
			{
				if(a.type != select_pseudo_class) continue;

				if(a.name == _nth_child_ || a.name == _nth_last_child_ || a.name == _nth_of_type_ || a.name == _nth_last_of_type_ ||
				   a.name == _first_of_type_ || a.name == _last_of_type_ || a.name == _only_of_type_ || a.name == _has_)
				{
					return true;
				}

				for(const auto& sub : a.selector_list())
				{
					for(css_compound_ref s = sub->chain(); s; s = s.left())
					{
						const bool subject = s.index() == 0;
						if(subject && !compound_can_match(s.right(), tag, id, classes)) continue;
						if(compound_positional(s.right(), subject ? tag : star_id, id, classes)) return true;
					}
				}
			}

			return false;
		}

		bool compound_maybe_positional(const css_element_selector& c)
		{
			for(const auto& a : c.m_attrs)
			{
				if(a.type != select_pseudo_class) continue;

				if(a.name == _nth_child_ || a.name == _nth_last_child_ || a.name == _nth_of_type_ || a.name == _nth_last_of_type_ ||
				   a.name == _first_of_type_ || a.name == _last_of_type_ || a.name == _only_of_type_ || a.name == _has_)
				{
					return true;
				}

				for(const auto& sub : a.selector_list())
				{
					for(css_compound_ref s = sub->chain(); s; s = s.left())
					{
						if(compound_maybe_positional(s.right())) return true;
					}
				}
			}

			return false;
		}

		// compounds that match by the place among the siblings, and those that hold one
		bool collect_edges(css_compound_ref c, std::vector<css_compound_ref>& out)
		{
			bool found = false;
			for(const auto& a : c.attrs())
			{
				if(a.type == select_pseudo_class && is_one_of(a.name, _first_child_, _last_child_, _only_child_)) found = true;

				for(const auto& sub : a.selector_list())
				{
					for(css_compound_ref s = sub->chain(); s; s = s.left())
						found |= collect_edges(s, out);
				}
			}

			if(found) out.push_back(c);
			return found;
		}

		// asks for more than names, attributes and what they say: a state, a place, the content
		bool reads_state(const css_compound_ref& c)
		{
			if(c.has_left() && (c.combinator() == combinator_adjacent_sibling || c.combinator() == combinator_general_sibling)) return true;

			for(const auto& a : c.attrs())
			{
				if(a.type == select_pseudo_class && !is_one_of(a.name, _root_, _host_, _is_, _where_, _not_, _link_, _any_link_))
					return true;

				for(const auto& sub : a.selector_list())
				{
					for(css_compound_ref s = sub->chain(); s; s = s.left())
					{
						if(reads_state(s)) return true;
					}
				}
			}

			return false;
		}

		// what a selector asks of the ancestors of the element it matches
		void collect_context(css_compound_ref c, bool subject, std::vector<css_compound_ref>& out)
		{
			for(; c; c = c.left())
			{
				if(!subject && reads_state(c)) out.push_back(c);

				if(subject)
				{
					for(const auto& a : c.attrs())
					{
						for(const auto& sub : a.selector_list())
							collect_context(sub->chain(), true, out);
					}
				}

				subject = false;
			}
		}

		uint64_t mix_names(uint64_t h, uint64_t v)
		{
			return (h ^ v) * 1099511628211ull;
		}

		// the compounds whose tag, id and classes fit
		const std::vector<css_compound_ref>& fitting(const std::vector<css_compound_ref>& compounds,
		                                             std::unordered_map<uint64_t, std::vector<css_compound_ref>>& known, string_id tag,
		                                             string_id id, const id_list& classes)
		{
			uint64_t key = mix_names(mix_names(1469598103934665603ull, static_cast<uint64_t>(tag)), static_cast<uint64_t>(id));
			for(string_id c : classes)
				key = mix_names(key, static_cast<uint64_t>(c));

			auto [it, fresh] = known.try_emplace(key);
			if(fresh)
			{
				for(const auto& c : compounds)
				{
					if(compound_can_match(c.right(), tag, id, classes)) it->second.push_back(c);
				}
			}

			return it->second;
		}

		// What a selector asks about an attribute's value, kept in document::m_value_attrs after the name itself:
		// the name, this mark, the matcher, 'i' if in any case or 's', the value
		constexpr char value_test_mark = '\x1f';

		std::string value_test(const css_attribute_selector& a)
		{
			std::string test = _s(a.name);
			test += value_test_mark;
			test += a.matcher;
			test += a.caseless_match ? 'i' : 's';
			test += a.value();
			return test;
		}

		// adds what the selectors find out about the value; false if they ask too much, the value itself is shorter then
		bool add_value_answers(const std::set<std::string>& tests, const std::string& name, const std::string& value, std::string& out)
		{
			constexpr int most = 32;
			const std::string start = name + value_test_mark;
			std::string answers = "?";
			std::string low;
			int count = 0;

			for(auto it = tests.lower_bound(start); it != tests.end() && it->starts_with(start); ++it)
			{
				if(++count > most) return false;

				const auto matcher = static_cast<attr_matcher>((*it)[start.size()]);
				const bool any_case = (*it)[start.size() + 1] == 'i';
				if(any_case && low.empty()) low = lowcase(value);

				answers += attribute_value_matches(any_case ? low : value, matcher, it->substr(start.size() + 2)) ? '1' : '0';
			}

			out += answers;
			return true;
		}

		void collect_selector_attrs(const css_element_selector& c, std::set<std::string>& out, std::set<std::string>& values)
		{
			for(const auto& a : c.m_attrs)
			{
				if(a.type == select_attr)
				{
					out.insert(_s(a.name));
					if(a.matcher != attribute_exists)
					{
						values.insert(_s(a.name));
						values.insert(value_test(a));
					}
				}

				for(const auto& sub : a.selector_list())
				{
					for(css_compound_ref s = sub->chain(); s; s = s.left())
						collect_selector_attrs(s.right(), out, values);
				}
			}
		}

		// neither it nor anything in it; put in under display: none, elements are initialized and have no styles
		bool has_no_styles(const element::ptr& el)
		{
			const html_tag* tag = el->as_html_tag();
			return !tag || (!tag->styles_computed() && std::ranges::all_of(el->children(), has_no_styles));
		}

		// two new elements that may be rows of one list
		bool look_alike(const element::ptr& a, const element::ptr& b)
		{
			const html_tag* x = a->as_html_tag();
			const html_tag* y = b->as_html_tag();
			return x && y && x->tag() == y->tag() && std::ranges::equal(x->classes(), y->classes()) &&
			       (!b->initialized() || has_no_styles(b));
		}
	} // namespace

	void document::update_share_cache()
	{
		// keyed on versions: a same-size replacement sheet must drop cached pointers
		size_t key = m_styles.version() * 1000003 + m_master_css.version() * 1009 + m_user_css.version();
		if(key == m_share_cache_key && !m_selector_attrs.empty()) return;

		m_share_cache_key = key;
		m_sibling_sensitive.clear();
		m_edge_matches.clear();
		m_context_matches.clear();
		clear_share_sources();

		// added author selectors only add attributes, so no full rescan per insert; a removal or a UA/user sheet
		// change starts over
		size_t base = m_styles.removal_version() * 1000003 + m_master_css.version() * 1009 + m_user_css.version();
		bool full = base != m_share_base_key || m_selector_attrs.empty();
		m_share_base_key = base;

		if(full)
		{
			m_selector_attrs.clear();
			m_selector_attrs.insert("");
			m_value_attrs.clear();
			m_positional_selectors.clear();
			m_edge_compounds.clear();
			m_context_compounds.clear();
		}

		for(const css* sheet : {&m_master_css, &m_styles, &m_user_css})
		{
			if(!full && sheet != &m_styles) continue;

			for(const auto& sel : sheet->selectors())
			{
				if(!full && sel->m_share_scanned) continue;

				sel->m_share_scanned = true;

				bool positional = false;
				for(css_compound_ref s = sel->chain(); s; s = s.left())
				{
					collect_selector_attrs(s.right(), m_selector_attrs, m_value_attrs);
					if(!positional &&
					   ((s.has_left() && (s.combinator() == combinator_adjacent_sibling || s.combinator() == combinator_general_sibling)) ||
					    compound_maybe_positional(s.right())))
					{
						positional = true;
					}
				}

				if(positional) m_positional_selectors.push_back(sel.get());

				for(css_compound_ref s = sel->chain(); s; s = s.left())
					collect_edges(s, m_edge_compounds);

				// the compound of ::part() is the host's, above the element
				collect_context(sel->chain(), !sel->m_cross_scope, m_context_compounds);
			}
		}
	}

	void document::collect_share_context(const element::ptr& parent, share_context& context) const
	{
		context.names.clear();
		for(auto p = parent; p; p = p->parent())
		{
			add_share_names(p.get(), context.names);
			for(const auto& c : p->children())
				add_share_names(c.get(), context.names);
		}

		context.hash = 1469598103934665603ull;
		for(string_id n : context.names)
			context.hash = (context.hash ^ static_cast<uint64_t>(n)) * 1099511628211ull;
	}

	void document::add_share_names(const element* e, std::set<string_id>& names) const
	{
		if(auto t = e->as_html_tag())
		{
			if(t->m_id != empty_id) names.insert(t->m_id);
			names.insert(t->m_classes.begin(), t->m_classes.end());
		}
	}

	// first, last and only child are part of the shape, not checked here
	bool document::sibling_sensitive(const element::ptr& root, const share_context& context)
	{
		auto tag = root->as_html_tag();
		if(!tag) return true;

		update_share_cache();

		std::set<string_id> own;
		std::function<void(const element*)> subtree = [&](const element* e)
		{
			add_share_names(e, own);
			for(const auto& c : e->children())
				subtree(c.get());
		};

		subtree(root.get());

		uint64_t hash = context.hash;
		for(string_id n : own)
			hash = (hash ^ (static_cast<uint64_t>(n) + 0x9E3779B97F4A7C15ull)) * 1099511628211ull;

		std::string key =
			std::to_string(static_cast<int>(tag->tag())) + "#" + std::to_string(static_cast<int>(tag->m_id)) + "@" + std::to_string(hash);
		for(string_id c : tag->m_classes)
			key += "." + std::to_string(static_cast<int>(c));

		auto it = m_sibling_sensitive.find(key);
		if(it != m_sibling_sensitive.end()) return it->second;

		auto present = [&](string_id n)
		{
			return own.count(n) || context.names.count(n);
		};

		auto names_present = [&](const css_selector& sel)
		{
			for(css_compound_ref s = sel.chain(); s; s = s.left())
			{
				for(const auto& a : s.attrs())
				{
					if((a.type == select_class || a.type == select_id) && !present(a.name)) return false;
				}
			}

			return true;
		};

		bool sensitive = false;

		// only sibling/positional selectors; walking all is too slow
		{
			for(const css_selector* sel : m_positional_selectors)
			{
				bool checked = false;
				for(css_compound_ref s = sel->chain(); s && !sensitive; s = s.left())
				{
					bool sibling =
						s.has_left() && (s.combinator() == combinator_adjacent_sibling || s.combinator() == combinator_general_sibling);
					const css_element_selector compound = s.right();
					if((sibling || compound_positional(compound, tag->tag(), tag->m_id, tag->m_classes)) &&
					   compound_can_match(compound, tag->tag(), tag->m_id, tag->m_classes))
					{
						if(!checked)
						{
							checked = true;
							if(!names_present(*sel)) break;
						}

						sensitive = true;
						if(getenv("YURBA_HTML_SHARE_DEBUG") && sel->source())
							fprintf(stderr, "share: <%s> sensitive by %s\n", tag->get_tagName(), sel->source()->selector().c_str());
					}
				}

				if(sensitive) break;
			}
		}

		m_sibling_sensitive[key] = sensitive;
		return sensitive;
	}

	// Can a custom element's styles depend on this attribute's value without a selector or attr() naming it?
	static bool styles_read_value(const std::string& name)
	{
		static const std::set<std::string, std::less<>> names{"class",    "id",     "style", "dir",  "lang",
		                                                      "xml:lang", "hidden", "slot",  "part", "exportparts"};
		return attr_key::encoded(name) || names.contains(name);
	}

	// Does nothing but a selector or attr() read the attribute's value? That it is there may matter (:link)
	static bool only_rules_read(std::string_view name)
	{
		return name == "href" || name == "title" || name == "for" || name == "target" || name == "rel";
	}

	bool document::id_in_rules(string_id id) const
	{
		return std::ranges::any_of(std::array{&m_master_css, &m_styles, &m_user_css}, [id](const css* sheet)
		                           { return sheet->dependency(select_id, id) != 0 || sheet->used_in_has(select_id, id) != 0; });
	}

	// what the subtree's styles depend on besides the ancestors
	void document::shape_signature(const element::ptr& el, std::string& out) const
	{
		if(el->is_text())
		{
			char t = el->is_white_space() ? 'W' : 'T';
			if(out.empty() || out.back() != t) out += t;
			return;
		}

		auto tag = el->as_html_tag();
		if(!tag)
		{
			out += '<';
			out += el->get_tagName();
			out += '>';
			return;
		}

		// a slotted child and the slot's fallback have different rules, and so has a light child no slot took
		if(el->is_slotted())
			out += 's';
		else if(el->unslotted())
			out += 'u';

		const std::type_info* type = &typeid(*el);
		out += '(';
		out.append(reinterpret_cast<const char*>(&type), sizeof(type));
		out += el->get_tagName();

		// the rules of its shadow tree: its group, or the tree itself when it has selectors of its own
		if(const int scope = el->shadow_scope())
		{
			const int group = scope_class(scope);
			out += '#';
			out += std::to_string(group != scope || m_direct_scopes.contains(scope) ? group : 0);
		}

		static const bool answers_off = getenv("YURBA_HTML_NO_VALUE_ANSWERS") != nullptr;
		const bool custom = strchr(el->get_tagName(), '-') != nullptr;
		for(const auto& [name, value] : tag->m_attrs)
		{
			const bool selected = m_selector_attrs.contains(name);
			const bool only_selected = name.starts_with("data-") || name.starts_with("aria-") || name.starts_with("on");
			if(only_selected && !selected) continue;

			out += ' ';
			out += name;

			// Nothing but selectors and attr() reads it, as in <my-row text="...">: that it's there and what they find is enough
			const bool field_value = name == "value" && is_one_of(tag->tag(), _input_, _textarea_);
			if((only_selected || field_value || only_rules_read(name) || (custom && !styles_read_value(name))) &&
			   !m_content_attrs.contains(_id(name)) && !answers_off)
			{
				const size_t before = out.size();
				if(field_value) out += value.empty() ? "=0" : "=1";
				if(add_value_answers(m_value_attrs, name, value, out)) continue;

				out.resize(before);
			}

			// each row can have an id of its own
			if(name == "id" && !m_value_attrs.contains(name) && !m_content_attrs.contains(_id(name)) && !id_in_rules(tag->m_id)) continue;

			out += '=';
			out += value;
			out += '\x1f';
		}

		for(string_id pc : tag->m_pseudo_classes)
		{
			out += ':';
			out += _s(pc);
		}

		if(tag->tag() == _option_ && tag->checked()) out += 'c';

		// a new field has no inner box yet, the one it is compared with has
		const auto* field = is_one_of(tag->tag(), _input_, _select_, _textarea_) ? dynamic_cast<const el_control*>(tag) : nullptr;
		if(field)
		{
			// a slider's parts are sized by its value
			out += '~';
			out += field->is_range() ? field->value() : field->value().empty() ? "0" : "1";
			if(field->checked()) out += 'c';

			// as wide as its widest option
			if(field->is_select())
			{
				for(const auto& option : field->options())
				{
					out += el_control::option_label(option);
					out += '\x1f';
				}
			}
		}

		out += '{';
		for(const auto& child : el->children())
		{
			// nor does the text of a <textarea> matter
			if(field && (child->is_text() || child->tag() == __tag_field_text_)) continue;

			shape_signature(child, out);
		}

		out += "})";
	}

	// what compute_styles() starts besides the styles: an element that takes ready ones needs it as well (load events)
	static void start_loads(html_tag* tag)
	{
		if(tag->tag() == _img_)
		{
			if(auto img = dynamic_cast<el_image*>(tag)) img->request_image();
		}
		else if(tag->tag() == _video_)
		{
			auto media = dynamic_cast<el_media*>(tag);
			if(media && !media->poster().empty()) tag->get_document()->container()->load_image(media->poster().c_str(), nullptr, true);
		}
	}

	// and what it makes from the styles of its children
	static void finish_taken(html_tag* tag)
	{
		if(tag->tag() == _svg_)
		{
			if(auto svg = dynamic_cast<el_svg*>(tag)) svg->refresh_source();
		}
		else if(is_one_of(tag->tag(), _progress_, _meter_))
		{
			if(auto meter = dynamic_cast<el_meter*>(tag)) meter->choose_look();
		}
	}

	// false if the shapes differ
	bool document::share_subtree_styles(const element::ptr& src, const element::ptr& dst)
	{
		auto s = src->as_html_tag();
		auto d = dst->as_html_tag();
		if(!s || !d || typeid(*s) != typeid(*d)) return false;

		if(!s->can_share_styles())
		{
			apply_styles(dst);
			return true;
		}

		d->share_styles_from(*s);
		start_loads(d);
		d->share_pseudo_elements_from(*s, [this](const element::ptr& e) { apply_styles(e); });

		auto si = s->children().begin();
		auto se = s->children().end();
		auto di = d->children().begin();
		auto de = d->children().end();

		auto pseudo = [](const element::ptr& e)
		{
			return e->tag() == __tag_before_ || e->tag() == __tag_after_;
		};

		while(true)
		{
			while(si != se && ((*si)->is_text() || pseudo(*si)))
				++si;
			while(di != de && ((*di)->is_text() || pseudo(*di)))
			{
				if((*di)->is_text()) (*di)->compute_styles(false);
				++di;
			}

			if(si == se || di == de)
			{
				finish_taken(d);
				return si == se && di == de;
			}

			if((*si)->as_html_tag())
			{
				if(!share_subtree_styles(*si, *di)) return false;
			}
			else
			{
				(*di)->compute_styles(false);
			}

			++si;
			++di;
		}
	}

	// a removed root from an earlier call keeps its styles
	element::ptr document::kept_share_source(const std::string& sig)
	{
		auto cached = m_share_sources.find(sig);
		if(cached == m_share_sources.end()) return nullptr;

		auto& src = cached->second;
		std::string now;

		if(!src.root->parent() && src.root->as_html_tag()->m_style_epoch == src.epoch)
		{
			shape_signature(src.root, now);
		}

		if(now == src.body) return src.root;

		m_share_sources.erase(cached);
		return nullptr;
	}

	struct document::share_template
	{
			std::weak_ptr<element> parent;
			std::vector<html_tag::kept_styles> styles;
	};

	std::shared_ptr<const document::share_template> document::make_share_template(const element::ptr& root) const
	{
		static const bool off = getenv("YURBA_HTML_NO_SHARE_TEMPLATES") != nullptr;
		if(off) return nullptr;

		auto made = std::make_shared<share_template>();
		made->parent = root->parent();

		std::vector<const element*> stack{root.get()};
		while(!stack.empty())
		{
			const element* el = stack.back();
			stack.pop_back();

			const html_tag* tag = el->as_html_tag();
			if(!tag) continue;
			if(!tag->can_share_styles() || is_one_of(tag->tag(), __tag_before_, __tag_after_, _meter_, _progress_)) return nullptr;

			made->styles.push_back(tag->keep_styles());

			const auto& children = el->children();
			for(auto it = children.rbegin(); it != children.rend(); ++it)
				stack.push_back(it->get());
		}

		return made;
	}

	// false if the trees differ
	bool document::take_share_template(const share_template& from, size_t& next, const element::ptr& el)
	{
		auto tag = el->as_html_tag();
		if(!tag)
		{
			el->compute_styles(false);
			return true;
		}

		if(next >= from.styles.size() || from.styles[next].tag != tag->tag()) return false;

		tag->take_styles(from.styles[next++], *this);
		start_loads(tag);

		for(const auto& child : el->children())
		{
			if(!take_share_template(from, next, child)) return false;
		}

		finish_taken(tag);
		return true;
	}

	// where rows go and all above them that can change their styles, but for what context_can_change finds
	std::string document::share_place(const element::ptr& parent) const
	{
		uint64_t hash = 1469598103934665603ull;
		const std::hash<std::string_view> text;
		const bool reads_style = m_selector_attrs.contains("style");

		for(const element* p = parent.get(); p; p = p->parent_ptr())
		{
			const html_tag* tag = p->as_html_tag();
			if(!tag) continue;

			hash = mix_names(hash, static_cast<uint64_t>(p->tag()));
			hash = mix_names(hash, tag->m_style_epoch);

			for(const auto& [name, value] : tag->m_attrs)
			{
				const std::string_view name_text = name;
				if(name_text == "style" && !reads_style) continue;

				hash = mix_names(hash, text(name_text));
				hash = mix_names(hash, text(value));
			}

			if(const int scope = p->shadow_scope()) hash = mix_names(hash, static_cast<uint64_t>(scope_class(scope)));
		}

		char buf[128];
		snprintf(buf, sizeof(buf), "%p/%p/%llx/%zu/", static_cast<const void*>(parent.get()), static_cast<const void*>(&parent->css()),
		         static_cast<unsigned long long>(hash), m_registered_properties.size());
		return buf;
	}

	// by names alone: c fits el, and what stands left of c fits el's ancestors
	bool document::left_can_match(css_compound_ref c, const element* el)
	{
		for(const auto& a : c.attrs())
		{
			if(a.type == select_pseudo_class && a.name == _host_ && !el->shadow_scope()) return false;
		}

		if(!c.has_left()) return true;

		const css_combinator combinator = c.combinator();
		if(combinator != combinator_child && combinator != combinator_descendant) return true;

		const css_compound_ref left = c.left();
		for(const element* p = el->parent_ptr(); p; p = p->parent_ptr())
		{
			const html_tag* tag = p->as_html_tag();
			if(tag && compound_can_match(left.right(), tag->tag(), tag->m_id, tag->m_classes) && left_can_match(left, p)) return true;
			if(combinator == combinator_child) break;
		}

		return false;
	}

	// something above rows in parent can match differently with no attribute changed: styles of earlier rows don't hold
	bool document::context_can_change(const element* parent)
	{
		if(m_container_queries || m_container_units) return true;

		for(; parent; parent = parent->parent_ptr())
		{
			const html_tag* tag = parent->as_html_tag();
			if(!tag) continue;

			for(const auto& c : fitting(m_context_compounds, m_context_matches, tag->tag(), tag->m_id, tag->m_classes))
			{
				if(left_can_match(c, parent)) return true;
			}
		}

		return false;
	}

	struct document::new_siblings
	{
			struct shape
			{
					element::ptr source; // with pseudo-elements: the row itself
					std::shared_ptr<const share_template> styles;
			};

			document& doc;
			std::unordered_map<std::string, shape> shapes; // neither: these are styled one by one

			element::ptr parent;
			std::string place;
			std::optional<share_context> context;
			std::optional<bool> can_change;
			const element* first_child = nullptr;
			const element* last_child = nullptr;

			explicit new_siblings(document& d) : doc(d) {}

			void enter(const element::ptr& to);
			std::string signature(const element::ptr& el, const html_tag* tag, std::string& body);
			void style_first(const element::ptr& el, const html_tag* tag, const std::string& sig, const std::string& body);
			bool take(const element::ptr& el, const std::string& sig);
	};

	void document::new_siblings::enter(const element::ptr& to)
	{
		if(to == parent) return;

		parent = to;
		place = doc.share_place(parent);
		context.reset();
		can_change.reset();
		first_child = last_child = nullptr;
	}

	std::string document::new_siblings::signature(const element::ptr& el, const html_tag* tag, std::string& body)
	{
		std::string sig = place;

		if(!fitting(doc.m_edge_compounds, doc.m_edge_matches, tag->tag(), tag->m_id, tag->m_classes).empty())
		{
			auto counts = [](const element::ptr& e)
			{
				return e->as_html_tag() && e->tag() != __tag_before_ && e->tag() != __tag_after_;
			};

			if(!first_child)
			{
				const auto& all = parent->children();
				if(auto it = std::find_if(all.begin(), all.end(), counts); it != all.end()) first_child = it->get();
				if(auto it = std::find_if(all.rbegin(), all.rend(), counts); it != all.rend()) last_child = it->get();
			}

			sig += first_child == el.get() ? 'F' : 'f';
			sig += last_child == el.get() ? 'L' : 'l';
		}
		else
		{
			sig += '-';
		}

		doc.shape_signature(el, body);
		sig += body;
		return sig;
	}

	// the first of its shape in this call: with styles kept from an earlier one, or styled in full
	void document::new_siblings::style_first(const element::ptr& el, const html_tag* tag, const std::string& sig, const std::string& body)
	{
		shape& made = shapes[sig];

		if(!context) doc.collect_share_context(parent, context.emplace());
		if(doc.sibling_sensitive(el, *context))
		{
			doc.restyle(el);
			return;
		}

		if(!can_change) can_change = doc.context_can_change(parent.get());

		// a slotted element has a shadow tree above it too
		const bool lasting = !*can_change && !el->is_slotted();
		if(lasting)
		{
			auto it = doc.m_share_templates.find(sig);
			if(it != doc.m_share_templates.end() && it->second->parent.lock() == parent)
				made.styles = it->second;
			else
				made.source = doc.kept_share_source(sig);

			if((made.styles || made.source) && take(el, sig)) return;
		}

		doc.restyle(el);
		made = {};

		const bool ok = tag->can_share_styles();
		if(getenv("YURBA_HTML_SHARE_DEBUG")) fprintf(stderr, "share: new shape <%s> shareable %d\n", el->get_tagName(), ok ? 1 : 0);
		if(!ok) return;

		made.styles = doc.make_share_template(el);
		if(!made.styles) made.source = el;
		if(!lasting) return;

		if(doc.m_share_sources.size() + doc.m_share_templates.size() >= 64) doc.clear_share_sources();

		if(made.styles)
			doc.m_share_templates[sig] = made.styles;
		else
			doc.m_share_sources[sig] = share_source{el, body, tag->m_style_epoch};
	}

	// false if it has to be styled in full
	bool document::new_siblings::take(const element::ptr& el, const std::string& sig)
	{
		const shape from = shapes[sig];
		if(!from.styles && !from.source) return false;

		auto tag = el->as_html_tag();
		if(!el->initialized())
		{
			el->parse_attributes();
			tag->save_presentational_hints();
			add_field_texts(&doc, el);
			mark_initialized(el);
		}

		note_styled("shared", el, true);

		size_t next = 0;
		const bool taken = from.styles ? doc.take_share_template(*from.styles, next, el) && next == from.styles->styles.size()
		                               : doc.share_subtree_styles(from.source, el);

		static const bool check = getenv("YURBA_HTML_RESTYLE_CHECK") != nullptr;
		if(check && taken && !t_checking_styles) t_restyled.push_back(el);
		return taken;
	}

	void document::find_new_rows(const element::ptr& el, std::vector<element::ptr>& rows)
	{
		static const bool off = getenv("YURBA_HTML_NO_NEW_ROWS") != nullptr;
		if(off || is_one_of(el->tag(), _svg_, _input_, _select_, _textarea_, _progress_, _meter_)) return;

		constexpr size_t least = 4;
		const auto& children = el->children();

		// the second, as the first is often a heading of the others
		element::ptr model;
		std::vector<element::ptr> alike;
		if(children.size() >= least)
		{
			size_t seen = 0;
			for(const auto& child : children)
			{
				if(child->as_html_tag() && ++seen == 2)
				{
					model = child;
					break;
				}
			}

			// a row of text alone costs no more than taking its styles
			if(model && std::ranges::none_of(model->children(), [](const element::ptr& c) { return c->as_html_tag() != nullptr; }))
				model.reset();
		}

		if(model)
		{
			for(const auto& child : children)
			{
				if(look_alike(model, child)) alike.push_back(child);
			}
		}

		// some of the first ones must be the same
		auto repeats = [&]()
		{
			update_share_cache();

			std::set<std::string> shapes;
			for(size_t i = 0; i < alike.size() && i < 2 * least; i++)
			{
				std::string shape;
				shape_signature(alike[i], shape);
				if(!shapes.insert(std::move(shape)).second) return true;
			}

			return false;
		};

		bool found = alike.size() >= least && repeats();
		if(found)
		{
			share_context context;
			collect_share_context(el, context);
			found = !sibling_sensitive(model, context);
		}

		if(found) rows.insert(rows.end(), alike.begin(), alike.end());

		for(const auto& child : children)
		{
			if(child->as_html_tag() && !(found && look_alike(model, child))) find_new_rows(child, rows);
		}
	}

	void document::restyle_new_siblings(const std::vector<element::ptr>& roots)
	{
		style_cache_scope cache(this);
		if(!m_finalized || !m_root) return;

		update_share_cache();
		new_siblings rows(*this);

		for(const auto& el : roots)
		{
			if(defer_hidden(el)) continue;

			auto tag = el->as_html_tag();
			auto parent = el->parent();
			if(!tag || !parent || (el->initialized() && !has_no_styles(el)))
			{
				if(stats() && tag && el->initialized())
				{
					std::string key = "moved " + std::string(_s(tag->tag()));
					if(const char* c = tag->get_attr("class")) key += "." + std::string(c).substr(0, 30);
					key += " into " + std::string(parent ? _s(parent->tag()) : "-");
					note_styled(key.c_str(), el, true);
				}

				restyle(el);
				continue;
			}

			rows.enter(parent);

			std::string body;
			const std::string sig = rows.signature(el, tag, body);

			if(!rows.shapes.contains(sig))
				rows.style_first(el, tag, sig, body);
			else if(!rows.take(el, sig))
				restyle(el);
		}

		m_layout_dirty = true;
	}
} // namespace yurba::html
