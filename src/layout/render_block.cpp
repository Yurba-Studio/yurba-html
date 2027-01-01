#include "render_block.h"

#include "document.h"
#include "document_container.h"
#include "formatting_context.h"
#include "html_tag.h"
#include "html_tag_internal.h"
#include "el_control.h"
#include "render_block_context.h"
#include "render_inline_context.h"
#include "render_fieldset.h"
#include "types.h"
#include <algorithm>
#include <climits>
#include <cstring>
#include <optional>
#include <typeinfo>
#include <vector>

yurba::html::rendered_width yurba::html::render_item_block::place_float(const std::shared_ptr<render_item>& el, pixel_t top,
                                                                        const containing_block_context& self_size,
                                                                        formatting_context* fmt_ctx)
{
	pixel_t line_top = fmt_ctx->below_float_tops(fmt_ctx->get_cleared_top(el, top));
	pixel_t line_left = 0_px;

	rendered_width nv;
	if(el->src_el()->css().get_width().is_predefined() && el->src_el()->css().get_width().predef() == width_auto &&
	   intrinsic_used("float") && el->fits_by_intrinsic())
	{
		auto s = el->intrinsic(self_size, fmt_ctx);
		pixel_t fit = std::min(s.max_content, std::max(s.min_content, static_cast<pixel_t>(self_size.render_width)));
		nv = el->render_fit(line_left, line_top, self_size, fit, fmt_ctx);
	}
	else
	{
		nv = el->render(line_left, line_top, self_size.new_width(self_size.render_width), fmt_ctx);
		if(nv.natural_width < el->width() && el->src_el()->css().get_width().is_predefined())
		{
			el->render(line_left, line_top, self_size.new_width(nv.natural_width), fmt_ctx);
		}
	}

	formatting_context::new_position new_pos;

	formatting_context::el_position el_pos;
	el_pos.el_pos = el->pos();
	el_pos.el_pos += el->get_margins();
	el_pos.el_pos += el->get_paddings();
	el_pos.el_pos += el->get_borders();
	el_pos.container_width = self_size.render_width;

	if(el->src_el()->css().get_float() == float_left)
	{
		new_pos = fmt_ctx->place_to_left(el_pos);
	}
	else if(el->src_el()->css().get_float() == float_right)
	{
		el->pos().x = self_size.render_width.value - el_pos.el_pos.width + el->content_offset_left();
		el_pos.el_pos.x = self_size.render_width.value - el_pos.el_pos.width;

		new_pos = fmt_ctx->place_to_right(el_pos);
	}

	nv.min_width = nv.natural_width;

	if(new_pos.found)
	{
		el->pos().x = new_pos.left + el->content_offset_left();
		el->pos().y = new_pos.top + el->content_offset_top();
	}

	nv.natural_width = self_size.render_width.value - new_pos.width + nv.natural_width;
	fmt_ctx->add_float(el, nv.min_width, self_size.context_idx);
	fix_line_width(el->src_el()->css().get_float(), self_size, fmt_ctx);

	return nv;
}

namespace
{
	using yurba::html::element;

	// ol, ul and menu reset the list-item counter (HTML's UA style): the items inside belong to them
	bool is_list_owner(const element* el)
	{
		const auto t = el->tag();
		return t == yurba::html::_ol_ || t == yurba::html::_ul_ || strcmp(el->get_tagName(), "menu") == 0;
	}

	bool is_list_item(const element* el)
	{
		return el->css().get_display() == yurba::html::display_list_item;
	}

	// How much a list item adds to the list-item counter: 1, or what its counter-increment says for list-item
	// (HTML's UA style has summary { counter-increment: list-item 0 }, so a <details> in an <ol> is not counted)
	int item_step(const element* el)
	{
		const auto* tag = dynamic_cast<const yurba::html::html_tag*>(el);
		if(!tag) return 1;

		const auto& prop = tag->cascaded_property(yurba::html::_counter_increment_);
		if(!prop.is<yurba::html::string_vector>()) return 1;

		static const yurba::html::string_id list_item = yurba::html::_id("list-item");
		int step = 1;

		element::parse_counter_tokens(prop.get<yurba::html::string_vector>(), 1,
		                              [&](yurba::html::string_id name, int value)
		                              {
										  if(name == list_item) step = value;
									  });

		return step;
	}

