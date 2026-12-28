#include <atomic>
#include <chrono>
#include "html.h"
#include "document.h"
#include "document_container.h"
#include "element_animations.h"
#include "html_tag.h"
#include "render_inline_context.h"
#include "render_item.h"
#include "stylesheet.h"
#include "types.h"
#include "document_internal.h"
#include "layout_check.h"
#include "painted_renders.h"

namespace yurba::html
{
	bool document::paints_canvas(const element::ptr& el) const
	{
		if(!el || el->is_text()) return false;
		if(el->tag() == _html_) return true;

		auto parent = el->parent();
		return el->tag() == _body_ && parent && parent->tag() == _html_;
	}

	void document::repaint_element(const element::ptr& el)
	{
		if(!m_finalized || !el) return;

		if(paints_canvas(el)) mark_paint_all();

		el->invalidate_paint();
		for_painted_renders(el.get(),
		                    [&](const std::shared_ptr<render_item>& ri)
		                    {
								ri->get_rendering_boxes(
									[&](const position& box)
									{
										if(m_paint_boxes.size() < 512)
											m_paint_boxes.push_back(box);
										else
											mark_paint_all();
									});
								return true;
							});
	}

	void document::media_attached(const element::ptr& el)
	{
		for(const auto& w : m_players)
		{
			if(w.lock() == el) return;
		}

		m_players.push_back(el);
	}

	std::vector<element::ptr> document::media_elements()
	{
		std::vector<element::ptr> out;
		std::erase_if(m_players,
		              [&](const std::weak_ptr<element>& w)
		              {
						  auto el = w.lock();
						  if(el) out.push_back(el);
						  return !el;
					  });

		return out;
	}

	bool document::take_paint_boxes(std::vector<position>& boxes)
	{
		flush_paint_styles();

		bool all = m_paint_all;
		boxes.swap(m_paint_boxes);
		m_paint_boxes.clear();
		m_paint_all = false;
		return all;
	}

	bool document::take_layout_damage(std::vector<position>& boxes, std::vector<const element*>* layer_roots)
	{
		bool ok = !m_layout_damage_full && !m_layout_damage_unknown;

		if(m_layout_damage_unknown && !m_layout_damage_full)
		{
			// the full ones are logged in collect_layout_damage
			static FILE* full_log = []
			{
				const char* p = getenv("YURBA_HTML_DAMAGE_FULL_LOG");
				return p ? fopen(p, "a") : nullptr;
			}();
			if(full_log)
			{
				fprintf(full_log, "%ld unknown damage (a change without its boxes)\n", (long) clock());
				fflush(full_log);
			}
		}

		boxes.swap(m_layout_damage);
		m_layout_damage.clear();

		if(layer_roots)
		{
			layer_roots->swap(m_layout_damage_roots);
			std::sort(layer_roots->begin(), layer_roots->end());
			layer_roots->erase(std::unique(layer_roots->begin(), layer_roots->end()), layer_roots->end());
		}

		m_layout_damage_roots.clear();
		m_layout_damage_full = false;
		m_layout_damage_unknown = false;
		return ok;
	}

	// 0 new render tree, 1 new width, 2 unbounded box, 3 fixed boxes only
	static std::atomic<uint64_t> s_damage_full[4];

	void document::take_damage_full_stats(uint64_t out[4])
	{
		for(int i = 0; i < 4; i++)
			out[i] = s_damage_full[i].exchange(0);
	}

