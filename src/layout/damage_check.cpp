#include "render_item.h"
#include "document.h"
#include "element.h"
#include "types.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

#include "render_item_util.h"

namespace yurba::html
{
	static const char* check_path()
	{
		static const char* const p = getenv("YURBA_HTML_DAMAGE_CHECK");
		return p && *p ? p : nullptr;
	}

	static void write_check(const std::string& text)
	{
		if(FILE* f = fopen(check_path(), "ab"))
		{
			fwrite(text.data(), 1, text.size(), f);
			fclose(f);
		}
	}

	static std::string box_name(const render_item& ri)
	{
		const element* el = ri.src_el().get();
		const bool text = el->is_text();
		if(text && el->parent_ptr()) el = el->parent_ptr();

		std::string name = _s(el->tag());
		if(const char* id = el->get_attr("id")) name += "#" + std::string(id);
		if(const char* c = el->get_attr("class")) name += "." + std::string(c).substr(0, 60);
		return text ? "text in " + name : name;
	}

	static std::string area_text(const position& p)
	{
		char out[96];
		snprintf(out, sizeof(out), "%.2f,%.2f %.2fx%.2f", (float) p.x, (float) p.y, (float) p.width, (float) p.height);
		return out;
	}

	struct render_item::damage_check
	{
			struct record
			{
					render_item* box;
					damage_state before;
					bool dirty;
					bool inside;
					// after the whole walk
					damage_state whole;
					bool left; // a mark
			};

			std::vector<record> records;
			std::string text;
			int lines = 0;

			void collect(render_item& ri);
			void restore() const;
			void line(const std::string& what);
			void compare(const record& r, unsigned epoch);
			static bool same_kids(const damage_state& a, const damage_state& b);
	};

	void render_item::damage_check::collect(render_item& ri)
	{
		records.push_back({&ri, ri.damage_snapshot(), ri.m_dmg_dirty, ri.m_dmg_inside, {}, false});
		for(const auto& child : ri.m_children)
			collect(*child);
	}

	void render_item::damage_check::restore() const
	{
		for(const auto& r : records)
		{
			r.box->adopt_damage(r.before);
			r.box->m_dmg_restyled = r.before.restyled;
			r.box->m_dmg_dirty = r.dirty;
			r.box->m_dmg_inside = r.inside;
		}
	}

	void render_item::damage_check::line(const std::string& what)
	{
		if(++lines <= 40) text += "  " + what + "\n";
	}

	// one item for a line's text may stand for the pieces it was joined from
	bool render_item::damage_check::same_kids(const damage_state& a, const damage_state& b)
	{
		if(a.kids_known != b.kids_known || a.overlay_kids_known != b.overlay_kids_known) return false;

		auto by_element = [](const std::vector<dmg_kid>& kids)
		{
			std::map<const element*, dmg_kid> out;
			for(const auto& k : kids)
			{
				auto [it, added] = out.emplace(k.el, k);
				if(added) continue;

				if(k.tree.width > 0_px && k.tree.height > 0_px) unite(it->second.tree, k.tree);
				it->second.overlay = it->second.overlay || k.overlay;
			}

			return out;
		};

		const auto one = by_element(a.kids);
		const auto other = by_element(b.kids);
		if(one.size() != other.size()) return false;

		for(const auto& [el, k] : one)
		{
			const auto it = other.find(el);
			if(it == other.end()) return false;

			const dmg_kid& o = it->second;
			if(!(o.tree == k.tree) || o.in_fixed != k.in_fixed || o.overlay != k.overlay) return false;
		}

		return true;
	}

	void render_item::damage_check::compare(const record& r, unsigned epoch)
	{
		const damage_state now = r.box->damage_snapshot();
		const damage_state& whole = r.whole;
		const auto differs = [&](const std::string& what)
		{
			line(box_name(*r.box) + ": " + what);
		};

		if(r.box->damage_marked() != r.left) differs(r.left ? "mark left by the whole walk only" : "mark left");
		if((now.epoch == epoch) != (whole.epoch == epoch)) differs("known in one walk only");
		if(now.epoch != epoch || whole.epoch != epoch) return;

		if(!(now.self == whole.self)) differs("own area " + area_text(now.self) + ", whole walk " + area_text(whole.self));
		if(!(now.tree == whole.tree)) differs("with children " + area_text(now.tree) + ", whole walk " + area_text(whole.tree));
		if(now.in_fixed != whole.in_fixed || now.overlay != whole.overlay || now.hidden != whole.hidden)
			differs("fixed, overlay or hidden");
		if(now.children != whole.children) differs("list of children");
		if(now.paint_sig != whole.paint_sig) differs("paint signature");
		if(!same_kids(now, whole)) differs("areas of the children");
	}

	bool render_item::damage_check_on()
	{
		return check_path() != nullptr;
	}

	// YURBA_HTML_DAMAGE_CHECK=<file>: the walk of the marked boxes finds what a walk of all of them finds
	void render_item::check_damage(layout_damage& d)
	{
		damage_check check;
		check.collect(*this);

		std::vector<position> areas = *d.out;
		std::vector<const element*> layers;
		if(d.touched_layers) layers = *d.touched_layers;

		layout_damage whole = d;
		whole.whole = true;
		whole.out = &areas;
		whole.touched_layers = d.touched_layers ? &layers : nullptr;
		update_damage(whole, 0_px, 0_px, false, false, true);

		for(auto& r : check.records)
		{
			r.whole = r.box->damage_snapshot();
			r.left = r.box->damage_marked();
		}

		check.restore();
		update_damage(d, 0_px, 0_px, false, false, true);

		if(d.full != whole.full)
		{
			const layout_damage& one = d.full ? d : whole;
			std::string what = d.full ? "all repainted: " : "all repainted by the whole walk only: ";
			if(one.full_why) what += one.full_why;
			if(one.full_who) what += " " + box_name(*one.full_who);
			check.line(what);
		}
		else if(!d.full && !(*d.out == areas))
		{
			check.line(std::to_string(d.out->size()) + " areas, whole walk " + std::to_string(areas.size()));

			for(const auto& a : *d.out)
			{
				if(std::find(areas.begin(), areas.end(), a) == areas.end()) check.line("only here " + area_text(a));
			}

			for(const auto& a : areas)
			{
				if(std::find(d.out->begin(), d.out->end(), a) == d.out->end()) check.line("whole walk only " + area_text(a));
			}
		}

		if(d.touched_layers && *d.touched_layers != layers) check.line("layers touched");

		for(const auto& r : check.records)
			check.compare(r, d.epoch);

		// so that a file without differences shows that something was compared
		static std::atomic<unsigned> done{0};
		const unsigned n = ++done;
		if((n & (n - 1)) == 0) write_check("compared " + std::to_string(n) + "\n");

		if(check.lines) write_check("damage differs, " + std::to_string(check.lines) + " lines\n" + check.text);
	}
} // namespace yurba::html