	// The last list item of el's subtree in tree order (el itself comes before its descendants).
	// Nested lists and display:none subtrees are not entered.
	element* last_item_in(element* el)
	{
		if(el->css().get_display() == yurba::html::display_none) return nullptr;

		if(!is_list_owner(el))
		{
			const auto& ch = el->children();
			for(auto it = ch.rbegin(); it != ch.rend(); ++it)
			{
				if(auto r = last_item_in(it->get())) return r;
			}
		}

		return is_list_item(el) ? el : nullptr;
	}

	int count_items(element* el, element* owner)
	{
		if(el->css().get_display() == yurba::html::display_none) return 0;

		int n = el != owner && is_list_item(el) ? item_step(el) : 0;
		if(el == owner || !is_list_owner(el))
		{
			for(const auto& c : el->children())
				n += count_items(c.get(), owner);
		}

		return n;
	}

	element* list_owner(element* item)
	{
		for(auto p = item->parent(); p; p = p->parent())
		{
			if(is_list_owner(p.get())) return p.get();
		}

		return item->parent().get();
	}

	// the list item before item in owner's list, in tree order
	element* previous_item(element* item, element* owner)
	{
		element* cur = item;
		while(cur != owner)
		{
			auto parent = cur->parent();
			if(!parent) return nullptr;

			const auto& ch = parent->children();
			auto it = std::find_if(ch.begin(), ch.end(), [&](const element::ptr& c) { return c.get() == cur; });
			while(it != ch.begin())
			{
				--it;
				if(auto r = last_item_in(it->get())) return r;
			}

			cur = parent.get();
			if(cur != owner && is_list_item(cur)) return cur;
		}

		return nullptr;
	}

	// HTML's rules for parsing integers: leading whitespace, a sign, digits; the rest is ignored
	bool attr_int(const element* el, const char* name, int& out)
	{
		const char* v = el->get_attr(name);
		if(!v) return false;

		char* end = nullptr;
		const long n = strtol(v, &end, 10);
		if(end == v) return false;

		out = (int) std::clamp(n, (long) INT_MIN, (long) INT_MAX);
		return true;
	}

	// The ordinal of a list item: the list-item counter of its list (ol/ul/menu), counted in tree order over the
	// whole list, so <ol><div><li>..</div><div><li>..</div></ol> numbers 1, 2 like Chrome. Honors ol start/reversed
	// and li value. Items numbered earlier in the same layout pass are reused, so a full pass is linear.
	void number_list_item(element* item)
	{
		const unsigned pass = item->get_document()->layout_pass();
		if(item->list_pass() == pass) return;

		element* owner = list_owner(item);
		const bool is_ol = owner && owner->tag() == yurba::html::_ol_;
		const bool reversed = is_ol && owner->get_attr("reversed");
		const int step = reversed ? -1 : 1;

		std::vector<element*> chain{item};
		while(chain.size() == 1 || chain.back()->list_pass() != pass)
		{
			element* prev = owner ? previous_item(chain.back(), owner) : nullptr;
			if(!prev) break;

			chain.push_back(prev);
		}

		int val = 0;
		size_t i = chain.size();
		if(i > 1 && chain.back()->list_pass() == pass)
		{
			val = chain.back()->list_index();
			i--;
		}
		else
		{
			if(!is_ol || !attr_int(owner, "start", val)) val = reversed ? count_items(owner, owner) : 1;
			val -= step;
		}

		while(i-- > 0)
		{
			element* e = chain[i];
			int own;
			val = e->tag() == yurba::html::_li_ && attr_int(e, "value", own) ? own : val + step * item_step(e);
			e->set_list_index(val, pass);
		}
	}

	bool is_numbered(const element* el)
	{
		if(!is_list_item(el)) return false;
		if(el->css().get_list_style_type() >= yurba::html::list_style_type_armenian) return true;

		// content: counter(list-item)
		const auto doc = el->get_document();
		return doc && !doc->pseudo_element_selectors(yurba::html::marker_name()).empty();
	}
} // namespace

void yurba::html::render_item_block::renumber(const std::shared_ptr<render_item>& box)
{
	element* item = box->src_el().get();
	if(!is_numbered(item)) return;

	const int before = item->list_index();
	number_list_item(item);
	if(item->list_index() != before) box->note_restyled();
}