	void document::collect_layout_damage(pixel_t width)
	{
		if(!m_root_render) return;

		if(m_dmg_root.lock() != m_root_render || width != m_dmg_width)
		{
			s_damage_full[m_dmg_root.lock() != m_root_render ? 0 : 1]++;

			// everything is repainted. A new render tree at the same width is walked only to record the boxes, so
			// the next layout compares against them instead of finding every box new and repainting everything
			// again. During a resize every layout has a new width, so the walk waits for the next one, which repaints
			// everything too: only then are the places known that boxes leave
			const bool same_width = width == m_dmg_width;
			if(same_width)
				m_dmg_root = m_root_render;
			else
				m_dmg_root.reset();
			m_dmg_width = width;
			m_dmg_epoch++;
			m_layout_damage.clear();
			m_layout_damage_roots.clear();
			m_layout_damage_full = true;
			m_layout_damage_why = same_width ? "new render tree" : "new width";

			static FILE* full_log = []
			{
				const char* p = getenv("YURBA_HTML_DAMAGE_FULL_LOG");
				return p ? fopen(p, "a") : nullptr;
			}();
			if(full_log)
			{
				fprintf(full_log, "%ld %s now: document %p width %.1f\n", (long) clock(), m_layout_damage_why, (void*) this, (float) width);
				fflush(full_log);
			}

			if(!same_width) return;

			std::vector<position> unused;
			layout_damage rec;
			rec.out = &unused;
			rec.epoch = m_dmg_epoch;
			rec.full = true;
			m_container->get_viewport(rec.viewport);

			m_root_render->update_damage(rec, 0_px, 0_px, false, false, false);
			return;
		}

		layout_damage d;
		d.out = &m_layout_damage;
		d.touched_layers = &m_layout_damage_roots;
		d.epoch = m_dmg_epoch;
		d.full = m_layout_damage_full;
		m_container->get_viewport(d.viewport);

		if(render_item::damage_check_on())
			m_root_render->check_damage(d);
		else
			m_root_render->update_damage(d, 0_px, 0_px, false, false, true);

		if(d.full)
		{
			static FILE* full_log = []
			{
				const char* p = getenv("YURBA_HTML_DAMAGE_FULL_LOG");
				return p ? fopen(p, "a") : nullptr;
			}();
			if(full_log)
			{
				std::string who;
				if(d.full_who && d.full_who->src_el())
				{
					const auto& el = d.full_who->src_el();
					who = _s(el->tag());
					if(const char* id = el->get_attr("id")) who += "#" + std::string(id);
					if(const char* c = el->get_attr("class")) who += "." + std::string(c).substr(0, 60);
					if(auto p = el->parent())
						who += " in " + std::string(_s(p->tag())) +
						       (p->get_attr("id") ? std::string("#") + p->get_attr("id") : std::string()) +
						       (p->get_attr("class") ? "." + std::string(p->get_attr("class")).substr(0, 40) : std::string());
				}

				// without a reason: not taken since an earlier full one, layout ran again before a paint
				if(d.full_why)
					fprintf(full_log, "%ld %s: %s\n", (long) clock(), d.full_why, who.c_str());
				else
					fprintf(full_log, "%ld still full, %s\n", (long) clock(), m_layout_damage_why);

				fflush(full_log);
			}

			if(d.full_why) m_layout_damage_why = d.full_why;
			s_damage_full[2]++;
			m_layout_damage.clear();
			m_layout_damage_roots.clear();
			m_layout_damage_full = true;
		}
	}

	// YURBA_HTML_EXTENT_CHECK: the kept lists are the ones a whole walk finds
	void document::check_positioned_lists()
	{
		static FILE* check = []
		{
			const char* p = getenv("YURBA_HTML_EXTENT_CHECK");
			return p && *p ? fopen(p, "a") : nullptr;
		}();
		if(!check) return;

		const uint64_t kept = m_root_render->positioned_lists_signature();
		render_item::positioned_lists before;
		render_item::positioned_lists after;
		m_root_render->positioned_lists_dump(before);
		const bool has = m_root_render->fetch_positioned(true);

		if(kept != m_root_render->positioned_lists_signature() || has != m_has_positioned)
		{
			m_root_render->positioned_lists_dump(after);
			fprintf(check, "positioned lists kept differ from a walk\n");
			for(const auto& [ri, l] : before)
				if(!after.contains(ri) || after[ri] != l) fprintf(check, "  kept  %s\n", render_item::positioned_list_text(ri, l).c_str());
			for(const auto& [ri, l] : after)
				if(!before.contains(ri) || before[ri] != l)
					fprintf(check, "  walk  %s\n", render_item::positioned_list_text(ri, l).c_str());

			fflush(check);
		}

		m_has_positioned = has;
	}

