#include "html.h"
#include "css_selector.h"
#include "css_parser.h"
#include "document.h"

namespace yurba::html
{
	static selector_specificity specificity_of(const css_selector& selector);

	static selector_specificity max_specificity(const css_selector::vector& list)
	{
		selector_specificity ret;
		for(const auto& sel : list)
		{
			selector_specificity s = specificity_of(*sel);
			if(s > ret) ret = s;
		}

		return ret;
	}

	// iterative so long chains don't recurse
	static selector_specificity specificity_of(const css_selector& selector)
	{
		selector_specificity ret;
		for(css_compound_ref sel = selector.chain(); sel; sel = sel.left())
		{
			const css_element_selector compound = sel.right();
			if(compound.m_tag != star_id)
			{
				ret.d = selector_specificity::clamp16(ret.d + 1);
			}

			for(const auto& attr : compound.m_attrs)
			{
				switch(attr.type)
				{
				case select_id:
					ret.b = selector_specificity::clamp16(ret.b + 1);
					break;

				case select_pseudo_element:
					ret.d = selector_specificity::clamp16(ret.d + 1);
					ret += max_specificity(attr.selector_list()); // ::slotted(x)
					break;

				case select_pseudo_class:
					if(attr.name == _where_) break;
					if(attr.name == _is_ || attr.name == _not_ || attr.name == _has_)
					{
						ret += max_specificity(attr.selector_list());
						break;
					}

					if(attr.name == _nth_child_ || attr.name == _nth_last_child_ || !attr.selector_list().empty())
					{
						ret += max_specificity(attr.selector_list());
					}

					ret.c = selector_specificity::clamp16(ret.c + 1);
					break;

				default:
					ret.c = selector_specificity::clamp16(ret.c + 1);
				}
			}
		}

		return ret;
	}

	void css_selector::calc_specificity()
	{
		m_specificity = specificity_of(*this);
	}

	void rule_declarations::init(const rule_source* text, document_container* container, int rank)
	{
		m_text = text;
		m_container = container;
		m_rank.store(rank, std::memory_order_relaxed);

		static const bool eager = getenv("YURBA_HTML_EAGER_DECLARATIONS") != nullptr;
		if(eager) parse();
	}

	// One of a few locks, by the object's address. Recursive: a declaration's parse may ask for another rule's
	// declarations, which may share the lock.
	static std::recursive_mutex& declarations_lock(const void* of)
	{
		static std::recursive_mutex locks[64];
		return locks[(reinterpret_cast<uintptr_t>(of) >> 6) & 63];
	}

	// the packed text was made from the parsed tokens with reparse_repr, so it parses to the same declarations
	static void parse_declarations(style& to, const rule_source& text, document_container* container)
	{
		// one at a time, so a declaration can't run into the next
		for(const auto& d : text.declarations())
		{
			std::string decl = d.name + ':' + d.value;
			if(d.important) decl += " !important";
			to.add(decl, text.url(), container);
		}
	}

	// The same page opened again, or its frames, parse the same rules: this thread's last ones by text, address and rank.
	// A style copy shares its declarations until one of the two changes.
	static style parsed_declarations(const rule_source& text, document_container* container, int rank)
	{
		static const bool off = getenv("YURBA_HTML_NO_PARSED_RULES") != nullptr;
		constexpr size_t most = 512;

		style made;
		made.set_cascade_rank(rank);

		const size_t start = text.packed.find('\0');
		if(start == std::string::npos) return made;

		// image-set() is chosen by the screen
		if(off || text.packed.find("image-set", start) != std::string::npos)
		{
			parse_declarations(made, text, container);
			return made;
		}

		std::string key = std::to_string(rank);
		key.append(text.packed, start);
		key += text.url();

		thread_local std::unordered_map<std::string, style> known;
		if(auto it = known.find(key); it != known.end()) return it->second;

		parse_declarations(made, text, container);
		if(known.size() >= most) known.clear();
		known.emplace(std::move(key), made);
		return made;
	}

	void rule_declarations::parse() const
	{
		std::lock_guard<std::recursive_mutex> lock(declarations_lock(this));
		if(m_parsed.load(std::memory_order_relaxed)) return;

		const int rank = m_rank.load(std::memory_order_relaxed);
		if(m_text)
		{
			m_style = std::make_shared<style>(parsed_declarations(*m_text, m_container, rank));
		}
		else
		{
			m_style = std::make_shared<style>();
			m_style->set_cascade_rank(rank);
		}

		m_parsed.store(true, std::memory_order_release);
	}

	void rule_declarations::restamp(int rank)
	{
		std::lock_guard<std::recursive_mutex> lock(declarations_lock(this));
		m_rank.store(rank, std::memory_order_relaxed);
		if(m_parsed.load(std::memory_order_relaxed) && m_style->cascade_rank() != rank) m_style->restamp_cascade(rank);
	}

	css_selector_body* css_selector_body::allocate(size_t compounds, size_t attrs)
	{
		void* mem = ::operator new(attrs_offset(compounds) + attrs * sizeof(css_attribute_selector));
		auto* body = new(mem) css_selector_body;
		body->m_count = static_cast<uint16_t>(compounds);
		return body;
	}

	void css_selector_body::destroy(const css_selector_body* b)
	{
		auto* body = const_cast<css_selector_body*>(b);
		auto* items = body->attrs_w();
		for(uint16_t i = 0; i < body->m_attr_count; i++)
			items[i].~css_attribute_selector();

		body->~css_selector_body();
		::operator delete(body);
	}

	css_selector_body::ptr css_selector_body::make(std::vector<css_compound_builder>& compounds)
	{
		size_t attrs = 0;
		for(const auto& c : compounds)
			attrs += c.m_attrs.size();

		if(compounds.empty() || compounds.size() > 0xFFFF || attrs > 0xFFFF) return ptr();

		css_selector_body* body = allocate(compounds.size(), attrs);
		compound* out = body->compounds_w();
		css_combinator* combs = body->combinators_w();
		css_attribute_selector* items = body->attrs_w();
		uint16_t next = 0;

		for(size_t i = 0; i < compounds.size(); i++)
		{
			auto& c = compounds[i];
			out[i] = {c.m_prefix, c.m_tag, next, static_cast<uint16_t>(c.m_attrs.size())};
			combs[i] = c.m_combinator;
			for(auto& a : c.m_attrs)
			{
				new(items + next) css_attribute_selector(std::move(a));
				next++;
				body->m_attr_count = next;
			}
		}

		return ptr(body);
	}

	css_selector_body::ptr css_selector_body::without_rightmost_attr(size_t i) const
	{
		std::vector<css_compound_builder> compounds(m_count);
		for(size_t k = 0; k < m_count; k++)
		{
			const css_element_selector c = compound_at(k);
			compounds[k].m_prefix = c.m_prefix;
			compounds[k].m_tag = c.m_tag;
			compounds[k].m_combinator = combinator_at(k);
			for(size_t a = 0; a < c.m_attrs.size(); a++)
			{
				if(k != 0 || a != i) compounds[k].m_attrs.push_back(c.m_attrs[a]);
			}
		}

		return make(compounds);
	}

	const css_selector_body& css_selector_body::empty()
	{
		static const ptr none = []
		{
			std::vector<css_compound_builder> one(1);
			return make(one);
		}();

		return *none.get();
	}

	void css_selector::add_media_to_doc(document* doc) const
	{
		if(media_query() && doc)
		{
			doc->add_media_list(media_query());
		}
	}
} // namespace yurba::html