std::shared_ptr<yurba::html::render_item> yurba::html::render_item_block::init()
{
	if(m_reused)
	{
		m_reused = false;
		return shared_from_this();
	}

	// a flex or grid box makes its items ready before it puts them in anonymous blocks
	if(m_ready) return shared_from_this();

	if(is_numbered(src_el().get())) number_list_item(src_el().get());

	auto iter = m_children.begin();
	while(iter != m_children.end())
	{
		const auto& el = *iter;
		if(el->src_el()->css().get_display() == display_inline && !el->children().empty())
		{
			auto split_el = el->split_inlines();
			if(std::get<0>(split_el))
			{
				iter = m_children.erase(iter);
				iter = m_children.insert(iter, std::get<2>(split_el));
				iter = m_children.insert(iter, std::get<1>(split_el));
				iter = m_children.insert(iter, std::get<0>(split_el));

				std::get<0>(split_el)->parent(shared_from_this());
				std::get<1>(split_el)->parent(shared_from_this());
				std::get<2>(split_el)->parent(shared_from_this());
				continue;
			}
		}

		++iter;
	}

	bool has_block_level = false;
	bool has_inlines = false;

	// an inline-level positioned box stays with the inline content for its static position
	auto out_of_flow = [](const std::shared_ptr<render_item>& el)
	{
		return is_one_of(el->src_el()->css().get_position(), element_position_absolute, element_position_fixed);
	};

	auto inline_level = [&](const std::shared_ptr<render_item>& el)
	{
		return el->src_el()->is_inline() || (out_of_flow(el) && el->src_el()->css().is_inline_origin());
	};

	for(const auto& el : m_children)
	{
		if(!el->src_el()->is_float() && !out_of_flow(el))
		{
			if(el->src_el()->is_block_box())
			{
				has_block_level = true;
			}
			else if(el->src_el()->is_inline())
			{
				has_inlines = true;
			}
		}

		if(has_block_level && has_inlines)
		{
			break;
		}
	}

	const auto self = std::static_pointer_cast<render_item_block>(shared_from_this());
	std::shared_ptr<render_item_block> ret;

	if(typeid(*this) == (has_block_level ? typeid(render_item_block_context) : typeid(render_item_inline_context)))
		ret = self;
	else if(has_block_level)
		ret = new_render<render_item_block_context>(src_el());
	else
		ret = new_render<render_item_inline_context>(src_el());

	if(ret != self) ret->parent(parent());

	if(has_block_level && std::any_of(m_children.begin(), m_children.end(), inline_level))
	{
		decltype(m_children) new_children;
		decltype(m_children) inlines;

		auto end_run = [&]
		{
			const bool any = std::any_of(inlines.begin(), inlines.end(), [](const auto& el) { return !el->is_white_space(); });
			const bool lines = std::any_of(inlines.begin(), inlines.end(),
			                               [&](const auto& el) { return !out_of_flow(el) && !el->src_el()->is_dropped_space(); });

			if(any && lines)
			{
				auto anon_ri = new_render<render_item_inline_context>(std::make_shared<html_tag>(src_el()));
				for(const auto& inl : inlines)
					anon_ri->add_child(inl);

				new_children.push_back(anon_ri);
				anon_ri->parent(ret);
			}
			else if(any)
			{
				// positioned boxes alone make no line: the block's flow gives them their static position
				for(const auto& inl : inlines)
				{
					if(!out_of_flow(inl)) continue;

					new_children.push_back(inl);
					inl->parent(ret);
				}
			}

			inlines.clear();
		};

		for(const auto& el : m_children)
		{
			if(inline_level(el))
			{
				inlines.push_back(el);
				continue;
			}

			end_run();
			new_children.push_back(el);
			el->parent(ret);
		}

		end_run();
		ret->children() = std::move(new_children);
	}
	else if(ret != self)
	{
		ret->children() = children();

		for(const auto& el : ret->children())
		{
			el->parent(ret);
		}
	}

	ret->m_ready = true;
	ret->src_el()->add_render(ret);

	for(auto& el : ret->children())
	{
		el = el->init();
	}

	return ret;
}

// content is centered vertically in these when they are taller than it
static bool is_button_like(const std::shared_ptr<yurba::html::element>& el)
{
	if(el->tag() == yurba::html::_button_) return true;

	if(auto ctl = dynamic_cast<const yurba::html::el_control*>(el.get()))
	{
		if(ctl->is_list_box()) return false;
		if(ctl->is_select() || (ctl->is_text_field() && !ctl->multi_line())) return true;
	}

	if(el->tag() != yurba::html::_input_) return false;

	const char* type = el->get_attr("type");
	return type && (yurba::html::t_strcasecmp(type, "submit") == 0 || yurba::html::t_strcasecmp(type, "button") == 0 ||
	                yurba::html::t_strcasecmp(type, "reset") == 0);
}

