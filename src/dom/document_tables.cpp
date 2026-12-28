#include "html.h"
#include "document.h"
#include "html_tag.h"
#include "render_block.h"
#include "render_item.h"
#include "render_table.h"
#include "types.h"

namespace yurba::html
{
	void document::fix_tables_layout()
	{
		for(const auto& el_ptr : m_tabular_elements)
		{
			switch(el_ptr->src_el()->css().get_display())
			{
			case display_inline_table:
			case display_table:
				fix_table_children(el_ptr, display_table_row_group, "table-row-group");
				break;

			case display_table_footer_group:
			case display_table_row_group:
			case display_table_header_group:
			{
				auto parent = el_ptr->parent();
				if(parent)
				{
					if(parent->src_el()->css().get_display() != display_inline_table)
					{
						fix_table_parent(el_ptr, display_table, "table");
					}
				}

				fix_table_children(el_ptr, display_table_row, "table-row");
			}
			break;

			case display_table_row:
				fix_table_parent(el_ptr, display_table_row_group, "table-row-group");
				fix_table_children(el_ptr, display_table_cell, "table-cell");
				break;

			case display_table_cell:
				fix_table_parent(el_ptr, display_table_row, "table-row");
				break;

			// TODO: make table layout fix for table-caption, table-column etc. elements
			case display_table_caption:
			case display_table_column:
			case display_table_column_group:
			default:
				break;
			}
		}
	}

	void document::fix_table_children(const std::shared_ptr<render_item>& el_ptr, style_display disp, const char* disp_str)
	{
		std::list<std::shared_ptr<render_item>> tmp;
		auto first_iter = el_ptr->children().begin();
		auto cur_iter = el_ptr->children().begin();

		auto flush_elements = [&]()
		{
			element::ptr annon_tag = std::make_shared<html_tag>(el_ptr->src_el(), std::string("display:") + disp_str);
			std::shared_ptr<render_item> annon_ri;
			if(annon_tag->css().get_display() == display_table_cell)
			{
				annon_tag->set_tagName("table_cell");
				annon_ri = new_render<render_item_block>(annon_tag);
			}
			else if(annon_tag->css().get_display() == display_table_row)
			{
				annon_ri = new_render<render_item_table_row>(annon_tag);
			}
			else
			{
				annon_ri = new_render<render_item_table_part>(annon_tag);
			}

			for(const auto& el : tmp)
			{
				annon_ri->add_child(el);
			}

			add_tabular(annon_ri);
			annon_ri->parent(el_ptr);
			first_iter = el_ptr->children().insert(first_iter, annon_ri);
			cur_iter = std::next(first_iter);

			while(cur_iter != el_ptr->children().end() && (*cur_iter)->parent() != el_ptr)
			{
				cur_iter = el_ptr->children().erase(cur_iter);
			}

			first_iter = cur_iter;
			tmp.clear();
		};

		while(cur_iter != el_ptr->children().end())
		{
			if((*cur_iter)->src_el()->css().get_display() != disp)
			{
				if(!(*cur_iter)->src_el()->is_table_skip() || !tmp.empty())
				{
					auto child_disp = (*cur_iter)->src_el()->css().get_display();
					if(disp != display_table_row_group ||
					   !is_one_of(child_disp, display_table_caption, display_table_column, display_table_column_group,
					              display_table_header_group, display_table_footer_group))
					{
						if(tmp.empty())
						{
							first_iter = cur_iter;
						}

						tmp.push_back((*cur_iter));
					}
					else if(!tmp.empty())
					{
						// rows before and after a head or a caption are not one group
						flush_elements();
						continue;
					}
				}

				cur_iter++;
			}
			else if(!tmp.empty())
			{
				flush_elements();
			}
			else
			{
				cur_iter++;
			}
		}

		if(!tmp.empty())
		{
			flush_elements();
		}
	}

	void document::fix_table_parent(const std::shared_ptr<render_item>& el_ptr, style_display disp, const char* disp_str)
	{
		auto parent = el_ptr->parent();
		if(!parent) return;

		// row groups of every kind hold rows and go into one table
		auto is_group = [](style_display d)
		{
			return is_one_of(d, display_table_row_group, display_table_header_group, display_table_footer_group);
		};

		const style_display parent_disp = parent->src_el()->css().get_display();
		if(parent_disp != disp && !(is_group(disp) && is_group(parent_disp)))
		{
			auto this_element = std::find_if(parent->children().begin(), parent->children().end(),
			                                 [&](const std::shared_ptr<render_item>& el) { return el == el_ptr; });

			if(this_element != parent->children().end())
			{
				style_display el_disp = el_ptr->src_el()->css().get_display();
				auto first = this_element;
				auto last = this_element;
				auto cur = this_element;

				auto goes_along = [&](const std::shared_ptr<render_item>& el)
				{
					const style_display d = el->src_el()->css().get_display();
					return el->src_el()->is_table_skip() || d == el_disp || (is_group(d) && is_group(el_disp));
				};

				while(true)
				{
					if(cur == parent->children().begin())
					{
						break;
					}

					cur--;
					if(goes_along(*cur))
					{
						first = cur;
					}
					else
					{
						break;
					}
				}

				cur = this_element;
				while(true)
				{
					cur++;
					if(cur == parent->children().end())
					{
						break;
					}

					if(goes_along(*cur))
					{
						last = cur;
					}
					else
					{
						break;
					}
				}

				element::ptr annon_tag = std::make_shared<html_tag>(parent->src_el(), std::string("display:") + disp_str);
				std::shared_ptr<render_item> annon_ri;
				if(annon_tag->css().get_display() == display_table || annon_tag->css().get_display() == display_inline_table)
				{
					annon_ri = new_render<render_item_table>(annon_tag);
				}
				else if(annon_tag->css().get_display() == display_table_row)
				{
					annon_ri = new_render<render_item_table_row>(annon_tag);
				}
				else
				{
					annon_ri = new_render<render_item_table_part>(annon_tag);
				}

				std::for_each(first, std::next(last, 1), [&annon_ri](std::shared_ptr<render_item>& el) { annon_ri->add_child(el); });
				first = parent->children().erase(first, std::next(last));
				parent->children().insert(first, annon_ri);

				add_tabular(annon_ri);
				annon_ri->parent(parent);
			}
		}
	}
} // namespace yurba::html
