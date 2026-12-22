#include "html.h"
#include "element_animations.h"
#include "html_tag.h"
#include "document.h"
#include "render_item.h"
#include "document_container.h"
#include <algorithm>

namespace yurba::html
{
	bool element_animations::has_scroll_timelines() const
	{
		for(const auto& anim : m_animations)
		{
			if(anim.def.scroll_driven()) return true;
		}

		return false;
	}

	namespace
	{
		bool is_scroll_container(const element* el)
		{
			int o = el->css().get_overflow();
			return o == overflow_auto || o == overflow_scroll || o == overflow_hidden;
		}

		// scroller nullptr means the viewport
		struct scroller_state
		{
				double pos = 0;
				double max = 0;
				double size = 0;
				double origin = 0;
		};

		bool scroller_of(const element* scroller, const document& doc, bool vertical, scroller_state& out)
		{
			if(!scroller)
			{
				position vp;
				doc.container()->get_viewport(vp);

				out.pos = vertical ? (double) vp.y : (double) vp.x;
				out.size = vertical ? (double) vp.height : (double) vp.width;

				double doc_size = vertical ? (double) doc.height() : (double) doc.width();
				out.max = std::max(0.0, doc_size - out.size);
				out.origin = 0;
				return true;
			}

			auto ri = const_cast<element*>(scroller)->get_render_item();
			if(!ri) return false;

			position p = ri->get_placement();
			const auto& pad = ri->get_paddings();
			out.size = vertical ? (double) (p.height + pad.height()) : (double) (p.width + pad.width());
			out.origin = vertical ? (double) (p.y - pad.top) : (double) (p.x - pad.left);

			if(const auto& sv = ri->get_scroll_view())
			{
				out.pos = vertical ? (double) sv->get_top() : (double) sv->get_left();
				out.max = vertical ? (double) sv->get_max_v_scroll() : (double) sv->get_max_h_scroll();
			}

			return true;
		}

		element::ptr nearest_scroller(const element* el)
		{
			for(auto p = el->parent(); p; p = p->parent())
			{
				if(p->is_root() || p->tag() == _body_) return nullptr;
				if(is_scroll_container(p.get())) return p;
			}

			return nullptr;
		}

		double edge_offset(const anim_range_edge& e, double from, double to)
		{
			if(e.offset.units() == css_units_percentage) return from + (to - from) * e.offset.val() / 100.0;
			return from + (double) e.offset.calc_percent(pixel_t((float) (to - from)));
		}

		// the timeline of an animation with a named one looked up, and what it runs on
		struct resolved_timeline
		{
				anim_timeline tl;
				const element* subject = nullptr;
				element::ptr scroller;
				bool root_scroller = false;
		};

		bool resolve_timeline(const html_tag* el, resolved_timeline& out)
		{
			anim_timeline& tl = out.tl;
			element::ptr& scroller = out.scroller;
			bool& root_scroller = out.root_scroller;

			if(tl.kind == anim_timeline::t_named)
			{
				bool found = false;
				for(element::ptr p = std::const_pointer_cast<element>(el->shared_from_this()); p && !found; p = p->parent())
				{
					if(p->css().get_scroll_timeline_name() == tl.name)
					{
						tl.kind = anim_timeline::t_scroll;
						tl.axis = p->css().get_scroll_timeline_axis();
						scroller = p;
						found = true;
						root_scroller = p->is_root() || p->tag() == _body_;
					}
					else if(p->css().get_view_timeline_name() == tl.name)
					{
						tl.kind = anim_timeline::t_view;
						tl.axis = p->css().get_view_timeline_axis();
						tl.inset_start = p->css().get_view_timeline_inset(0);
						tl.inset_end = p->css().get_view_timeline_inset(1);
						out.subject = p.get();
						scroller = nearest_scroller(p.get());
						root_scroller = !scroller;
						found = true;
					}
				}

				if(!found) return false;
			}
			else if(tl.kind == anim_timeline::t_scroll)
			{
				if(tl.scroller == anim_timeline::s_root)
					root_scroller = true;
				else if(tl.scroller == anim_timeline::s_self)
				{
					scroller = std::const_pointer_cast<element>(el->shared_from_this());
					root_scroller = el->is_root() || el->tag() == _body_;
				}
				else
				{
					scroller = nearest_scroller(el);
					root_scroller = !scroller;
				}
			}
			else
			{
				scroller = nearest_scroller(el);
				root_scroller = !scroller;
			}

			return true;
		}