	bool document::fetch_positioned_cached(bool force)
	{
		if(!m_root_render) return false;

		// refetch only on such changes; refetching on any style change walked the render tree per inline write
		const uint64_t token = m_positioned_changes * 0x9e3779b97f4a7c15ull ^ render_item::created();
		if(force || m_positioned_token != token)
		{
			m_has_positioned = m_root_render->fetch_positioned(m_positioned_all);
			m_positioned_all = false;
			m_positioned_token = token;
			m_positioned_seen = m_positioned_changes;
		}

		check_positioned_lists();
		return m_has_positioned;
	}

	void document::update_lists_for_hit()
	{
		if(!m_root_render || needs_layout()) return;

		const uint64_t token = m_positioned_changes * 0x9e3779b97f4a7c15ull ^ render_item::created();
		if(m_positioned_token == token) return;

		const uint64_t key = token ^ (static_cast<uint64_t>(z_generation()) * 0xff51afd7ed558ccdull);
		if(m_hit_lists_key == key) return;

		// the next layout still makes its own, and places the boxes in them
		m_root_render->fetch_positioned(m_positioned_all);
		m_hit_lists_key = key;
	}

	void document::paint_changed()
	{
		m_paint_generation++;
		invalidate_content();
		invalidate_all_positioned();
	}

	void document::note_container_element(const element* el)
	{
		auto& w = m_container_elements[el];
		if(!w.expired()) return;

		if(auto p = el->weak_from_this().lock())
			w = std::const_pointer_cast<element>(p);
		else
			m_container_elements.erase(el);
	}

	// a before b in tree order; both in the same tree
	static bool tree_before(const element* a, const element* b)
	{
		std::vector<const element*> pa;
		std::vector<const element*> pb;
		for(auto e = a; e; e = e->parent_ptr())
			pa.push_back(e);

		for(auto e = b; e; e = e->parent_ptr())
			pb.push_back(e);

		size_t i = pa.size();
		size_t j = pb.size();
		while(i > 0 && j > 0 && pa[i - 1] == pb[j - 1])
		{
			i--;
			j--;
		}

		if(i == 0) return j > 0; // a is an ancestor of b
		if(j == 0) return false;

		// pa[i] is the nearest common ancestor; pa[i - 1] and pb[j - 1] are its children
		for(const auto& c : pa[i]->children())
		{
			if(c.get() == pa[i - 1]) return true;
			if(c.get() == pb[j - 1]) return false;
		}

		return false;
	}

	void document::frame_elements(std::vector<element::ptr>& out)
	{
		out.clear();
		if(!m_root) return;

		std::erase_if(m_frame_elements, [](const std::weak_ptr<element>& w) { return w.expired(); });

		for(const auto& w : m_frame_elements)
		{
			auto el = w.lock();
			const element* top = el.get();
			while(top->parent_ptr())
				top = top->parent_ptr();

			if(top == m_root.get()) out.push_back(el);
		}

		if(out.size() > 1)
			std::sort(out.begin(), out.end(), [](const element::ptr& a, const element::ptr& b) { return tree_before(a.get(), b.get()); });
	}

	static bool update_container_size(const element::ptr& el, std::vector<element::ptr>* list)
	{
		bool changed = false;
		{
			auto ri = el->get_render_item();
			if(ri)
			{
				size sz;
				sz.width = ri->pos().width;
				sz.height = ri->pos().height;

				// an inline-size container answers width queries only: Google's AI answer grows in height while it
				// streams, and each frame restyled the container's whole subtree
				const bool by_height = el->css().get_container_type() == container_type_size;
				if(!el->container_sized() || el->container_size().width != sz.width ||
				   (by_height && el->container_size().height != sz.height))
				{
					el->set_container_size(true, sz);
					changed = true;
					if(list) list->push_back(el);
				}
				else if(el->container_size().height != sz.height)
				{
					el->set_container_size(true, sz);
				}
			}
			else if(el->container_sized())
			{
				el->set_container_size(false);
				changed = true;
				if(list) list->push_back(el);
			}
		}

		return changed;
	}