// true if max-width or min-width changed it
bool yurba::html::render_item_block::set_width(const containing_block_context& containing_block_size,
                                               const containing_block_context& self_size, pixel_t& ret_width)
{
	bool requires_rerender = false;

	if((containing_block_size.size_mode & containing_block_context::size_mode_content) == 0)
	{
		if(self_size.width.type == containing_block_context::cbc_value_type_absolute)
		{
			ret_width = m_pos.width = self_size.render_width;
		}
		else
		{
			m_pos.width = self_size.render_width;
		}
	}
	else
	{
		m_pos.width = ret_width;
		if(self_size.width.type == containing_block_context::cbc_value_type_absolute && ret_width > self_size.width)
		{
			ret_width = self_size.width;
		}
	}

	if(self_size.max_width.type != containing_block_context::cbc_value_type_none)
	{
		if(m_pos.width > self_size.max_width)
		{
			m_pos.width = self_size.max_width;
			requires_rerender = true;
		}
	}

	if(self_size.min_width.type != containing_block_context::cbc_value_type_none)
	{
		if(m_pos.width < self_size.min_width)
		{
			m_pos.width = self_size.min_width;
			requires_rerender = true;
		}
	}
	else if(m_pos.width < 0_px)
	{
		m_pos.width = 0_px;
	}

	return requires_rerender;
}

// multicol: lay out as one column, then cut it into columns
void yurba::html::render_item_block::render_columns(pixel_t x, pixel_t y, const containing_block_context& self_size,
                                                    formatting_context* fmt_ctx)
{
	pixel_t avail = m_pos.width;
	pixel_t gap = std::max(0_px, css().get_multicol_gap().calc_percent(avail));
	int count = css().get_column_count();
	int n = count;

	if(!css().get_column_width().is_predefined())
	{
		pixel_t cw = std::max(1_px, css().get_column_width().calc_percent(avail));
		int fits = std::max(1, (int) std::floor((float) ((avail + gap) / (cw + gap))));
		n = count > 0 ? std::min(count, fits) : fits;
	}

	n = std::max(1, std::min(n, 1000));
	if(n <= 1) return;

	pixel_t width = std::max(0_px, (avail - gap * pixel_t((float) (n - 1))) / pixel_t((float) n));

	if(src_el()->is_block_formatting_context())
	{
		fmt_ctx->clear_floats(-1);
	}
	else
	{
		fmt_ctx->clear_floats(self_size.context_idx);
	}

	fxw().m_span_width = avail;
	_render_content(x, y, true, self_size.new_width(width + (static_cast<pixel_t>(self_size.width) - self_size.render_width)), fmt_ctx);
	fxw().m_span_width = 0_px;

	m_pos.width = avail;

	pixel_t max_height = 0_px;
	if(self_size.height.type == containing_block_context::cbc_value_type_absolute)
	{
		max_height = self_size.height.value - box_sizing_height();
	}

	layout_columns(m_pos.height, n, width, gap, max_height, css().get_column_fill() != column_fill_auto);
	m_pos.height = fx().m_multicol->height;
}

bool yurba::html::render_item_block::content_ignores_height() const
{
	const auto& c = css();
	const auto& el = src_el();

	if(!is_one_of(c.get_display(), display_block, display_inline_block) || c.get_aspect_ratio() > 0 || c.is_multicol() ||
	   is_one_of(c.overflow_x(), overflow_auto, overflow_scroll) || is_one_of(c.overflow_y(), overflow_auto, overflow_scroll) ||
	   el->is_replaced() || is_button_like(el) || dynamic_cast<const el_control*>(el.get()))
	{
		return false;
	}

	auto no_limit = [](const css_length& l)
	{
		return l.is_predefined() ? !is_content_keyword(l) : !l.calc() && l.val() == 0;
	};

	if(!no_limit(c.get_min_height()) || !c.get_max_height().is_predefined() || is_content_keyword(c.get_max_height())) return false;

	// a box without a percentage of this height has an auto or own height, and hides this one from its content
	auto free_of_it = [](const auto& self, const render_item& ri) -> bool
	{
		for(const auto& child : ri.children())
		{
			const auto& cel = child->src_el();
			if(cel->is_text()) continue;

			const auto& cc = child->css();
			for(const css_length* l : {&cc.get_height(), &cc.get_min_height(), &cc.get_max_height()})
			{
				if(l->has_percentage() || is_stretch(*l)) return false;
			}

			if(cc.has_calc_size() || cc.vertical_direction() != 0) return false;
			if((cel->is_anonymous() || cc.get_display() == display_inline) && !self(self, *child)) return false;
		}

		return true;
	};

	return free_of_it(free_of_it, *this);
}

