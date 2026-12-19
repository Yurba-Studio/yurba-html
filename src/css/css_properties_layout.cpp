#include "html.h"
#include "css_properties.h"
#include "document.h"
#include "html_tag.h"
#include "document_container.h"
#include "css_properties_internal.h"

namespace yurba::html
{
	namespace
	{
		// Writes a group's field only when the value differs: a write copies a shared group (style_group::w), and
		// share_groups drops the copy again when it ends up the same. compute_flex wrote justify-items and justify-self
		// of every element, so each restyle made and freed a ~250-byte grid group per element (on Reddit the busiest
		// allocation of that size, and with the freed ones between live render items, half-empty heap pages).
		template<class T, class V, class X>
		void set_group(style_group<T>& group, V T::* member, X&& value)
		{
			if(style_same(group.get().*member, static_cast<const V&>(value))) return;
			group.w().*member = std::forward<X>(value);
		}
	} // namespace

	void css_properties::compute_flex_container(const html_tag* el, const document::ptr& doc, bool is_grid)
	{
		// on any element, since getComputedStyle reports them there too
		m_flex_direction =
			static_cast<flex_direction>(el->get_property<int>(_flex_direction_, false, flex_direction_row, offset(m_flex_direction)));
		m_flex_wrap = static_cast<flex_wrap>(el->get_property<int>(_flex_wrap_, false, flex_wrap_nowrap, offset(m_flex_wrap)));

		int justify_content =
			el->get_property<int>(_justify_content_, false, is_grid ? flex_justify_content_normal : flex_justify_content_flex_start,
		                          offset(m_flex_justify_content));
		m_justify_content_safe = (justify_content & content_position_safe) != 0;
		m_flex_justify_content = static_cast<flex_justify_content>(justify_content & ~content_position_safe);

		m_flex_align_items =
			static_cast<flex_align_items>(el->get_property<int>(_align_items_, false, flex_align_items_normal, offset(m_flex_align_items)));
		int align_content = el->get_property<int>(_align_content_, false, flex_align_content_stretch, offset(m_flex_align_content));
		m_align_content_safe = (align_content & content_position_safe) != 0;
		m_flex_align_content = static_cast<flex_align_content>(align_content & ~content_position_safe);

		if(m_display == display_flex || m_display == display_inline_flex || is_grid)
		{
			// -webkit-box-direction/pack/align replace flex-*, justify-content and align-items
			if(m_legacy_box)
			{
				int dir = el->get_property<int>(__webkit_box_direction_, true, 0, goffset(text, m_box_direction));
				int pack = el->get_property<int>(__webkit_box_pack_, false, 0, offset(m_box_pack));
				int align = el->get_property<int>(__webkit_box_align_, false, 0, offset(m_box_align));
				g_text().m_box_direction = dir;
				m_box_pack = pack;
				m_box_align = align;

				m_flex_direction = dir == 1 ? flex_direction_row_reverse : flex_direction_row;
				m_flex_wrap = flex_wrap_nowrap;

				static const flex_justify_content packs[] = {flex_justify_content_flex_start, flex_justify_content_flex_end,
				                                             flex_justify_content_center, flex_justify_content_space_between};
				static const flex_align_items aligns[] = {flex_align_items_stretch, flex_align_items_flex_start, flex_align_items_flex_end,
				                                          flex_align_items_center, flex_align_items_baseline};
				m_flex_justify_content = packs[std::clamp(pack, 0, 3)];
				m_flex_align_items = aligns[std::clamp(align, 0, 4)];
			}

			m_row_gap = el->get_property<css_length>(_row_gap_, false, css_length::predef_value(0), offset(m_row_gap));
			m_column_gap = el->get_property<css_length>(_column_gap_, false, css_length::predef_value(0), offset(m_column_gap));

			// a subgrid with normal gaps takes its parent's
			m_row_gap_normal = m_row_gap.is_predefined();
			m_column_gap_normal = m_column_gap.is_predefined();
			if(m_row_gap.is_predefined()) m_row_gap = 0;
			if(m_column_gap.is_predefined()) m_column_gap = 0;
			doc->cvt_units(m_row_gap, g_text().m_font_metrics, 0_px);
			doc->cvt_units(m_column_gap, g_text().m_font_metrics, 0_px);
		}
	}