	bool document::update_container_sizes(std::vector<element::ptr>* changed)
	{
		if(!m_root) return false;

		bool any = false;
		for(auto it = m_container_elements.begin(); it != m_container_elements.end();)
		{
			auto el = it->second.lock();
			if(!el || el.get() != it->first)
			{
				it = m_container_elements.erase(it);
				continue;
			}

			if(el->css().get_container_type() == container_type_normal)
			{
				// no longer a container: its descendants go back to the queries of an outer one
				if(el->container_sized())
				{
					el->set_container_size(false);
					any = true;
					if(changed) changed->push_back(el);
				}

				it = m_container_elements.erase(it);
				continue;
			}

			++it;

			// only the ones in the tree; a removed one keeps its entry, since it may come back
			const element* top = el.get();
			while(top->parent_ptr())
				top = top->parent_ptr();

			if(top == m_root.get()) any = update_container_size(el, changed) || any;
		}

		return any;
	}

	// YURBA_HTML_TREECHECK=file logs render items of removed elements
	static void check_render_tree(const std::shared_ptr<render_item>& ri, const element* root, FILE* out)
	{
		const auto& el = ri->src_el();
		if(el && el.get() != root && !el->is_anonymous())
		{
			bool in_tree = false;
			if(auto par = el->parent())
			{
				for(const auto& child : par->children())
				{
					if(child == el) in_tree = true;
				}
			}

			if(!in_tree)
			{
				auto holder = ri->parent();
				std::string text;
				if(el->is_text()) el->get_text(text);
				fprintf(out, "DETACHED %s .%s parent=%s holder=%s reason=%s [%s]\n", el->get_tagName(), el->get_attr("class", ""),
				        el->parent() ? el->parent()->get_tagName() : "-",
				        holder && holder->src_el() ? holder->src_el()->get_tagName() : "-", g_last_restyle ? g_last_restyle : "?",
				        text.substr(0, 20).c_str());
				fflush(out);
			}
		}

		for(const auto& child : ri->children())
			check_render_tree(child, root, out);
	}

	namespace
	{
		// YURBA_HTML_LAYOUTLOG: where a pass of 2 ms or more went
		struct pass_times
		{
				using clock = std::chrono::steady_clock;

				const bool log = render_item::layout_log_on();
				clock::time_point start = log ? clock::now() : clock::time_point();
				clock::time_point styled;
				clock::time_point tree;
				clock::time_point laid;
				clock::time_point fetched;
				clock::time_point placed;

				void stamp(clock::time_point& t) const
				{
					if(log) t = clock::now();
				}

				void report(unsigned pass) const
				{
					if(!log || laid == clock::time_point()) return;

					auto ms = [](clock::time_point a, clock::time_point b)
					{
						return std::chrono::duration<double, std::milli>(b - a).count();
					};

					const auto end = clock::now();
					if(ms(start, end) >= 2)
					{
						char buf[256];
						snprintf(buf, sizeof(buf),
						         "pass %d %.1f ms: restyle %.1f, tree %.1f, layout %.1f, positioned %.1f (found in %.1f; %d boxes, "
						         "%d solved, %d subtrees kept), size %.1f",
						         pass, ms(start, end), ms(start, styled), ms(styled, tree), ms(tree, laid), ms(laid, placed),
						         ms(laid, fetched), render_item::s_place_stats[0], render_item::s_place_stats[1],
						         render_item::s_place_stats[2], ms(placed, end));
						log_rebuild(buf, nullptr);
					}
				}
		};
	} // namespace

	// container sizes come from layout; restyle and relayout until they settle
	void document::settle_container_sizes(pixel_t max_width, pixel_t& ret)
	{
		std::vector<element::ptr> changed;
		for(int pass = 0; pass < 3 && (m_container_queries || m_container_units) && m_finalized && update_container_sizes(&changed); pass++)
		{
			static const bool full = getenv("YURBA_HTML_CQ_FULL") != nullptr;
			if(full || !m_root_render)
			{
				restyle_all();
			}
			else
			{
				// query rules and container units only affect the containers' subtrees: restyle the outermost changed
				// containers, not the whole document
				std::unordered_set<const element*> set;
				for(const auto& c : changed)
					set.insert(c.get());

				for(const auto& c : changed)
				{
					bool nested = false;
					for(auto p = c->parent_ptr(); p && !nested; p = p->parent_ptr())
						nested = set.contains(p);

					if(!nested && c->initialized())
					{
						style_source_scope src("container");
						restyle_container_rules(c);
					}
				}
			}

			changed.clear();
			ret = render_pass(max_width, render_all);
		}
	}