void yurba::html::render_item_block::set_height(const containing_block_context& containing_block_size,
                                                const containing_block_context& self_size, formatting_context* fmt_ctx)
{
	pixel_t auto_height = m_pos.height;
	if(src_el()->is_block_formatting_context()) auto_height = std::max(auto_height, fmt_ctx->get_floats_height());

	// an anonymous box's height is auto unless a flex or grid container sets it
	bool anonymous_auto =
		src_el()->is_anonymous() && (containing_block_size.size_mode & containing_block_context::size_mode_exact_height) == 0;

	if(self_size.height.type != containing_block_context::cbc_value_type_auto &&
	   ((containing_block_size.size_mode & containing_block_context::size_mode_content) == 0) && !anonymous_auto)
	{
		// a percentage of an indefinite height comes out <= 0
		if(self_size.height.type == containing_block_context::cbc_value_type_percentage)
		{
			if(self_size.height.value > 0_px)
			{
				m_pos.height = self_size.height;
			}
		}
		else if(css().get_height().is_predefined() && css().get_aspect_ratio() > 0)
		{
			// the content can still make it taller, css-sizing-4 §5.1
			m_pos.height = std::max<pixel_t>(m_pos.height + box_sizing_height(), self_size.height);
		}
		else
		{
			m_pos.height = self_size.height;
		}

		m_pos.height -= box_sizing_height();
	}
	else
	{
		if(src_el()->is_block_formatting_context())
		{
			pixel_t floats_height = fmt_ctx->get_floats_height();
			m_pos.height = std::max(floats_height, m_pos.height);
		}

		if(css().get_aspect_ratio() > 0 && (containing_block_size.size_mode & containing_block_context::size_mode_content) == 0)
		{
			pixel_t box_width = m_pos.width + box_sizing_width();
			pixel_t box_height = box_width / pixel_t(css().get_aspect_ratio()) - box_sizing_height();

			m_pos.height = std::max(m_pos.height, box_height);
		}
	}

	if((containing_block_size.size_mode & containing_block_context::size_mode_content) != 0)
	{
		if(self_size.height.type == containing_block_context::cbc_value_type_absolute)
		{
			m_pos.height = std::min<pixel_t>(m_pos.height, self_size.height);
		}
	}

	if(self_size.max_height.type != containing_block_context::cbc_value_type_none)
	{
		m_pos.height = std::min<pixel_t>(m_pos.height, self_size.max_height);
	}

	// after max-height, so min-height wins
	if(self_size.min_height.type != containing_block_context::cbc_value_type_none)
	{
		m_pos.height = std::max<pixel_t>(m_pos.height, self_size.min_height);
	}
	else if(m_pos.height < 0_px)
	{
		m_pos.height = 0;
	}

	if(is_content_keyword(css().get_max_height())) m_pos.height = std::min(m_pos.height, auto_height);
	if(is_content_keyword(css().get_min_height())) m_pos.height = std::max(m_pos.height, auto_height);
}

// content_width: the content's, before the width was set
yurba::html::rendered_width yurba::html::render_item_block::outer_width(const containing_block_context& containing_block_size,
                                                                        const containing_block_context& self_size, pixel_t ret_width,
                                                                        pixel_t ret_min_width, pixel_t content_width)
{
	rendered_width ret;
	pixel_t natural = ret_width;

	if(css().get_width().is_predefined() && (containing_block_size.size_mode & containing_block_context::size_mode_content) != 0)
	{
		natural = std::max(natural, content_width);
		if(css().get_aspect_ratio() > 0 && !css().get_height().is_predefined() &&
		   self_size.height.type == containing_block_context::cbc_value_type_absolute && !src_el()->is_replaced() &&
		   css().vertical_direction() == 0)
		{
			const pixel_t from_ratio = self_size.height.value * pixel_t(css().get_aspect_ratio()) - box_sizing_width();
			natural = css().get_min_width().is_predefined() ? std::max(from_ratio, ret_min_width) : from_ratio;
		}
	}

	if(self_size.max_width.type != containing_block_context::cbc_value_type_none)
	{
		natural = std::min<pixel_t>(natural, self_size.max_width);
	}

	if(self_size.min_width.type != containing_block_context::cbc_value_type_none)
	{
		natural = std::max<pixel_t>(natural, self_size.min_width);
	}

	ret.natural_width = natural + content_offset_width();

	if(css().get_width().is_predefined())
	{
		pixel_t min_content = ret_min_width;
		if(self_size.min_width.type != containing_block_context::cbc_value_type_none)
		{
			min_content = std::max<pixel_t>(min_content, self_size.min_width);
		}

		ret.min_width = min_content + content_offset_width();
	}
	else
	{
		ret.min_width = width();
	}

	return ret;
}