	void css_properties::compute_grid_container(const html_tag* el)
	{
		static const css_token_vector empty;
		set_group(m_grid, &style_grid::m_grid_template_columns,
		          el->get_property<css_token_vector>(_grid_template_columns_, false, empty, goffset(grid, m_grid_template_columns)));
		set_group(m_grid, &style_grid::m_grid_template_rows,
		          el->get_property<css_token_vector>(_grid_template_rows_, false, empty, goffset(grid, m_grid_template_rows)));
		set_group(m_grid, &style_grid::m_grid_template_areas,
		          el->get_property<css_token_vector>(_grid_template_areas_, false, empty, goffset(grid, m_grid_template_areas)));

		// inherit from a non-grid parent takes its declared value, since its computed one isn't kept
		auto declared_inherit = [&](string_id id, css_token_vector style_grid::* member)
		{
			if(!(m_grid.get().*member).empty() || !el->cascaded_property(id).is<inherit>()) return;

			for(auto p = el->parent(); p; p = p->parent())
			{
				auto tag = dynamic_cast<const html_tag*>(p.get());
				if(!tag) break;

				const auto& d = tag->cascaded_property(id);
				if(d.is<css_token_vector>())
				{
					set_group(m_grid, member, d.get<css_token_vector>());
					break;
				}
				if(!d.is<inherit>()) break;
			}
		};

		declared_inherit(_grid_template_columns_, &style_grid::m_grid_template_columns);
		declared_inherit(_grid_template_rows_, &style_grid::m_grid_template_rows);
		declared_inherit(_grid_template_areas_, &style_grid::m_grid_template_areas);

		set_group(m_grid, &style_grid::m_grid_auto_columns,
		          el->get_property<css_token_vector>(_grid_auto_columns_, false, empty, goffset(grid, m_grid_auto_columns)));
		set_group(m_grid, &style_grid::m_grid_auto_rows,
		          el->get_property<css_token_vector>(_grid_auto_rows_, false, empty, goffset(grid, m_grid_auto_rows)));
		set_group(m_grid, &style_grid::m_grid_auto_flow,
		          el->get_property<int>(_grid_auto_flow_, false, grid_auto_flow_row, goffset(grid, m_grid_auto_flow)));
	}

	void css_properties::compute_flex(const html_tag* el, const document::ptr& doc)
	{
		bool is_grid = m_display == display_grid || m_display == display_inline_grid;

		compute_flex_container(el, doc, is_grid);
		if(is_grid) compute_grid_container(el);

		// block containers also use this to align block-level children
		set_group(m_grid, &style_grid::m_justify_items,
		          static_cast<flex_align_items>(
					  el->get_property<int>(_justify_items_, false, flex_align_items_normal, goffset(grid, m_justify_items))));
		set_group(m_grid, &style_grid::m_justify_self,
		          static_cast<flex_align_items>(
					  el->get_property<int>(_justify_self_, false, flex_align_items_auto, goffset(grid, m_justify_self))));
		m_flex_align_self =
			static_cast<flex_align_items>(el->get_property<int>(_align_self_, false, flex_align_items_auto, offset(m_flex_align_self)));

		auto parent = el->parent();
		while(parent && parent->css().m_display == display_contents)
			parent = parent->parent();
		bool parent_is_grid = parent && (parent->css().m_display == display_grid || parent->css().m_display == display_inline_grid);
		if(parent_is_grid)
		{
			static const css_token_vector empty;
			set_group(m_grid, &style_grid::m_grid_row_start,
			          el->get_property<css_token_vector>(_grid_row_start_, false, empty, goffset(grid, m_grid_row_start)));
			set_group(m_grid, &style_grid::m_grid_row_end,
			          el->get_property<css_token_vector>(_grid_row_end_, false, empty, goffset(grid, m_grid_row_end)));
			set_group(m_grid, &style_grid::m_grid_column_start,
			          el->get_property<css_token_vector>(_grid_column_start_, false, empty, goffset(grid, m_grid_column_start)));
			set_group(m_grid, &style_grid::m_grid_column_end,
			          el->get_property<css_token_vector>(_grid_column_end_, false, empty, goffset(grid, m_grid_column_end)));
		}

		m_flex_grow = el->get_property<float>(_flex_grow_, false, 0, offset(m_flex_grow));
		m_flex_shrink = el->get_property<float>(_flex_shrink_, false, 1, offset(m_flex_shrink));
		m_flex_basis = el->get_property<css_length>(_flex_basis_, false, css_length::predef_value(flex_basis_auto), offset(m_flex_basis));
		if(!m_flex_basis.is_predefined() && m_flex_basis.units() == css_units_none && pixel_t(m_flex_basis.val()) != 0_px)
		{
			m_flex_basis.predef(flex_basis_auto);
		}

		doc->cvt_units(m_flex_basis, g_text().m_font_metrics, 0_px);

		if(parent && (parent->css().m_display == display_flex || parent->css().m_display == display_inline_flex || parent_is_grid))
		{
			// -webkit-box-flex sets both grow and shrink
			if(parent->css().m_legacy_box && !parent_is_grid)
			{
				m_flex_grow = el->get_property<float>(__webkit_box_flex_, false, 0.0f, offset(m_flex_grow));
				m_flex_shrink = m_flex_grow;
				m_flex_basis = css_length::predef_value(flex_basis_auto);
				m_order = el->get_property<int>(__webkit_box_ordinal_group_, false, 1, offset(m_order));
			}

			if(m_display == display_inline || m_display == display_inline_block)
			{
				m_display = display_block;
			}
			else if(m_display == display_inline_table)
			{
				m_display = display_table;
			}
			else if(m_display == display_inline_flex)
			{
				m_display = display_flex;
			}
			else if(m_display == display_inline_grid)
			{
				m_display = display_grid;
			}
		}
	}