	// only layout knows where ::first-line ends; rebuild if it moved
	void document::settle_first_lines(pixel_t max_width, pixel_t& ret)
	{
		for(int pass = 0; pass < 3 && !m_first_line_owners.empty() && m_root_render; pass++)
		{
			bool rebuilt = false;
			for(auto it = m_first_line_owners.begin(); it != m_first_line_owners.end();)
			{
				auto el = it->lock();
				if(!el)
				{
					it = m_first_line_owners.erase(it);
					continue;
				}

				auto tag = std::dynamic_pointer_cast<html_tag>(el);
				if(tag && tag->has_first_line_rules() && tag->first_line_outdated())
				{
					children_changed(el);

					std::vector<element::ptr> blocks;
					tag->first_line_blocks(blocks);
					for(const auto& b : blocks)
						children_changed(b);

					rebuilt = true;
				}

				++it;
			}

			if(!rebuilt) break;

			ret = render_pass(max_width, render_all);
		}
	}

	// YURBA_HTML_JOIN_TEXT=now: at every layout, for tests
	static bool join_at_once()
	{
		static const bool now = []
		{
			const char* v = getenv("YURBA_HTML_JOIN_TEXT");
			return v && !strcmp(v, "now");
		}();
		return now;
	}

	pixel_t document::render(pixel_t max_width, render_type rt)
	{
		pixel_t old_top = 0_px;
		std::shared_ptr<element> anchor = rt == render_all && m_size.height > 0_px ? select_scroll_anchor(old_top) : nullptr;

		pixel_t ret = render_pass(max_width, rt);
		check_focus();

		// YURBA_HTML_NO_SHEET_REPAIR=1: no repair, to see a loss as it is (and that the repair test fails without it)
		static const bool no_repair = getenv("YURBA_HTML_NO_SHEET_REPAIR") != nullptr;
		if(m_sheets_touched && m_styles_parsed && !no_repair)
		{
			m_sheets_touched = false;
			std::string lost = repair_sheets();
			if(!lost.empty() && container()) container()->on_sheets_repaired(lost);
		}

		// YURBA_HTML_LAYOUT_BENCH=<n>: repeat the first full layout n times from scratch (caches dropped) and print the
		// best time
		static int layout_bench = getenv("YURBA_HTML_LAYOUT_BENCH") ? atoi(getenv("YURBA_HTML_LAYOUT_BENCH")) : 0;
		if(layout_bench > 0 && rt == render_all && m_finalized && m_root_render)
		{
			const int runs = layout_bench;
			layout_bench = 0;
			double best = 1e9;

			for(int i = 0; i < runs; i++)
			{
				invalidate_layout();
				auto t0 = std::chrono::steady_clock::now();
				ret = render_pass(max_width, rt);
				best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
			}

			fprintf(stderr, "layout bench: %d passes, best %.1f ms\n", runs, best);
		}

		static FILE* tree_log = getenv("YURBA_HTML_TREECHECK") ? fopen(getenv("YURBA_HTML_TREECHECK"), "a") : nullptr;
		if(tree_log && m_root_render) check_render_tree(m_root_render, m_root.get(), tree_log);

		if(rt == render_all)
		{
			settle_container_sizes(max_width, ret);
			settle_first_lines(max_width, ret);
			check_restyled(max_width, ret);
		}

		// an auto scrollbar widens content-sized boxes; measure once more
		if(rt == render_all && !m_sb_shown.empty())
		{
			for(const auto& w : m_sb_shown)
			{
				if(auto ri = w.lock()) ri->mark_scrollbar_shown();
			}

			m_sb_shown.clear();
			ret = render_pass(max_width, render_all);
			m_sb_shown.clear();
		}

		// a box placed against an anchor depends on the pass before
		if(rt == render_all && layout_check::on() && m_anchored.empty())
		{
			const auto kept = layout_check::take(m_root_render);
			invalidate_layout();
			ret = render_pass(max_width, render_all);
			m_sb_shown.clear();
			layout_check::compare(kept, layout_check::take(m_root_render));
		}

		if(rt == render_all && !m_list_scrolls.empty()) scroll_lists();

		if(anchor)
		{
			pixel_t delta = anchor_top(anchor) - old_top;
			if(std::fabs((float) delta) >= 0.5f && std::fabs((float) delta) < 1e8f) m_anchor_adjustment += delta;
		}

		if(rt == render_all)
			collect_layout_damage(max_width);
		else
		{
			m_layout_damage_full = true;
			m_layout_damage_why = "fixed boxes pass";
			s_damage_full[3]++;
		}

		// after the damage check, which compares the pieces' boxes; a few ms at most, now and then
		if(rt == render_all && !m_text_join_queue.empty() && (join_at_once() || join_clock_ms() - m_join_checked_ms >= 500))
		{
			m_join_checked_ms = join_clock_ms();

			// Joined text drops its other pieces without making boxes, so the positioned lists kept since the last
			// walk could still hold them (a full check found pdf.js's page count three times) and draw them.
			const size_t queued = m_text_join_queue.size();
			join_settled_text(1000, 3);
			if(m_text_join_queue.size() != queued) fetch_positioned_cached(true);
		}

		return ret;
	}