		// where the progress is 0 and 1, in the scroller's content coordinates
		bool view_range(const resolved_timeline& at, const css_animation& def, const scroller_state& s, bool vertical, double& from,
		                double& to)
		{
			const anim_timeline& tl = at.tl;
			auto ri = const_cast<element*>(at.subject)->get_render_item();
			if(!ri) return false;

			position p = ri->get_placement();
			const auto& pad = ri->get_paddings();
			const auto& bdr = ri->get_borders();

			double start = vertical ? (double) (p.y - pad.top - bdr.top) : (double) (p.x - pad.left - bdr.left);
			double size = vertical ? (double) (p.height + pad.height() + bdr.height()) : (double) (p.width + pad.width() + bdr.width());

			// placement includes the scroll offset; convert to content coordinates
			double offset = start - s.origin + (at.root_scroller ? 0 : s.pos);
			double in0 = tl.inset_start.is_predefined() ? 0 : (double) tl.inset_start.calc_percent(pixel_t((float) s.size));
			double in1 = tl.inset_end.is_predefined() ? 0 : (double) tl.inset_end.calc_percent(pixel_t((float) s.size));
			double port = std::max(0.0, s.size - in0 - in1);

			const double cover0 = offset - (s.size - in1);
			const double cover1 = offset + size - in0;
			const double fit = std::min(size, port);

			auto range = [&](int name, double& a, double& b)
			{
				switch(name)
				{
				case anim_range_edge::r_contain:
					a = cover0 + fit;
					b = cover1 - fit;
					if(a > b) std::swap(a, b);
					break;

				case anim_range_edge::r_entry:
					a = cover0;
					b = cover0 + fit;
					break;

				case anim_range_edge::r_exit:
					a = cover1 - fit;
					b = cover1;
					break;

				case anim_range_edge::r_entry_crossing:
					a = cover0;
					b = cover0 + size;
					break;

				case anim_range_edge::r_exit_crossing:
					a = cover1 - size;
					b = cover1;
					break;

				default: // normal, cover
					a = cover0;
					b = cover1;
					break;
				}
			};

			double a0;
			double b0;
			double a1;
			double b1;
			range(def.range_start.name, a0, b0);
			range(def.range_end.name, a1, b1);

			from = edge_offset(def.range_start, a0, b0);
			to = edge_offset(def.range_end, a1, b1);

			return true;
		}
	} // namespace

	bool element_animations::scroll_progress(const html_tag* el, const css_animation& def, double& t)
	{
		auto doc = el->get_document();
		if(!doc) return false;

		resolved_timeline at;
		at.tl = def.timeline;
		at.subject = el;

		const anim_timeline& tl = at.tl;

		if(tl.kind == anim_timeline::t_none || !resolve_timeline(el, at)) return false;

		bool vertical = tl.vertical();
		scroller_state s;
		if(!scroller_of(at.root_scroller ? nullptr : at.scroller.get(), *doc, vertical, s)) return false;

		double from;
		double to;
		if(tl.kind == anim_timeline::t_scroll)
		{
			if(s.max <= 0) return false;

			from = 0;
			to = s.max;
			if(def.range_start.name == anim_range_edge::r_normal) from = edge_offset(def.range_start, 0, s.max);
			if(def.range_end.name == anim_range_edge::r_normal) to = edge_offset(def.range_end, 0, s.max);
		}
		else if(!view_range(at, def, s, vertical, from, to))
		{
			return false;
		}

		if(to - from <= 1e-6) return false;

		t = (s.pos - from) / (to - from);
		return true;
	}
} // namespace yurba::html