	void css_properties::compute_anchor(const html_tag* el)
	{
		static const css_token_vector none;
		static const string_id ids[] = {_anchor_name_, _position_anchor_, _position_area_, _position_visibility_};
		for(int i = 0; i < 4; i++)
		{
			g_rare().m_anchor_tokens[i] =
				el->get_property<css_token_vector>(ids[i], false, none, goffset(rare, m_anchor_tokens) + i * sizeof(css_token_vector));
		}

		g_rare().m_position_visibility = position_visibility_anchors_visible;
		if(!g_rare().m_anchor_tokens[3].empty())
		{
			g_rare().m_position_visibility = 0;
			for(const auto& t : g_rare().m_anchor_tokens[3])
			{
				if(t.type != IDENT) continue;
				if(t.ident() == "anchor-valid" || t.ident() == "anchors-valid")
					g_rare().m_position_visibility |= position_visibility_anchors_valid;
				else if(t.ident() == "anchor-visible" || t.ident() == "anchors-visible")
					g_rare().m_position_visibility |= position_visibility_anchors_visible;
				else if(t.ident() == "no-overflow")
					g_rare().m_position_visibility |= position_visibility_no_overflow;
			}
		}

		g_rare().m_anchor_names.clear();
		for(const auto& t : g_rare().m_anchor_tokens[0])
		{
			if(t.type == IDENT && t.name().starts_with("--")) g_rare().m_anchor_names.push_back(t.name());
		}

		g_rare().m_position_anchor.clear();
		if(g_rare().m_anchor_tokens[1].size() == 1 && g_rare().m_anchor_tokens[1][0].name().starts_with("--"))
		{
			g_rare().m_position_anchor = g_rare().m_anchor_tokens[1][0].name();
		}

		compute_position_area();
	}

	static bool position_area_keyword(const std::string& k, int& axis, int& v)
	{
		static const struct
		{
				const char* name;
				int axis;
				int v;
		} table[] = {
			{"left", 0, 1},         {"right", 0, 3},      {"span-left", 0, 4},         {"span-right", 0, 5},
			{"x-start", 0, 1},      {"x-end", 0, 3},      {"span-x-start", 0, 4},      {"span-x-end", 0, 5},
			{"inline-start", 0, 1}, {"inline-end", 0, 3}, {"span-inline-start", 0, 4}, {"span-inline-end", 0, 5},
			{"top", 1, 1},          {"bottom", 1, 3},     {"span-top", 1, 4},          {"span-bottom", 1, 5},
			{"y-start", 1, 1},      {"y-end", 1, 3},      {"span-y-start", 1, 4},      {"span-y-end", 1, 5},
			{"block-start", 1, 1},  {"block-end", 1, 3},  {"span-block-start", 1, 4},  {"span-block-end", 1, 5},
			{"center", -1, 2},      {"span-all", -1, 6},
		};

		for(const auto& e : table)
		{
			if(k == e.name)
			{
				axis = e.axis;
				v = e.v;
				return true;
			}
		}

		return false;
	}

