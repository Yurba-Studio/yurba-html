#include <set>
#include "document.h"
#include "html_tag.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"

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

		void collect_selector_attrs(const css_element_selector& c, std::set<std::string>& out)
		{
			for(const auto& a : c.m_attrs)
			{
				if(a.type == select_attr) out.insert(_s(a.name));
				for(const auto& sub : a.selector_list())
				{
					for(css_compound_ref s = sub->chain(); s; s = s.left())
						collect_selector_attrs(s.right(), out);
				}
			}
		}
	} // namespace

	void document::update_share_cache()
	{
		// keyed on versions: a same-size replacement sheet must drop cached pointers
		size_t key = m_styles.version() * 1000003 + m_master_css.version() * 1009 + m_user_css.version();
		if(key == m_share_cache_key && !m_selector_attrs.empty()) return;

		m_share_cache_key = key;
		m_sibling_sensitive.clear();
		m_share_sources.clear();

		// added author selectors only add attributes, so no full rescan per insert; a removal or a UA/user sheet
		// change starts over
		size_t base = m_styles.removal_version() * 1000003 + m_master_css.version() * 1009 + m_user_css.version();
		bool full = base != m_share_base_key || m_selector_attrs.empty();
		m_share_base_key = base;

		if(full)
		{
			m_selector_attrs.clear();
			m_selector_attrs.insert("");
			m_positional_selectors.clear();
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
					collect_selector_attrs(s.right(), m_selector_attrs);
					if(!positional &&
					   ((s.has_left() && (s.combinator() == combinator_adjacent_sibling || s.combinator() == combinator_general_sibling)) ||
					    compound_maybe_positional(s.right())))
					{
						positional = true;
					}
				}

				if(positional) m_positional_selectors.push_back(sel.get());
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

		const std::type_info* type = &typeid(*el);
		out += '(';
		out.append(reinterpret_cast<const char*>(&type), sizeof(type));
		out += el->get_tagName();

		for(const auto& [name, value] : tag->m_attrs)
		{
			bool skip = (name.starts_with("data-") || name.starts_with("aria-") || (name.size() > 2 && name[0] == 'o' && name[1] == 'n')) &&
			            m_selector_attrs.find(name) == m_selector_attrs.end();
			if(skip) continue;

			out += ' ';
			out += name;

			// only emptiness of a field's value matters (:placeholder-shown)
			if(name == "value" && (tag->tag() == _input_ || tag->tag() == _textarea_) &&
			   m_selector_attrs.find(name) == m_selector_attrs.end())
			{
				out += value.empty() ? "=0" : "=1";
				continue;
			}

			out += '=';
			out += value;
			out += '\x1f';
		}

		for(string_id pc : tag->m_pseudo_classes)
		{
			out += ':';
			out += _s(pc);
		}

		out += '{';
		for(const auto& child : el->children())
			shape_signature(child, out);

		out += "})";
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

			if(si == se || di == de) return si == se && di == de;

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

	void document::restyle_new_siblings(const std::vector<element::ptr>& roots)
	{
		style_cache_scope cache(this);
		if(!m_finalized || !m_root) return;

		update_share_cache();

		// nullptr if the shape's styles can't be shared
		std::map<std::string, element::ptr> styled;
		element::ptr last_parent;
		const element* first_child = nullptr;
		const element* last_child = nullptr;
		share_context context;
		std::string where;

		for(const auto& el : roots)
		{
			if(defer_hidden(el)) continue;

			auto tag = el->as_html_tag();
			auto parent = el->parent();
			if(!tag || !parent || el->initialized())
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

			if(parent != last_parent)
			{
				last_parent = parent;
				collect_share_context(parent, context);

				first_child = last_child = nullptr;
				for(const auto& sib : parent->children())
				{
					if(!sib->as_html_tag()) continue;

					if(!first_child) first_child = sib.get();
					last_child = sib.get();
				}

				char buf[96];
				auto ptag = parent->as_html_tag();
				snprintf(buf, sizeof(buf), "%p/%p/%u/", static_cast<const void*>(parent.get()), static_cast<const void*>(&parent->css()),
				         ptag ? ptag->m_style_epoch : 0u);
				where = buf;
			}

			if(sibling_sensitive(el, context))
			{
				restyle(el);
				continue;
			}

			std::string body;
			shape_signature(el, body);

			std::string sig = where;
			sig += first_child == el.get() ? 'F' : 'f';
			sig += last_child == el.get() ? 'L' : 'l';
			sig += body;

			auto it = styled.find(sig);
			if(it == styled.end())
			{
				if(element::ptr source = kept_share_source(sig))
				{
					it = styled.emplace(sig, source).first;
				}
				else
				{
					restyle(el);

					bool ok = tag->can_share_styles();
					styled[sig] = ok ? el : nullptr;
					if(ok)
					{
						if(m_share_sources.size() >= 64) m_share_sources.clear();
						m_share_sources[sig] = share_source{el, body, tag->m_style_epoch};
					}

					if(getenv("YURBA_HTML_SHARE_DEBUG"))
						fprintf(stderr, "share: new shape <%s> shareable %d\n", el->get_tagName(), ok ? 1 : 0);
					continue;
				}
			}

			if(!it->second)
			{
				restyle(el);
				continue;
			}

			el->parse_attributes();
			tag->save_presentational_hints();
			add_field_texts(this, el);
			mark_initialized(el);
			note_styled("shared", el, true);

			if(!share_subtree_styles(it->second, el))
			{
				restyle(el);
			}
		}

		m_layout_dirty = true;
	}
} // namespace yurba::html