bool yurba::html::render_item_block::has_first_line() const
{
	const render_item* par = src_el()->is_anonymous() ? parent_ptr() : nullptr;
	if(!par || src_el()->css().get_display() != display_block) return true;

	if(is_one_of(par->css().get_display(), display_flex, display_inline_flex, display_grid, display_inline_grid)) return true;

	for(const auto& el : par->children())
	{
		if(el.get() == this) break;

		const auto& c = el->css();
		if(c.get_float() == float_none && c.get_display() != display_none &&
		   !is_one_of(c.get_position(), element_position_absolute, element_position_fixed) && !el->src_el()->is_text())
		{
			return false;
		}
	}

	return true;
}

yurba::html::pixel_t yurba::html::render_item_block::empty_line_start(const empty_line& room,
                                                                      const containing_block_context& self_size) const
{
	const bool rtl = css().get_direction() == direction_rtl;
	pixel_t indent = room.first ? css().get_text_indent().calc_percent(self_size.width) : 0_px;
	if(indent != 0_px && !has_first_line()) indent = 0_px;

	const pixel_t space = std::max(0_px, room.right - room.left - room.used - (room.line ? indent : 0_px));

	pixel_t before = 0_px;
	switch(css().get_text_align())
	{
	case text_align_center:
		before = space / 2;
		break;

	case text_align_left:
		if(rtl) before = space;
		break;

	case text_align_right:
		if(!rtl) before = space;
		break;

	default:
		break;
	}

	before += room.used + indent;
	return rtl ? room.right - self_size.render_width - before : room.left + before;
}