	uint32_t document::join_clock_ms()
	{
		using namespace std::chrono;
		return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
	}

	bool document::join_settled_text(int settle_ms, double budget_ms)
	{
		if(m_text_join_queue.empty()) return false;

		if(join_at_once())
		{
			settle_ms = -1;
			budget_ms = 1e9;
		}

		const auto start = std::chrono::steady_clock::now();
		const uint32_t now = join_clock_ms();
		size_t keep = 0;
		size_t i = 0;

		for(; i < m_text_join_queue.size(); i++)
		{
			auto ri = m_text_join_queue[i].lock();
			auto* ic = dynamic_cast<render_item_inline_context*>(ri.get());
			if(!ic) continue;

			if(settle_ms >= 0 && now - ic->laid_out_ms() < std::max(uint32_t(settle_ms), ic->settle_ms()))
			{
				m_text_join_queue[keep++] = m_text_join_queue[i];
				continue;
			}

			ic->join_text();
			if((i & 15) == 15 && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() >= budget_ms)
			{
				i++;
				break;
			}
		}

		for(; i < m_text_join_queue.size(); i++)
			m_text_join_queue[keep++] = m_text_join_queue[i];

		m_text_join_queue.resize(keep);
		return keep > 0;
	}

	pixel_t document::render_pass(pixel_t max_width, render_type rt)
	{
		m_layout_pass++;
		pixel_t ret = 0_px;
		if(!m_root) return ret;

		pass_times times;
		if(times.log) std::fill(std::begin(render_item::s_place_stats), std::end(render_item::s_place_stats), 0);

		flush_restyles();
		times.stamp(times.styled);

		bool tree_updated = false;
		bool tree_rebuilt = false;
		if(!m_finalized || m_restyle_all || m_tree_dirty || !m_new_selectors.empty() || !m_new_keyframes.empty() ||
		   !m_new_font_families.empty() || !m_pending_children.empty() || !m_pseudo_owners.empty() || m_check_sheets || m_counters_dirty)
		{
			tree_rebuilt = !m_finalized || m_tree_dirty;
			update_tree();
			rt = render_all;
			tree_updated = true;
		}

		if(!m_restyled_svgs.empty())
		{
			refresh_restyled_svgs([this](const position& box) { add_paint_box(box); });
			rt = render_all;
		}

		times.stamp(times.tree);

		m_layout_dirty = false;
		m_rendered = true;
		m_last_width = max_width;
		invalidate_content();

		if(m_root && m_root_render)
		{
			position viewport;
			m_container->get_viewport(viewport);

			containing_block_context cb_context;
			cb_context.width = max_width;
			cb_context.width.type = containing_block_context::cbc_value_type_absolute;
			cb_context.height = viewport.height;
			cb_context.height.type = containing_block_context::cbc_value_type_absolute;

			const uint64_t positioned_token = m_positioned_changes * 0x9e3779b97f4a7c15ull ^ render_item::created();

			// A box placed against an anchor that comes after it in the tree reads where the anchor was, and the next
			// pass places it again (anchor-scroll-chained-003): a document with anchored boxes keeps no pass.
			std::erase_if(m_anchored, [](const std::weak_ptr<element>& w) { return w.expired(); });
			const bool same_pass = rt == render_all && !tree_updated && m_pass_key.valid && m_anchored.empty() &&
			                       !m_root_render->is_layout_dirty() && m_pass_key.width == max_width && m_pass_key.vw == viewport.width &&
			                       m_pass_key.vh == viewport.height && m_pass_key.generation == m_layout_generation &&
			                       m_positioned_token == positioned_token;
			if(same_pass)
			{
				// nothing to lay out: the boxes, placements and document size stay; only scroll extents are measured
				ret = m_pass_key.ret;
				if(times.log) log_rebuild("pass kept", nullptr);
				for(const auto& w : m_scroll_extents)
				{
					if(auto ri = w.lock()) ri->update_scroll_extent();
				}
			}
			else if(rt == render_fixed_only)
			{
				fetch_positioned_cached(false);

				clear_fixed_boxes();
				m_root_render->render_positioned(rt);
			}
			else
			{
				ret = m_root_render->render(0_px, 0_px, cb_context, nullptr).natural_width;
				times.stamp(times.laid);

				// A tree update that changes boxes says so (children_changed, a rebuilt block, new items): the positioned
				// lists are walked again for those, and for a whole new tree. YouTube updates its tree on most passes.
				const bool has_positioned = fetch_positioned_cached(tree_rebuilt);
				times.stamp(times.fetched);
				if(has_positioned)
				{
					clear_fixed_boxes();
					m_root_render->render_positioned(rt);
				}

				times.stamp(times.placed);

				m_size.width = 0;
				m_size.height = 0;
				m_root_render->calc_document_size(m_size);
			}

			m_scroll_extents.clear();
			if(!same_pass)
			{
				m_pass_key.valid = rt == render_all;
				m_pass_key.width = max_width;
				m_pass_key.vw = viewport.width;
				m_pass_key.vh = viewport.height;
				m_pass_key.generation = m_layout_generation;
				m_pass_key.ret = ret;
			}
		}

		times.report(m_layout_pass);
		return ret;
	}

