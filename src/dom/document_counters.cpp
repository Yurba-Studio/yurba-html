#include <algorithm>
#include <climits>
#include <cstdint>
#include <vector>

#include "document.h"
#include "el_before_after.h"
#include "html_tag.h"

namespace yurba::html
{
	namespace
	{
		int add_clamped(int a, int b)
		{
			return (int) std::clamp((int64_t) a + b, (int64_t) INT_MIN, (int64_t) INT_MAX);
		}

		struct counter_walk
		{
				// the outer counters first; the depths never decrease
				std::vector<counter_scope> scopes;
				// the elements whose ::before or ::after shows another text
				std::vector<element::ptr> hosts;

				void reset(string_id name, int depth, int value);
				void increment(string_id name, int depth, int step);
				void visit(const element::ptr& el, int depth);
		};

		// A counter reaches the element, what is inside it and its next siblings: a sibling that resets the counter
		// starts it again, a deeper element nests a new one.
		void counter_walk::reset(string_id name, int depth, int value)
		{
			for(auto it = scopes.rbegin(); it != scopes.rend() && it->depth == depth; ++it)
			{
				if(it->name != name) continue;

				it->value = value;
				return;
			}

			scopes.push_back({name, depth, value});
		}

		void counter_walk::increment(string_id name, int depth, int step)
		{
			auto it = std::find_if(scopes.rbegin(), scopes.rend(), [&](const counter_scope& s) { return s.name == name; });
			if(it != scopes.rend())
				it->value = add_clamped(it->value, step);
			else
				scopes.push_back({name, depth, step});
		}

		void counter_walk::visit(const element::ptr& el, int depth)
		{
			auto tag = el->as_html_tag();
			if(!tag || tag->css().get_display() == display_none) return;

			const uint64_t declared = tag->counter_declarations();
			tag->set_counter_sig(declared);

			if(declared)
			{
				const auto& resets = tag->cascaded_property(_counter_reset_);
				if(resets.is<string_vector>())
				{
					element::parse_counter_tokens(resets.get<string_vector>(), 0,
					                              [&](string_id name, int value) { reset(name, depth, value); });
				}

				const auto& steps = tag->cascaded_property(_counter_increment_);
				if(steps.is<string_vector>())
				{
					element::parse_counter_tokens(steps.get<string_vector>(), 1,
					                              [&](string_id name, int step) { increment(name, depth, step); });
				}
			}

			if(tag->tag() == __tag_before_ || tag->tag() == __tag_after_)
			{
				auto pseudo = dynamic_cast<el_before_after_base*>(tag);
				if(pseudo && pseudo->fill_counters(scopes) && el->parent()) hosts.push_back(el->parent());
			}

			for(const auto& child : el->children())
				visit(child, depth + 1);

			while(!scopes.empty() && scopes.back().depth > depth)
				scopes.pop_back();
		}
	} // namespace

	void document::update_counters()
	{
		if(!m_counters_dirty || !m_root) return;

		m_counters_dirty = false;

		counter_walk walk;
		walk.visit(m_root, 0);

		for(const auto& host : walk.hosts)
			children_changed(host);
	}
} // namespace yurba::html