yurba::html::rendered_width yurba::html::render_item_block::_render(pixel_t x, pixel_t y,
                                                                    const containing_block_context& containing_block_size,
                                                                    formatting_context* fmt_ctx, bool second_pass)
{
	auto own_size = [&]
	{
		containing_block_context size = calculate_containing_block_context(containing_block_size);
		size.size_mode |= containing_block_size.size_mode & containing_block_context::size_mode_content;
		return size;
	};

	containing_block_context self_size = own_size();

	// the heights are without the legend's room, so they follow it
	std::optional<legend_scope> legend;
	if(src_el()->tag() == _fieldset_)
	{
		legend.emplace(*this);
		if(legend->place(self_size, self_size.render_width, fmt_ctx)) self_size = own_size();
	}

	// children that aren't re-rendered would keep the last layout's shift
	if(m_content_shift != 0_px)
	{
		for(const auto& child : m_children)
			child->pos().y -= m_content_shift;

		m_content_shift = 0_px;
	}

	// the clamp walks the lines inside
	const size_only_scope scope(s_size_only && css().get_line_clamp() <= 0);

	auto [ret_width, ret_min_width] = _render_content(x, y, second_pass, self_size, fmt_ctx);

	if(legend) legend->widen(ret_width, ret_min_width);

	if(css().get_line_clamp() > 0 || !m_clamp_marked.empty()) apply_line_clamp(self_size);

	pixel_t content_height = m_pos.height;

	// m_pos.height may already be the specified height
	if(is_button_like(src_el()) && !m_children.empty() && !dynamic_cast<render_item_inline_context*>(this))
	{
		pixel_t bottom = 0_px;
		for(const auto& child : m_children)
		{
			auto pos = child->src_el()->css().get_position();
			if(pos == element_position_absolute || pos == element_position_fixed) continue;

			bottom = std::max(bottom, child->bottom());
		}

		content_height = bottom;
	}

	if(src_el()->css().get_display() == display_list_item)
	{
		// only a marker makes a line of an empty item
		if(m_pos.height == 0_px && (css().get_list_style_type() != list_style_type_none || !css().get_list_style_image().empty()))
		{
			m_pos.height = css().line_height().computed_value;
		}
	}

	// An empty editing host keeps one line for the caret.
	if(m_pos.height == 0_px && src_el()->get_attr("contenteditable") && src_el()->get_document()->editing_host(src_el()) == src_el())
	{
		m_pos.height = css().line_height().computed_value;
	}

	const pixel_t content_width = ret_width;

	const bool other_width = set_width(containing_block_size, self_size, ret_width);

	// shrunk to fit or clamped: the legend stands in this width
	if(legend && legend->place(self_size, m_pos.width, fmt_ctx)) self_size = own_size();

	if(other_width && !second_pass && !is_root())
	{
		if(src_el()->is_block_formatting_context())
		{
			fmt_ctx->clear_floats(-1);
		}
		else
		{
			fmt_ctx->clear_floats(self_size.context_idx);
		}

		// new_width() takes the box-sizing width
		_render_content(x, y, true, self_size.new_width(m_pos.width + (static_cast<pixel_t>(self_size.width) - self_size.render_width)),
		                fmt_ctx);
	}

	if(fx().m_multicol) fxw().m_multicol.reset();

	if(css().is_multicol() && (containing_block_size.size_mode & containing_block_context::size_mode_content) == 0 && !is_root() &&
	   !src_el()->is_replaced() && m_pos.width > 0_px)
	{
		render_columns(x, y, self_size, fmt_ctx);
	}

	set_height(containing_block_size, self_size, fmt_ctx);

	// a text field is a block here whatever its display (element::create_render_item)
	auto ctl = dynamic_cast<const el_control*>(src_el().get());

	if(m_pos.height > content_height && is_button_like(src_el()) &&
	   (is_one_of(css().get_display(), display_block, display_inline_block, display_list_item) || (ctl && ctl->is_text_field())))
	{
		m_content_shift = (m_pos.height - content_height) / 2;
		for(const auto& child : m_children)
			child->pos().y += m_content_shift;
	}

	// rtl flex: items are laid out from the left, then mirrored
	if(css().get_direction() == direction_rtl && is_one_of(css().get_display(), display_flex, display_inline_flex))
	{
		for(const auto& child : m_children)
		{
			auto pos = child->src_el()->css().get_position();
			if(pos == element_position_absolute || pos == element_position_fixed) continue;

			pixel_t new_left = m_pos.width - child->right();
			child->pos().x += new_left - child->left();
		}
	}

	m_pos.move_to(x, y);
	m_pos.x += content_offset_left();
	m_pos.y += content_offset_top();

	if(src_el()->css().get_display() == display_list_item)
	{
		std::string list_image = src_el()->css().get_list_style_image();
		if(!list_image.empty())
		{
			size sz;
			std::string list_image_baseurl = src_el()->css().get_list_style_image_baseurl();
			src_el()->get_document()->container()->get_image_size(list_image.c_str(), list_image_baseurl.c_str(), sz);

			m_pos.height = std::max(m_pos.height, sz.height);
		}
	}

	return outer_width(containing_block_size, self_size, ret_width, ret_min_width, content_width);
}

struct yurba::html::render_item_block::line_clamp
{
		render_item_block& root;
		const bool discard;
		int remaining;

		bool found = false;
		bool more = false;
		pixel_t bottom = 0_px;
		std::vector<std::pair<std::shared_ptr<render_item>, pixel_t>> path;
		std::vector<std::pair<std::shared_ptr<render_item>, pixel_t>> found_path;

		// only collapsible white space and inline box edges
		static bool phantom(line_box& lb);
		static bool has_content(const std::shared_ptr<render_item>& box);
		void mark(const std::shared_ptr<render_item>& ri, bool ellipsis);
		// the line the clamp ends at
		void end_at(const std::vector<std::unique_ptr<line_box>>& lbs, size_t i, pixel_t offset);
		// offset: top of box's content box within this box's content
		void walk(const std::shared_ptr<render_item>& box, pixel_t offset);
};

bool yurba::html::render_item_block::line_clamp::phantom(line_box& lb)
{
	if(lb.is_empty()) return true;

	for(const auto& item : lb.items())
	{
		if(item->get_type() != line_box_item::type_text_part) continue;

		const auto& src = item->get_el()->src_el();
		if(item->get_el()->skip() && !item->get_el()->is_break()) continue;
		if(!item->get_el()->is_white_space() || item->get_el()->is_break()) return false;
		if(!is_one_of(src->css().get_white_space(), white_space_normal, white_space_nowrap, white_space_pre_line)) return false;
	}

	return true;
}

void yurba::html::render_item_block::line_clamp::mark(const std::shared_ptr<render_item>& ri, bool ellipsis)
{
	if(ellipsis)
		ri->m_clamp_ellipsis = true;
	else
		ri->m_clamp_hidden = true;

	root.m_clamp_marked.push_back(ri);
}

