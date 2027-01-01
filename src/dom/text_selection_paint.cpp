#include "html.h"
#include "text_selection_internal.h"
#include "document_container.h"
#include "html_tag_internal.h"
#include "el_control.h"
#include <algorithm>
#include <functional>
#include <optional>

namespace yurba::html
{
	void document::fill_rect(uint_ptr hdc, pixel_t x, pixel_t y, const position& rc, const position* clip, web_color color)
	{
		if(rc.width <= 0_px || rc.height <= 0_px) return;
		if(clip && !rc.does_intersect(clip)) return;

		background_layer layer;
		layer.border_box = rc;
		layer.border_box.x += x;
		layer.border_box.y += y;
		layer.clip_box = layer.border_box;
		layer.origin_box = layer.border_box;

		m_container->draw_solid_fill(hdc, layer, color);
	}

	// Only vertical text: the rest paints its find matches and selection itself (el_text::draw).
	void document::draw_text_highlights(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip)
	{
		if(m_find_matches.empty() && m_selection.empty()) return;

		if(!m_selection.empty()) build_selection_paint();

		if(!m_find_vertical && !(m_sel_paint_vertical && !m_selection.empty())) return;

		std::vector<text_run> runs;
		collect_runs(m_root, runs);
		run_map index = make_run_map(runs);

		position::vector rects;
		for(size_t i = 0; i < m_find_matches.size() && m_find_vertical; i++)
		{
			vertical_highlight_rects(m_container, runs, index, m_find_matches[i], rects, clip);

			web_color color = (int) i == m_find_current ? web_color(0xFF, 0x96, 0x32, 0xA0) : web_color(0xFF, 0xF1, 0x76, 0x90);
			for(const auto& rc : rects)
				fill_rect(hdc, x, y, rc, clip, color);
		}

		if(!m_selection.empty() && m_sel_paint_vertical)
		{
			vertical_highlight_rects(m_container, runs, index, m_selection, rects, clip);

			web_color back;
			web_color text;
			selection_colors(m_selection.start_el ? m_selection.start_el->parent() : nullptr, back, text);
			back.alpha = std::min<int>(back.alpha, 0x66);

			for(const auto& rc : rects)
				fill_rect(hdc, x, y, rc, clip, back);
		}
	}

	bool document::selected_bytes(const element* el, size_t& start, size_t& end)
	{
		if(!el || m_selection.empty() || !m_root) return false;

		build_selection_paint();

		auto it = m_sel_paint.find(el);
		if(it == m_sel_paint.end()) return false;

		start = it->second.first;
		end = it->second.second;
		return true;
	}