	// position-area: logical keywords assume horizontal ltr flow
	void css_properties::compute_position_area()
	{
		g_rare().m_position_area_x = g_rare().m_position_area_y = 0;
		std::vector<std::string> kw;
		for(const auto& t : g_rare().m_anchor_tokens[2])
		{
			if(t.type == IDENT) kw.push_back(lowcase(t.name()));
		}

		if(!kw.empty() && kw[0] != "none" && kw.size() <= 2)
		{
			int ax[2] = {-2, -2};
			int v[2] = {0, 0};
			bool ok = true;
			for(size_t i = 0; i < kw.size(); i++)
				ok = ok && position_area_keyword(kw[i], ax[i], v[i]);

			if(ok)
			{
				if(kw.size() == 1)
				{
					// one keyword: the other axis spans all; center alone centers both
					if(ax[0] == 0)
					{
						g_rare().m_position_area_x = v[0];
						g_rare().m_position_area_y = 6;
					}
					else if(ax[0] == 1)
					{
						g_rare().m_position_area_y = v[0];
						g_rare().m_position_area_x = 6;
					}
					else
						g_rare().m_position_area_x = g_rare().m_position_area_y = v[0];
				}
				else
				{
					// an axis-less keyword takes the axis the other one leaves
					int a0 = ax[0];
					int a1 = ax[1];
					if(a0 < 0 && a1 < 0)
					{
						a0 = 1;
						a1 = 0;
					}
					else if(a0 < 0)
						a0 = 1 - a1;
					else if(a1 < 0)
						a1 = 1 - a0;

					if(a0 != a1)
					{
						(a0 == 0 ? g_rare().m_position_area_x : g_rare().m_position_area_y) = v[0];
						(a1 == 0 ? g_rare().m_position_area_x : g_rare().m_position_area_y) = v[1];
					}
				}
			}
		}
	}

	static bool get_idents(const css_token_vector& tokens, std::vector<std::string>& idents)
	{
		idents.clear();
		for(const auto& tok : tokens)
		{
			if(tok.type == WHITESPACE)
			{
				continue;
			}
			if(tok.type != IDENT)
			{
				return false;
			}

			idents.push_back(tok.ident());
		}

		return !idents.empty();
	}

	bool parse_scroll_snap_type(const css_token_vector& tokens, int& value)
	{
		std::vector<std::string> idents;
		if(!get_idents(tokens, idents))
		{
			return false;
		}

		value = 0;
		if(idents.size() == 1 && idents[0] == "none")
		{
			return true;
		}

		int axes = 0;
		bool strictness = false;
		for(const auto& id : idents)
		{
			if(id == "x" || id == "inline" || id == "y" || id == "block" || id == "both")
			{
				if(axes != 0)
				{
					return false;
				}

				axes = id == "x" || id == "inline"  ? scroll_snap_x
				       : id == "y" || id == "block" ? scroll_snap_y
				                                    : scroll_snap_x | scroll_snap_y;
			}
			else if(id == "mandatory" || id == "proximity")
			{
				if(strictness)
				{
					return false;
				}

				strictness = true;
				if(id == "mandatory")
				{
					value |= scroll_snap_mandatory;
				}
			}
			else
			{
				return false;
			}
		}

		if(axes == 0)
		{
			return false;
		}

		value |= axes;
		return true;
	}

	bool parse_scroll_snap_align(const css_token_vector& tokens, int& value)
	{
		std::vector<std::string> idents;
		if(!get_idents(tokens, idents) || idents.size() > 2)
		{
			return false;
		}

		auto align_value = [](const std::string& id, int& v)
		{
			if(id == "none")
				v = 0;
			else if(id == "start")
				v = 1;
			else if(id == "end")
				v = 2;
			else if(id == "center")
				v = 3;
			else
				return false;
			return true;
		};

		int block = 0;
		int inl = 0;
		if(!align_value(idents[0], block))
		{
			return false;
		}
		if(idents.size() == 2 && !align_value(idents[1], inl))
		{
			return false;
		}
		if(idents.size() == 1)
		{
			inl = block;
		}

		value = block | (inl << 2);
		return true;
	}
} // namespace yurba::html