bool yurba::html::render_item_block::line_clamp::has_content(const std::shared_ptr<render_item>& box)
{
	if(auto* ic = dynamic_cast<render_item_inline_context*>(box.get()))
	{
		for(const auto& lb : ic->line_boxes())
		{
			if(!phantom(*lb)) return true;
		}

		return false;
	}

	if(box->src_el()->is_replaced() || box->src_el()->is_block_formatting_context()) return true;

	for(const auto& child : box->children())
	{
		const auto& c = child->src_el()->css();
		if(c.get_display() == display_none || c.get_position() == element_position_absolute || c.get_position() == element_position_fixed)
		{
			continue;
		}

		if(has_content(child)) return true;
	}

	return false;
}

void yurba::html::render_item_block::line_clamp::end_at(const std::vector<std::unique_ptr<line_box>>& lbs, size_t i, pixel_t offset)
{
	found = true;
	bottom = offset + lbs[i]->bottom();
	found_path = path;

	std::shared_ptr<render_item> last;
	int last_logical = -1;
	for(const auto& item : lbs[i]->items())
	{
		if(item->get_type() != line_box_item::type_text_part || item->m_logical < last_logical) continue;

		const auto& src = item->get_el()->src_el();
		if(!src->is_text() || item->get_el()->is_white_space()) continue;

		last = item->get_el();
		last_logical = item->m_logical;
	}

	bool lines_after = false;
	for(size_t k = i + 1; k < lbs.size(); k++)
		lines_after = lines_after || !phantom(*lbs[k]);

	if(last && lines_after)
	{
		for(const auto& item : lbs[i]->items())
		{
			if(item->get_type() == line_box_item::type_text_part) mark(item->get_el(), true);
		}
		more = true;
	}
	else if(last)
	{
		root.m_clamp_last = last;
	}
}

void yurba::html::render_item_block::line_clamp::walk(const std::shared_ptr<render_item>& box, pixel_t offset)
{
	if(auto* ic = dynamic_cast<render_item_inline_context*>(box.get()))
	{
		const auto& lbs = ic->line_boxes();
		for(size_t i = 0; i < lbs.size(); i++)
		{
			if(phantom(*lbs[i])) continue;

			if(found)
			{
				more = true;
				if(!discard) return;

				for(const auto& item : lbs[i]->items())
					mark(item->get_el(), false);

				continue;
			}

			if(--remaining > 0) continue;

			end_at(lbs, i, offset);
		}

		return;
	}

	for(const auto& child : box->children())
	{
		const auto& c = child->src_el()->css();
		if(c.get_display() == display_none || c.get_float() != float_none || c.get_position() == element_position_absolute ||
		   c.get_position() == element_position_fixed)
		{
			continue;
		}

		if(found)
		{
			if(!has_content(child)) continue;

			more = true;
			if(!discard) return;

			mark(child, false);
			continue;
		}

		// a formatting context counts as one block, not by its lines
		if(child->src_el()->is_block_formatting_context() || child->src_el()->is_replaced()) continue;

		path.emplace_back(child, offset + child->pos().y);
		walk(child, offset + child->pos().y);
		path.pop_back();
	}
}

// css-overflow-4 line-clamp; runs after the content layout, before the height is set
void yurba::html::render_item_block::apply_line_clamp(const containing_block_context& self_size)
{
	for(auto& w : m_clamp_marked)
	{
		if(auto ri = w.lock())
		{
			ri->m_clamp_ellipsis = false;
			ri->m_clamp_hidden = false;
		}
	}

	m_clamp_marked.clear();

	const int lines = css().get_line_clamp();

	if(lines <= 0 || src_el()->is_replaced() || css().is_multicol()) return;

	line_clamp clamp{*this, css().line_clamp_discards(), lines};

	m_clamp_last.reset();
	clamp.walk(shared_from_this(), 0_px);
	if(!clamp.found) return;

	if(clamp.more)
	{
		if(auto last = m_clamp_last.lock()) clamp.mark(last, true);
	}

	m_clamp_last.reset();

	if(self_size.height.type == containing_block_context::cbc_value_type_auto && clamp.more)
	{
		m_pos.height = clamp.bottom;
		for(auto& [box, top] : clamp.found_path)
		{
			if(box->css().get_height().is_predefined()) box->pos().height = std::max(0_px, clamp.bottom - top);
		}
	}
}