	void document::note_backdrop(const void* key, const position& box)
	{
		position doc_box = box;
		doc_box.x -= m_draw_x;
		doc_box.y -= m_draw_y;
		m_backdrop_boxes[key] = doc_box;
	}

	void document::expand_to_backdrops(position& rc) const
	{
		if(m_backdrop_boxes.empty()) return;

		// The edges are kept apart from the rectangle: its right and bottom come out of a sum, and with large coordinates
		// they never reach the box's.
		position all = rc;
		pixel_t left = rc.left();
		pixel_t top = rc.top();
		pixel_t right = rc.right();
		pixel_t bottom = rc.bottom();

		// A box reached by the grown rectangle grows it again.
		for(bool grown = true; grown;)
		{
			grown = false;
			for(const auto& [key, box] : m_backdrop_boxes)
			{
				if(!all.does_intersect(&box)) continue;
				if(box.left() >= left && box.top() >= top && box.right() <= right && box.bottom() <= bottom) continue;

				left = std::min(left, box.left());
				top = std::min(top, box.top());
				right = std::max(right, box.right());
				bottom = std::max(bottom, box.bottom());
				all = position(left, top, right - left, bottom - top);
				grown = true;
			}
		}

		rc = all;
	}

	void document::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip)
	{
		m_draw_x = x;
		m_draw_y = y;
		m_drawn = true;

		if(m_root && m_root_render)
		{
			if(m_draw_mode == draw_overlay)
			{
				m_root_render->draw_stacking_context(hdc, x, y, clip, true);
				return;
			}

			m_root->draw(hdc, x, y, clip, m_root_render);
			m_root_render->draw_stacking_context(hdc, x, y, clip, true);

			if(!m_text_mask_mode)
			{
				draw_text_highlights(hdc, x, y, clip);
				if(m_focused) draw_focus(hdc, x, y, clip);
			}
		}
	}

	void document::push_drawn_clip(const position& box, const border_radiuses& radius, bool keep)
	{
		m_container->set_clip(box, radius);
		m_drawn_clips.push_back({box, radius, keep});
	}

	void document::pop_drawn_clip()
	{
		m_container->del_clip();
		if(!m_drawn_clips.empty()) m_drawn_clips.pop_back();
	}

	std::vector<document::drawn_clip> document::escape_drawn_clips(int max)
	{
		std::vector<drawn_clip> out;
		while((int) out.size() < max && m_drawn_clips.size() > m_drawn_clip_base && !m_drawn_clips.back().keep)
		{
			out.insert(out.begin(), m_drawn_clips.back());
			pop_drawn_clip();
		}

		return out;
	}

	void document::restore_drawn_clips(const std::vector<drawn_clip>& clips)
	{
		for(const auto& c : clips)
			push_drawn_clip(c.box, c.radius, c.keep);
	}

	void document::scroll_boxes(std::vector<scroll_box>& out)
	{
		out.clear();
		if(!m_root_render) return;

		std::vector<std::pair<position, bool>> found;

		// the root and <body> scroll the viewport, not themselves
		m_root_render->collect_scroll_boxes(found, false);
		for(const auto& f : found)
			out.push_back({f.first, f.second});
	}

	// includes scrollbars, minus always-present ones
	float document::viewport_unit_width() const
	{
		float w = m_media.width.value();
		if(m_media.scrollbar_width > 0_px && m_root)
		{
			int o = viewport_overflow();
			bool stable = m_root->css().get_scrollbar_gutter() != scrollbar_gutter_auto;
			if(o == overflow_scroll || stable) w -= m_media.scrollbar_width.value();
		}

		return w;
	}

	float document::viewport_unit_height() const
	{
		float h = m_media.height.value();
		if(m_media.scrollbar_height > 0_px && m_root && viewport_overflow() == overflow_scroll) h -= m_media.scrollbar_height.value();
		return h;
	}

	scrollbar_style document::viewport_scrollbars() const
	{
		auto styled = [](const element::ptr& el, scrollbar_style& out)
		{
			auto tag = std::dynamic_pointer_cast<html_tag>(el);
			if(!tag) return false;

			out = tag->scrollbars();

			// the host draws solid colors only, so an image-only thumb falls back to grey
			if(out.custom && tag->scrollbar_thumb_images() && out.thumb.alpha == 0)
			{
				out.thumb = out.thumb_hover = out.thumb_active = web_color(0x80, 0x80, 0x80, 0xa0);
			}

			return true;
		};

		scrollbar_style ret;
		if(!m_root) return ret;

		for(const auto& ch : m_root->children())
		{
			if(ch->tag() == _body_ && styled(ch, ret) && ret.custom) return ret;
		}

		styled(m_root, ret);
		return ret;
	}

	int document::viewport_overflow() const
	{
		if(!m_root) return overflow_visible;

		int v = m_root->css().get_viewport_overflow();
		if(v != overflow_visible && v >= 0) return v;

		for(const auto& ch : m_root->children())
		{
			if(ch->tag() == _body_)
			{
				int b = ch->css().get_viewport_overflow();
				if(b >= 0) return b;
			}
		}

		return overflow_visible;
	}

	// the root's value unless visible on both axes, else <body>'s
	static int viewport_overflow_axis(const element::ptr& root, bool x)
	{
		if(!root) return overflow_visible;

		const css_properties& rc = root->css();
		if(rc.get_viewport_overflow() != overflow_visible && rc.get_viewport_overflow() >= 0)
		{
			return x ? rc.get_viewport_overflow_x() : rc.get_viewport_overflow_y();
		}

		for(const auto& ch : root->children())
		{
			if(ch->tag() == _body_)
			{
				if(ch->css().get_viewport_overflow() >= 0)
				{
					return x ? ch->css().get_viewport_overflow_x() : ch->css().get_viewport_overflow_y();
				}
			}
		}

		return overflow_visible;
	}

	int document::viewport_overflow_x() const
	{
		return viewport_overflow_axis(m_root, true);
	}

	int document::viewport_overflow_y() const
	{
		return viewport_overflow_axis(m_root, false);
	}
} // namespace yurba::html