	void document::build_selection_paint()
	{
		if(m_selection.empty() || !m_root) return;

		if(m_sel_paint_version != m_selection_version || m_sel_paint_root != m_root.get())
		{
			m_sel_paint_version = m_selection_version;
			m_sel_paint_root = m_root.get();
			m_sel_paint_vertical = false;

			m_sel_paint.clear();

			// document order from the end met first to the other; form controls draw their own selection and
			// user-select: none text has none painted, but an end may be inside them
			const element* a = m_selection.start_el.get();
			const element* b = m_selection.end_el.get();
			enum class place
			{
				before,
				inside,
				past
			};
			place at = place::before;
			const element* last_text = nullptr; // the last text wholly inside

			std::function<void(const element::ptr&, bool)> walk = [&](const element::ptr& node, bool paint)
			{
				if(at == place::past) return;

				const element* e = node.get();
				if(node->is_text())
				{
					if(e == a || e == b)
					{
						if(a == b)
						{
							if(paint)
								m_sel_paint[e] = {std::min(m_selection.start, m_selection.end),
								                  std::max(m_selection.start, m_selection.end)};

							at = place::past;
							return;
						}

						const size_t off = e == a ? m_selection.start : m_selection.end;
						if(at == place::before)
						{
							if(paint) m_sel_paint[e] = {off, SIZE_MAX};
							at = place::inside;
						}
						else
						{
							if(paint && off) m_sel_paint[e] = {0, off};
							at = place::past;
						}
					}
					else if(at == place::inside && paint)
					{
						m_sel_paint[e] = {0, SIZE_MAX};
						if(!node->is_white_space()) last_text = e;
					}

					return;
				}

				if(node->is_comment()) return;

				const bool control = dynamic_cast<el_control*>(node.get()) != nullptr;

				// a text field wholly inside shows its text selected, as in Chrome
				if(control && at == place::inside && paint && static_cast<el_control*>(node.get())->is_text_field())
					m_sel_paint[e] = {0, SIZE_MAX};

				if(paint && (control || node->css().get_user_select() == user_select_none)) paint = false;

				// an end in an element is a child index (Selection.selectAllChildren, Range.selectNode)
				auto boundary = [&](size_t index)
				{
					const bool at_a = e == a && m_selection.start == index;
					const bool at_b = e == b && m_selection.end == index;
					if(!at_a && !at_b) return;

					if(at == place::before)
					{
						at = at_a && at_b ? place::past : place::inside;
						return;
					}

					at = place::past;

					// ended where no text follows in the element: nothing after the last text is selected, so
					// its line end isn't (Chrome's selectAllChildren)
					std::function<bool(const element::ptr&)> has_text = [&](const element::ptr& n)
					{
						if(n->is_text()) return !n->is_space() && !n->is_white_space();
						if(n->is_comment() || n->css().get_display() == display_none) return false;

						for(const auto& c : n->children())
						{
							if(has_text(c)) return true;
						}

						return false;
					};

					bool follows = false;
					size_t k = 0;
					for(const auto& c : node->children())
					{
						if(k++ >= index && has_text(c))
						{
							follows = true;
							break;
						}
					}

					if(!follows && last_text)
					{
						std::string t;
						last_text->get_text(t);
						m_sel_paint[last_text].second = t.size();
					}
				};

				size_t index = 0;
				for(const auto& child : node->children())
				{
					boundary(index++);
					if(at == place::past) return;

					if(at == place::inside && paint && child->is_replaced() && !child->is_text()) m_sel_paint[child.get()] = {0, SIZE_MAX};

					walk(child, paint);
				}

				boundary(index);
			};

			walk(m_root, true);

			// an end outside the document: nothing is painted
			if(at != place::past) m_sel_paint.clear();

			for(const auto& [node, bytes] : m_sel_paint)
			{
				auto p = node->is_text() ? node->parent() : nullptr;
				if(p && p->css().vertical_direction() != 0)
				{
					m_sel_paint_vertical = true;
					break;
				}
			}
		}
	}

	void document::selection_colors(const element::ptr& el, web_color& background, web_color& text) const
	{
		// Chrome's on Windows, measured: #3367D1 under white text, #C8C8C8 under #323232 in an unfocused window
		const bool active = m_container->view_active();
		background = active ? web_color(0x33, 0x67, 0xD1) : web_color(0xC8, 0xC8, 0xC8);
		text = active ? web_color(0xFF, 0xFF, 0xFF) : web_color(0x32, 0x32, 0x32);

		if(!el || pseudo_element_selectors(selection_name()).empty()) return;

		// An author ::selection: the nearest element it matches, from the text's own up (the parent's as Chrome's
		// highlight inheritance gives it for the common `p::selection`). Kept per element while the rules, the
		// selection and the content stay.
		const uint64_t key = (static_cast<uint64_t>(m_styles.version()) << 40) ^ (static_cast<uint64_t>(m_selection_version) << 20) ^
		                     static_cast<uint64_t>(content_generation()) ^ (active ? 1ull << 63 : 0);

		if(key != m_selection_styles_key)
		{
			m_selection_styles.clear();
			m_selection_styles_key = key;
		}

		for(auto e = el; e; e = e->parent())
		{
			auto it = m_selection_styles.find(e.get());
			if(it == m_selection_styles.end())
			{
				std::optional<std::pair<web_color, web_color>> found;
				if(auto tag = std::dynamic_pointer_cast<html_tag>(e))
				{
					web_color b;
					web_color t;
					if(tag->selection_style(b, t)) found = std::make_pair(b, t);
				}

				it = m_selection_styles.emplace(e.get(), found).first;
			}

			if(it->second)
			{
				background = it->second->first;
				text = it->second->second;
				return;
			}
		}
	}
} // namespace yurba::html
