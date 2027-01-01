#include <chrono>
#include "document.h"
#include "element_animations.h"
#include "html_tag.h"
#include "render_item.h"
#include "types.h"
#include "stylesheet.h"
#include "document_internal.h"

namespace yurba::html
{
	double document::animation_time() const
	{
		using namespace std::chrono;
		if(m_time_frozen) return m_time_offset;
		return duration<double, std::milli>(steady_clock::now() - m_time_origin).count() + m_time_offset;
	}

	void document::add_animated(const std::shared_ptr<html_tag>& el)
	{
		if(el->m_animations && !el->m_animations->m_registered)
		{
			el->m_animations->m_registered = true;
			if(el->rare().m_still_animated)
				el->rare_w().m_still_animated = false;
			else
				m_animated.push_back(el);
		}
	}

	void document::add_scroll_animated(const std::shared_ptr<html_tag>& el)
	{
		for(const auto& w : m_scroll_animated)
		{
			if(w.lock() == el) return;
		}

		m_scroll_animated.push_back(el);
	}

	bool document::scrolled()
	{
		bool any = false;
		for(auto it = m_scroll_animated.begin(); it != m_scroll_animated.end();)
		{
			auto el = it->lock();
			if(!el || !el->m_animations || !el->m_animations->has_scroll_timelines())
			{
				it = m_scroll_animated.erase(it);
				continue;
			}

			add_animated(el);
			any = true;
			++it;
		}

		return any;
	}

	bool document::update_animations(const std::function<void(const position&)>& redraw_box)
	{
		return update_animations([&](const position& box, const std::vector<const element*>&) { redraw_box(box); });
	}

	void document::layer_roots_of(element* el, std::vector<const element*>& out) const
	{
		out.clear();
		for(auto ri = el ? el->painted_item() : nullptr; ri; ri = ri->parent())
		{
			const auto pos = ri->src_el()->css().get_position();
			if(pos == element_position_fixed || pos == element_position_sticky || ri->is_promoted())
			{
				out.push_back(ri->src_el().get());
			}
		}
	}

	bool document::update_animations(const std::function<void(const position& box, const std::vector<const element*>& layers)>& redraw_box)
	{
		double now = animation_time();
		bool layers_changed = false;

		// a frame can restyle, which starts transitions and adds their elements at the end
		bool active = false;
		for(size_t i = 0; i < m_animated.size();)
		{
			auto el = m_animated[i].lock();
			if(el && m_root_render && !el->get_render_item())
			{
				i++;
				continue;
			}

			std::vector<const element*> roots;
			bool roots_known = false;
			auto redraw = [&](const position& box)
			{
				if(!roots_known) layer_roots_of(el.get(), roots);
				roots_known = true;

				redraw_box(box, roots);
			};

			if(el && el->update_animations(now, redraw, layers_changed))
			{
				active = true;
				i++;
				continue;
			}

			if(el && el->m_animations) el->m_animations->m_registered = false;
			if(el && el->rare().m_still_animated) el->rare_w().m_still_animated = false;
			m_animated.erase(m_animated.begin() + i);
		}

		if(layers_changed)
		{
			m_paint_generation++;
			invalidate_all_positioned();
		}

		return active;
	}

	void document::note_vars_animated(html_tag& el)
	{
		m_vars_animated.push_back(std::static_pointer_cast<html_tag>(el.shared_from_this()));
	}

	void document::apply_animated_vars()
	{
		if(m_vars_animated.empty()) return;

		for(const auto& weak : std::exchange(m_vars_animated, {}))
		{
			const auto el = weak.lock();
			if(!el || !el->m_animations || !el->m_animations->m_custom_changed) continue;

			el->m_animations->m_custom_changed = false;
			std::set<std::string> names;
			for(const auto& [name, tokens] : el->animated_vars())
				names.insert(_s(name));

			if(!restyle_animated_vars(el, names)) refresh_style(el, true);
		}
	}

	void document::flush_script_animations()
	{
		const double now = animation_time();
		bool layers = false;
		for(size_t i = 0; i < m_animated.size(); i++)
		{
			auto el = m_animated[i].lock();
			if(!el || !el->m_animations || !el->m_animations->script_dirty()) continue;

			// the boxes it repaints, as a CSS animation's frame does; Google's AI mode animates while its answer
			// streams, and each frame repainted the whole view and its layers
			el->update_animations(now, [&](const position& box) { add_paint_box(box); }, layers);
		}

		if(layers)
		{
			m_paint_generation++;
			invalidate_all_positioned();
			mark_paint_all();
		}
	}

	// bounded in case the container never consumes the events
	void document::add_animation_event(animation_event&& ev)
	{
		const size_t max_events = 4096;
		if(m_animation_events.size() < max_events)
		{
			m_animation_events.push_back(std::move(ev));
		}
	}

	std::vector<animation_event> document::take_animation_events()
	{
		std::vector<animation_event> events;
		events.swap(m_animation_events);
		return events;
	}
} // namespace yurba::html
