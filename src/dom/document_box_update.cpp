#include "document.h"
#include "html_tag.h"
#include "render_block.h"
#include "render_block_context.h"
#include "render_flex.h"
#include "render_grid.h"
#include "render_item.h"
#include "types.h"
#include "document_internal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <typeinfo>
#include <utility>

namespace yurba::html
{
	void document::drop_renders(const std::shared_ptr<render_item>& ri)
	{
		ri->before_rebuild();

		for(const auto& child : std::as_const(*ri).children())
			drop_renders(child);
	}

	namespace
	{
		// a new child of box, out of the flow and placed without the flow's help
		bool placed_alone(const render_item& box, const std::shared_ptr<render_item>& child, const element::ptr& el)
		{
			const auto& style = el->css();
			if(child->src_el() != el || !is_one_of(style.get_position(), element_position_absolute, element_position_fixed)) return false;
			if(typeid(box) == typeid(render_item_flex)) return true;

			// between blocks the flow says where a box without insets goes
			auto is_auto = [](const css_length& inset)
			{
				return inset.is_predefined();
			};

			const auto& insets = style.get_offsets();
			return !(is_auto(insets.left) && is_auto(insets.right)) && !(is_auto(insets.top) && is_auto(insets.bottom));
		}
	} // namespace

	bool document::update_block_children(const element::ptr& owner)
	{
		const auto tag = owner->as_html_tag();
		if(!tag || owner->is_replaced() || owner->tag() == _button_ || dynamic_cast<el_control*>(tag)) return false;

		const auto& rare = tag->rare();
		if(!rare.m_first_letter_rules.empty() || !rare.m_first_line_rules.empty() || !rare.m_first_line_parts.empty()) return false;

		if(render_block_of(owner) != owner) return false;

		const auto ri = owner->m_renders.front().lock();
		if(!ri || ri->m_made_display != owner->css().get_display()) return false;

		const render_item& box = *ri;
		const bool items = typeid(box) == typeid(render_item_flex) || typeid(box) == typeid(render_item_grid);
		if(!items && typeid(box) != typeid(render_item_block_context)) return false;

		for(const auto& child : box.children())
		{
			if(child->src_el()->is_anonymous() || child->src_el()->is_text()) return false;
		}

		std::vector<element::ptr> kids;
		if(!owner->block_level_children(items, kids)) return false;

		// with no block in the flow the box is an inline context
		auto in_flow_block = [](const element::ptr& el)
		{
			return el->is_block_box() && !el->is_float() &&
			       !is_one_of(el->css().get_position(), element_position_absolute, element_position_fixed);
		};

		if(!items && std::none_of(kids.begin(), kids.end(), in_flow_block)) return false;

		std::vector<std::shared_ptr<render_item>> boxes(kids.size());
		for(size_t i = 0; i < kids.size(); i++)
		{
			const auto& el = kids[i];
			el->prune_renders();
			if(el->m_renders.size() != 1) continue;

			auto old = el->m_renders.front().lock();
			if(!old || old->parent() != ri || old->m_made_display != el->css().get_display()) continue;

			old->m_reused = true;
			boxes[i] = std::move(old);
		}

		// only boxes out of the flow came or went, and the others are in the same order
		bool same_flow = typeid(box) != typeid(render_item_grid);
		bool changed = false;
		std::vector<const render_item*> kept;

		// the old boxes go before the new ones are made, which then take their places in the heap
		auto& list = ri->children();
		for(auto it = list.begin(); it != list.end();)
		{
			const auto& old = *it;
			if(old->m_reused)
			{
				kept.push_back(old.get());
				++it;
				continue;
			}

			changed = true;
			same_flow = same_flow && old->m_out_of_flow;
			keep_scrolls(old);
			old->parent(nullptr); // the last layout's lines may hold it still
			it = list.erase(it);
		}

		m_reusable_renders.clear();
		m_tabular_elements.clear();

		std::vector<size_t> fresh;
		for(size_t i = 0; i < kids.size(); i++)
		{
			if(boxes[i]) continue;

			boxes[i] = kids[i]->create_render_item(ri);
			if(boxes[i]) fresh.push_back(i);
		}

		fix_tables_layout();
		m_tabular_elements.clear();

		for(size_t i : fresh)
		{
			// init() can change the box's type
			boxes[i] = boxes[i]->init();
			boxes[i]->parent(ri);
			restore_scrolls(boxes[i]);

			changed = true;
			same_flow = same_flow && placed_alone(box, boxes[i], kids[i]);
		}

		list.clear();
		size_t next_kept = 0;
		for(const auto& child : boxes)
		{
			if(!child) continue;

			if(child->m_reused)
			{
				same_flow = same_flow && next_kept < kept.size() && kept[next_kept] == child.get();
				next_kept++;
				render_item_block::renumber(child);
			}

			child->m_reused = false;
			list.push_back(child);
		}

		if(changed && same_flow)
		{
			for(size_t i : fresh)
				boxes[i]->defer_static_render(0_px, 0_px, {});

			ri->out_of_flow_changed();
		}
		else
		{
			ri->mark_layout_dirty();
		}

		ri->invalidate_ink();
		return true;
	}

	namespace
	{
		// the words of a text are one entry: joined into lines or not, they are the same boxes
		void outline(const render_item& ri, int depth, std::string& out)
		{
			const element* el = ri.src_el().get();

			char buf[160];
			snprintf(buf, sizeof(buf), "%*s%s <%s> %p\n", depth * 2, "", typeid(ri).name(), _s(el->tag()).c_str(),
			         el->is_anonymous() ? nullptr : (const void*) el);
			out += buf;

			const element* text = nullptr;
			for(const auto& child : ri.children())
			{
				const element* e = child->src_el().get();
				if(e->is_text() && e == text) continue;

				text = e->is_text() ? e : nullptr;
				outline(*child, depth + 1, out);
			}
		}
	} // namespace

	void document::check_block_children(const element::ptr& owner)
	{
		static FILE* f = fopen(getenv("YURBA_HTML_BOX_CHECK"), "a");
		const auto ri = owner->get_render_item();
		if(!f || !ri) return;

		// making boxes adds them to their elements, and splits the text of ::first-letter and ::first-line anew
		std::vector<std::pair<element::ptr, std::vector<std::weak_ptr<render_item>>>> renders;
		bool splits_text = false;

		std::function<void(const element::ptr&)> note = [&](const element::ptr& el)
		{
			renders.emplace_back(el, el->m_renders);
			if(auto tag = el->as_html_tag())
				splits_text = splits_text || !tag->rare().m_first_letter_rules.empty() || !tag->rare().m_first_line_rules.empty();

			for(const auto& child : el->children())
				note(child);
		};

		note(owner);
		if(splits_text) return;

		m_tabular_elements.clear();
		auto fresh = owner->create_render_item(ri->parent());
		fix_tables_layout();
		m_tabular_elements.clear();
		if(fresh) fresh = fresh->init();

		std::string kept;
		std::string anew;
		outline(*ri, 0, kept);
		if(fresh) outline(*fresh, 0, anew);

		fresh.reset();
		for(auto& [el, was] : renders)
			el->m_renders = std::move(was);

		static size_t checked = 0;
		static size_t differ = 0;
		checked++;

		if(kept != anew)
		{
			differ++;
			fprintf(f, "DIFFERS\nkept\n%sanew\n%s", kept.c_str(), anew.c_str());
		}

		fprintf(f, "checked %zu, differ %zu\n", checked, differ);
		fflush(f);
	}
} // namespace yurba::html
