#include "html.h"
#include "el_control.h"
#include "document.h"
#include "document_container.h"
#include "render_item.h"
#include "render_inline.h"
#include "html_tag_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace yurba::html
{
	el_control::el_control(const std::shared_ptr<document>& doc) : html_tag(doc)
	{
	}

	std::string el_control::type() const
	{
		if(m_tag == _textarea_) return "textarea";
		if(m_tag == _select_) return "select";

		std::string type = lowcase(get_attr("type", "text"));
		if(type.empty()) type = "text";
		return type;
	}

	bool el_control::is_text_field() const
	{
		if(m_tag == _textarea_) return true;
		if(m_tag != _input_) return false;

		// an unknown type is a text field
		std::string t = type();
		return !is_one_of(t, "hidden", "checkbox", "radio", "range", "color", "file", "image", "submit", "button", "reset");
	}

	bool el_control::is_date_type(const std::string& type)
	{
		return is_one_of(type, "date", "time", "month", "week", "datetime-local");
	}

	bool el_control::is_checkable() const
	{
		if(m_tag != _input_) return false;

		std::string t = type();
		return t == "checkbox" || t == "radio";
	}

	bool el_control::is_mixed() const
	{
		return type() == "checkbox" && has_pseudo_class(_indeterminate_);
	}

	bool el_control::is_select() const
	{
		return m_tag == _select_;
	}

	bool el_control::is_submit() const
	{
		if(m_tag != _input_) return false;

		std::string t = type();
		return t == "submit" || t == "image";
	}

	bool el_control::is_password() const
	{
		return m_tag == _input_ && type() == "password";
	}

	bool el_control::disabled() const
	{
		return control_disabled();
	}

	bool el_control::read_only() const
	{
		return get_attr("readonly") != nullptr;
	}

	bool el_control::focusable() const
	{
		if(disabled()) return false;
		if(m_tag == _input_ && type() == "hidden") return false;
		return true;
	}

	std::shared_ptr<element> el_control::form() const
	{
		// the form attribute wins; an unknown id means no owner
		if(const char* id = get_attr("form"))
		{
			auto doc = get_document();
			if(doc && doc->root())
			{
				for(const auto& f : doc->root()->select_all("form"))
				{
					if(f->get_attr("id") && !strcmp(f->get_attr("id"), id)) return f;
				}
			}

			return nullptr;
		}

		for(auto el = parent(); el; el = el->parent())
		{
			if(el->tag() == _form_) return el;
		}

		return nullptr;
	}

	void el_control::parse_attributes()
	{
		html_tag::parse_attributes();

		if(!t_own_hints_only)
		{
			if(!m_value_dirty && m_tag == _input_)
			{
				m_value = get_attr("value", "");
				m_caret = m_anchor = m_value.size();
			}

			sanitize_range();
		}

		// the width in the default font, which fit_columns_width makes that of the used one; a hint, so an author width wins
		if(m_tag == _input_ && is_text_field() && !is_date_type(type()))
		{
			map_to_dimension_property(_width_, std::to_string(7 * columns() + 29));
		}
		else if(m_tag == _textarea_)
		{
			map_to_dimension_property(_width_, std::to_string(7 * columns() + 22));

			const char* rows = get_attr("rows");
			int r = rows ? std::atoi(rows) : 0;
			css_token rows_tok = {DIMENSION, float(r > 0 ? r : 2), css_number_number, "lh"};
			m_style.add_property(_height_, {rows_tok});
		}
	}

	void el_control::set_attr(const char* name, const char* val)
	{
		html_tag::set_attr(name, val);

		// the attribute sets the value until the user or a script changes it
		if(!m_value_dirty && m_tag == _input_ && name && t_strcasecmp(name, "value") == 0)
		{
			m_value = val ? val : "";
			m_caret = m_anchor = m_value.size();
		}

		if(val && name && t_strcasecmp(name, "checked") == 0) check_by_attribute();
		if(m_tag == _select_) select_kind_changed(name);

		sanitize_range();
	}

	void el_control::remove_attr(const char* name)
	{
		html_tag::remove_attr(name);

		if(!m_checked_dirty && name && t_strcasecmp(name, "checked") == 0) m_checked = false;
		if(m_tag == _select_) select_kind_changed(name);
	}

	void el_control::check_by_attribute()
	{
		if(m_checked_dirty || m_tag != _input_) return;

		m_checked = true;

		// the type may be set after this attribute
		if(type() == "checkbox") return;
		if(auto doc = get_document()) doc->add_checked_radio(std::static_pointer_cast<el_control>(shared_from_this()));
	}

	void el_control::copy_checked(const el_control& from)
	{
		m_checked = from.m_checked;
		m_checked_dirty = from.m_checked_dirty;
	}

	void el_control::copy_attributes(const html_tag& from)
	{
		html_tag::copy_attributes(from);
		el_control::attributes_taken();
	}

	void el_control::attributes_taken()
	{
		if(m_tag == _input_)
		{
			m_value = get_attr("value", "");
			m_caret = m_anchor = m_value.size();
			if(get_attr("checked")) check_by_attribute();
		}

		sanitize_range();
	}

	double el_control::range_attr(const char* name, double fallback) const
	{
		const char* v = get_attr(name);
		if(!v || !*v) return fallback;

		char* end = nullptr;
		double d = std::strtod(v, &end);
		return end != v && std::isfinite(d) ? d : fallback;
	}

	void el_control::range_limits(double& min, double& max, double& step) const
	{
		min = range_attr("min", 0);
		max = range_attr("max", 100);
		step = range_attr("step", 1);

		const char* s = get_attr("step");
		if(s && t_strcasecmp(s, "any") == 0)
			step = 0;
		else if(step <= 0)
			step = 1;

		if(max < min) max = min;
	}

	void el_control::sanitize_range()
	{
		if(!is_range()) return;

		double min;
		double max;
		double step;
		range_limits(min, max, step);

		char* end = nullptr;
		double v = std::strtod(m_value.c_str(), &end);
		if(m_value.empty() || end == m_value.c_str() || !std::isfinite(v)) v = min + (max - min) / 2;

		v = std::max(min, std::min(max, v));

		if(step > 0)
		{
			v = min + std::round((v - min) / step) * step;
			if(v > max) v -= step;
		}

		char text[64];
		std::snprintf(text, sizeof(text), "%.12g", v);
		m_value = text;
		m_caret = m_anchor = m_value.size();
	}

	double el_control::range_fraction() const
	{
		double min;
		double max;
		double step;
		range_limits(min, max, step);
		if(max <= min) return 0;

		return std::max(0.0, std::min(1.0, (std::strtod(m_value.c_str(), nullptr) - min) / (max - min)));
	}

	void el_control::update_thumb()
	{
		auto doc = get_document();
		auto track = std::dynamic_pointer_cast<html_tag>(find_slider_part(__tag_slider_track_));
		if(!doc || !track) return;

		double f = range_fraction();
		int index = 0;
		for(const auto& child : track->children())
		{
			auto gap = std::dynamic_pointer_cast<html_tag>(child);
			if(!gap || gap->tag() != __tag_slider_gap_) continue;

			gap->update_presentational_hint(_flex_grow_, std::to_string(index++ == 0 ? f : 1 - f));
			doc->refresh_style(gap, true);
		}

		// the native look and a styled thumb paint outside any child box
		doc->repaint_element(shared_from_this());
		doc->repaint_element(find_slider_part(__tag_slider_thumb_));
	}

	bool el_control::set_range(double value, bool user)
	{
		std::string old = m_value;
		char text[64];
		std::snprintf(text, sizeof(text), "%.15g", value);
		m_value = text;
		m_value_dirty = true;

		sanitize_range();
		if(m_value == old) return false;

		update_thumb();
		if(user) notify("input");
		return true;
	}

	bool el_control::range_from_point(pixel_t x)
	{
		auto track = find_slider_part(__tag_slider_track_);
		auto thumb = find_slider_part(__tag_slider_thumb_);
		if(!track || !thumb || disabled()) return false;

		auto track_ri = track->get_render_item();
		auto thumb_ri = thumb->get_render_item();
		if(!track_ri || !thumb_ri) return false;

		position box = track_ri->get_placement();
		float width = (float) thumb_ri->pos().width;
		float room = (float) box.width - width;
		if(room <= 0) return false;

		double min;
		double max;
		double step;
		range_limits(min, max, step);

		double f = ((float) x - (float) box.x - width / 2) / room;
		f = std::max(0.0, std::min(1.0, f));
		return set_range(min + f * (max - min), true);
	}

	void el_control::range_end()
	{
		if(m_range_start != m_value) notify("change");
		m_range_start.clear();
	}

	bool el_control::on_range_key(control_key key)
	{
		if(disabled()) return false;

		double min;
		double max;
		double step;
		range_limits(min, max, step);

		double value = std::strtod(m_value.c_str(), nullptr);
		double delta = step > 0 ? step : (max - min) / 100;

		switch(key)
		{
		case key_left:
		case key_down:
			value -= delta;
			break;

		case key_right:
		case key_up:
			value += delta;
			break;

		case key_home:
			value = min;
			break;

		case key_end:
			value = max;
			break;

		default:
			return false;
		}

		if(set_range(value, true)) notify("change");
		return true;
	}

	int el_control::columns() const
	{
		const int n = std::atoi(get_attr(m_tag == _textarea_ ? "cols" : "size", "0"));
		return n > 0 ? n : 20;
	}

	namespace
	{
		// paddings and borders in px, both sides
		float edges(const css_properties& css, bool horizontal)
		{
			const css_margins& pad = css.get_padding();
			const css_borders& bord = css.get_borders();

			float ret = 0;
			for(const css_length* side : {horizontal ? &pad.left : &pad.top, horizontal ? &pad.right : &pad.bottom})
			{
				if(!side->is_predefined() && !side->has_percentage()) ret += (float) side->calc_percent(0_px);
			}

			for(const css_border* side : {horizontal ? &bord.left : &bord.top, horizontal ? &bord.right : &bord.bottom})
			{
				if(side->style > border_style_hidden) ret += (float) side->width.calc_percent(0_px);
			}

			return ret;
		}
	} // namespace

	// size and cols count characters of the average width, which Chrome rounds up from a half on. A text field has room for
	// one widest character more, a <textarea> for a scrollbar.
	void el_control::fit_columns_width()
	{
		if(!is_text_field() || !from_presentational_hint(_width_)) return;

		const css_length& width = css().get_width();
		if(width.is_predefined() || width.has_percentage()) return;

		const font_metrics& fm = css().get_font_metrics();
		const float dpr = (float) device_pixel_ratio();
		const auto rounded = [dpr](float value)
		{
			return std::round(value * dpr) / dpr;
		};

		const float x = fm.x_advance > 0_px ? (float) fm.x_advance : (float) css().get_font_size() / 2;
		const float average = std::max(x, rounded(x));

		float room = 15;
		if(!multi_line()) room = std::max(0.0f, rounded((float) fm.widest) - average);

		float want = multi_line() ? std::ceil(average * columns()) + room : std::ceil(average * columns() + room);
		if(css().get_box_sizing() == box_sizing_border_box) want += edges(css(), true);

		if(std::abs(want - (float) width.calc_percent(0_px)) > 0.01f) css_w().set_width(css_length(want, css_units_px));
	}

	// rows of the used font; an author height wins
	void el_control::fit_list_height()
	{
		const css_length& height = css().get_height();
		if(!height.is_predefined()) return;

		const font_metrics& fm = css().get_font_metrics();
		float row = std::max(std::round((float) css().get_font_size() * 1.2f), (float) fm.height);
		if(!options().empty()) row += 1;

		float want = row * shown_rows();
		if(css().get_box_sizing() == box_sizing_border_box) want += edges(css(), false);
		css_w().set_height(css_length(want, css_units_px));
	}

	void el_control::fit_select_width()
	{
		const css_length& width = css().get_width();
		if(!css().fitted_width() && (!width.is_predefined() || width.predef() != width_auto)) return;

		auto* container = get_document()->container();
		float want = 0;
		for(const auto& option : options())
		{
			const std::string label = option_label(option);
			if(!label.empty()) want = std::max(want, (float) container->text_width(label.c_str(), css().get_font()));
		}

		want = std::ceil(want);
		if(css().get_appearance() != appearance_none) want += 20;
		if(css().get_box_sizing() == box_sizing_border_box) want += edges(css(), true);

		if(width.is_predefined() || std::abs(want - (float) width.calc_percent(0_px)) > 0.01f)
		{
			css_w().fit_width(css_length(want, css_units_px));
		}
	}

	// The box of the shown option. Chrome gives it no line gap and ignores line-height, unless appearance is none.
	void el_control::fit_select_text()
	{
		const bool plain = css().get_appearance() == appearance_none;
		const font_metrics& fm = css().get_font_metrics();
		const pixel_t line = plain ? css().line_height().computed_value : fm.height - fm.content_inset_top - fm.content_inset_bottom;

		for(const auto& child : m_children)
		{
			if(child->tag() != __tag_field_text_) continue;

			const bool was_plain = child->css().get_margins().top.val() == 0;
			const float was_line = (float) child->css().line_height().computed_value;
			const auto box = std::dynamic_pointer_cast<html_tag>(child);
			if(!box || (was_plain == plain && std::abs(was_line - (float) line) < 0.01f)) return;

			box->update_presentational_hint(_margin_, plain ? "0" : "1px 0");
			box->update_presentational_hint(_margin_inline_start_, plain ? "0" : "4px");
			box->update_presentational_hint(_margin_inline_end_, plain ? "0" : "16px");
			box->update_presentational_hint(_line_height_, std::to_string((float) line) + "px");
			box->refresh_styles();
			box->compute_styles();
			return;
		}
	}

	void el_control::fit_field_width()
	{
		if(css().get_field_sizing() != field_sizing_content)
		{
			return;
		}

		std::string text = m_value.empty() ? get_attr("placeholder", "") : m_value;
		pixel_t width = text.empty() ? 0_px : get_document()->container()->text_width(text.c_str(), css().get_font());
		css_w().set_width(css_length(static_cast<float>(width), css_units_px));
	}

	// rows is the height of the content. As the height property it was the height of the border box under
	// box-sizing: border-box, less by the padding than the text box inside, which is rows tall: an empty <textarea>
	// had a scrollbar.
	void el_control::fit_rows_height()
	{
		if(!multi_line() || css().get_box_sizing() != box_sizing_border_box || !from_presentational_hint(_height_)) return;

		const css_length& height = css().get_height();
		if(height.is_predefined() || height.has_percentage()) return;

		const float around = edges(css(), false);
		if(around > 0) css_w().set_height(css_length((float) height.calc_percent(0_px) + around, css_units_px));
	}

	void el_control::mark_user_changed(bool on)
	{
		if(m_user_changed == on) return;

		m_user_changed = on;
		if(auto doc = get_document())
		{
			doc->pseudo_class_changed(shared_from_this(), _user_valid_);
			doc->pseudo_class_changed(shared_from_this(), _user_invalid_);
		}
	}

	void el_control::notify(const char* type)
	{
		if(!strcmp(type, "change")) mark_user_changed();

		auto doc = get_document();
		if(doc && doc->container()) doc->container()->on_control_event(shared_from_this(), type);
	}

	// a radio group is the same name, the same form owner and the same tree, in a document or not
	static std::vector<std::shared_ptr<el_control>> checked_group_radios(const el_control* ctl)
	{
		std::vector<std::shared_ptr<el_control>> ret;
		const char* name = ctl->get_attr("name");
		if(ctl->type() != "radio" || !name || !*name) return ret;

		const element* top = ctl;
		while(const element* up = top->parent_ptr())
			top = up;

		const auto owner = ctl->form();
		const int scope = ctl->tree_scope();

		auto look = [&](auto& self, const element* from) -> void
		{
			for(const auto& child : from->children())
			{
				if(const html_tag* tag = child->tag() == _input_ ? child->as_html_tag() : nullptr)
				{
					if(tag == ctl || !tag->checked() || strcmp(name, tag->get_attr("name", "")) != 0) continue;

					auto radio = std::dynamic_pointer_cast<el_control>(child);
					if(radio && radio->type() == "radio" && radio->tree_scope() == scope && radio->form() == owner) ret.push_back(radio);
				}
				else
				{
					self(self, child.get());
				}
			}
		};
		look(look, top);

		return ret;
	}

	elements_list el_control::uncheck_group()
	{
		elements_list ret;
		for(const auto& radio : checked_group_radios(this))
		{
			radio->m_checked = false;
			ret.push_back(radio);
		}

		return ret;
	}

	elements_list el_control::change_checked(bool on)
	{
		elements_list ret;
		if(on) ret = uncheck_group();

		m_checked_dirty = true;
		if(m_checked != on)
		{
			m_checked = on;
			ret.push_back(shared_from_this());
		}

		return ret;
	}

	void el_control::set_checked(bool checked, bool notify_scripts)
	{
		const bool was = m_checked;
		auto doc = get_document();
		for(const auto& el : change_checked(checked))
		{
			if(doc) doc->attribute_changed(el, "checked", "", "");
		}

		if(notify_scripts && was != checked)
		{
			notify("input");
			notify("change");
		}
	}

	el_control::activation el_control::begin_activation()
	{
		activation state;
		state.was_checked = checked();

		auto others = checked_group_radios(this);
		if(!others.empty()) state.was_radio = others.back();

		set_checked(type() == "radio" ? true : !state.was_checked, false);
		return state;
	}

	void el_control::end_activation(const activation& state, bool cancelled)
	{
		if(cancelled)
		{
			set_checked(state.was_checked, false);
			if(auto radio = dynamic_cast<el_control*>(state.was_radio.get())) radio->set_checked(true, false);
			return;
		}

		if(checked() != state.was_checked)
		{
			notify("input");
			notify("change");
		}
	}

	static void collect_options(const element* el, elements_list& out)
	{
		for(const auto& child : el->children())
		{
			if(child->tag() == _option_)
				out.push_back(child);
			else if(child->tag() != _select_)
				collect_options(child.get(), out);
		}
	}

	static el_option* option_of(const element::ptr& el)
	{
		return dynamic_cast<el_option*>(el.get());
	}

	elements_list el_control::options() const
	{
		elements_list ret;
		if(is_select()) collect_options(this, ret);
		return ret;
	}

	int el_control::selected_index() const
	{
		int index = 0;
		for(const auto& el : options())
		{
			const auto option = option_of(el);
			if(option && option->m_selected) return index;

			index++;
		}

		return -1;
	}

	bool el_control::is_list_box() const
	{
		return is_select() && (takes_many() || std::atoi(get_attr("size", "0")) > 1);
	}

	el_option* el_control::chosen() const
	{
		const auto option = m_chosen.lock();
		return option && option->m_selected && option->select() == this ? option.get() : nullptr;
	}

	void el_control::choose(el_option* option, bool alone)
	{
		if(takes_many())
		{
			if(alone)
			{
				for(const auto& el : options())
				{
					if(auto other = option_of(el); other && other != option) other->set_state(false);
				}
			}
		}
		else
		{
			if(auto before = chosen(); before && before != option) before->set_state(false);

			m_chosen.reset();
			if(option) m_chosen = std::static_pointer_cast<el_option>(option->shared_from_this());
		}

		if(option) option->set_state(true);
	}

	void el_control::choose_default()
	{
		if(is_list_box() || chosen()) return;

		for(const auto& el : options())
		{
			auto option = option_of(el);
			if(!option || option->disabled()) continue;

			choose(option, false);
			return;
		}
	}

	void el_control::option_off()
	{
		if(takes_many()) return;

		m_chosen.reset();
		choose_default();
	}

	void el_control::select_kind_changed(const char* name)
	{
		if(!name || (t_strcasecmp(name, "multiple") != 0 && t_strcasecmp(name, "size") != 0)) return;

		m_chosen.reset();
		if(takes_many()) return;

		// of many the first stays
		el_option* first = nullptr;
		for(const auto& el : options())
		{
			auto option = option_of(el);
			if(!option || !option->m_selected) continue;

			if(first)
				option->set_state(false);
			else
				first = option;
		}

		if(first)
			choose(first, false);
		else
			choose_default();

		scroll_later(first);
	}

	void el_control::options_added(element& parent, element& el)
	{
		// the text and the arrow the control shows, a text between two options
		if(el.tag() != _option_ && el.children().empty()) return;

		elements_list added;
		if(el.tag() == _option_)
			added.push_back(el.shared_from_this());
		else
			collect_options(&el, added);

		if(added.empty()) return;

		auto owner = option_of(added.front()) ? option_of(added.front())->select() : dynamic_cast<el_control*>(&parent);
		if(!owner) return;

		for(const auto& one : added)
		{
			auto option = option_of(one);
			if(!option || !option->m_selected) continue;

			owner->choose(option, false);
			owner->scroll_later(option);
		}

		owner->choose_default();
	}

	void el_control::options_removed(element& parent)
	{
		element* el = &parent;
		while(el && el->tag() != _select_)
			el = el->parent_ptr();

		if(auto owner = dynamic_cast<el_control*>(el)) owner->choose_default();
	}

	std::string el_control::option_label(const std::shared_ptr<element>& option)
	{
		if(const char* label = option->get_attr("label"))
		{
			if(*label) return label;
		}

		std::string text;
		option->get_text(text);
		trim(text);

		std::string out;
		bool space = false;
		for(char c : text)
		{
			if(c == ' ' || c == '\t' || c == '\n' || c == '\r')
			{
				space = true;
			}
			else
			{
				if(space && !out.empty()) out += ' ';
				space = false;
				out += c;
			}
		}

		return out;
	}

	void el_control::select_at(int index)
	{
		el_option* option = nullptr;
		el_option* before = nullptr;
		int i = 0;
		for(const auto& el : options())
		{
			el_option* one = option_of(el);
			if(i++ == index) option = one;
			if(!before && one && one->m_selected) before = one;
		}

		scroll_later(option ? option : before);
		choose(option, true);
		if(option) option->m_dirty = true;
	}

	void el_control::select_option(int index, bool notify_scripts)
	{
		const bool same = selected_index() == index;
		select_at(index);

		if(auto doc = get_document()) doc->tell_changed_options();
		rebuild_text();

		if(notify_scripts && !same)
		{
			notify("input");
			notify("change");
		}
	}

	void el_control::refresh_text()
	{
		const bool shown = initialized() || std::any_of(m_children.begin(), m_children.end(),
		                                                [](const element::ptr& child) { return child->tag() == __tag_field_text_; });

		if(shown) rebuild_text();
	}

	void el_control::rebuild_text()
	{
		auto doc = get_document();
		if(!doc || m_rebuilding) return;

		m_text_stale = false;
		m_built_value = m_value;

		struct guard
		{
				bool& flag;

				guard(bool& f) : flag(f) { flag = true; }

				~guard() { flag = false; }
		} busy(m_rebuilding);

		elements_list internal;
		for(const auto& child : m_children)
		{
			if(child->tag() == __tag_field_text_ || child->tag() == __tag_placeholder_)
			{
				internal.push_back(child);
			}
		}

		for(const auto& child : internal)
		{
			removeChild(child);
		}

		doc->add_field_text(shared_from_this());
		// styled with the control
		if(!doc->is_finalized() || !initialized()) return;

		for(const auto& child : m_children)
		{
			if(child->tag() == __tag_field_text_ || child->tag() == __tag_placeholder_)
			{
				if(!child->initialized())
				{
					// Internal elements' hints survive a style reset only if saved.
					if(auto tag = std::dynamic_pointer_cast<html_tag>(child)) tag->save_presentational_hints();
					doc->restyle(child);
				}
			}
		}

		// ::placeholder and ::file-selector-button rules match through the field's own styles
		if(find_placeholder() || find_file_button()) doc->restyle(shared_from_this());

		if(is_select() && !is_list_box())
		{
			fit_select_width();
			fit_select_text();
		}

		if(m_scroll != 0_px)
		{
			if(auto tag = std::dynamic_pointer_cast<html_tag>(text_box()))
			{
				tag->update_presentational_hint(_margin_left_, "-" + std::to_string((float) m_scroll) + "px");
				doc->refresh_style(tag, true);
			}
		}

		doc->children_changed(shared_from_this());
	}

	void el_control::build_stale_text()
	{
		if(!m_text_stale) return;

		m_text_stale = false;
		if(m_built_value != m_value) rebuild_text();
	}

	bool el_control::attribute_changed(const std::string& name)
	{
		bool value = name == "value" && m_tag == _input_ && !m_value_dirty;
		if(value)
		{
			m_value = get_attr("value", "");
			m_caret = m_anchor = m_value.size();
		}

		if(is_range() && (value || name == "min" || name == "max" || name == "step"))
		{
			sanitize_range();
			update_thumb();
			return false;
		}

		if(is_select() && (name == "multiple" || name == "size"))
		{
			refresh_text();
			if(!initialized()) return false;

			if(auto doc = get_document()) doc->restyle(shared_from_this());
			return true;
		}

		if(name == "type") sanitize_range();
		if(!value && name != "type" && name != "placeholder" && name != "rows") return false;

		if(initialized())
		{
			rebuild_text();
			return true;
		}

		// parser-made internal elements are set up when the document is finalized
		auto doc = get_document();
		if(doc && !doc->is_finalized())
		{
			for(const auto& child : m_children)
			{
				if(child->tag() == __tag_field_text_)
				{
					rebuild_text();
					break;
				}
			}
		}

		return false;
	}

	void el_control::reset()
	{
		m_value_dirty = false;
		mark_user_changed(false);

		if(is_checkable())
		{
			set_checked(get_attr("checked") != nullptr, false);
			m_checked_dirty = false;
			return;
		}

		if(is_select())
		{
			const bool many = takes_many();
			el_option* last = nullptr;
			for(const auto& el : options())
			{
				auto option = option_of(el);
				if(!option) continue;

				const bool on = option->get_attr("selected") != nullptr;
				option->m_dirty = false;
				if(on) last = option;
				if(many) option->set_state(on);
			}

			if(!many) choose(last, true);
			choose_default();
			scroll_later(last);

			if(auto doc = get_document()) doc->tell_changed_options();
			if(initialized()) rebuild_text();
			return;
		}

		if(m_tag == _input_)
		{
			m_value = get_attr("value", "");
		}
		else if(m_tag == _textarea_)
		{
			m_value = m_default;
		}

		sanitize_range();
		if(is_range()) update_thumb();

		m_caret = m_anchor = m_value.size();
		m_scroll = 0;
		clear_history();
		if(initialized()) rebuild_text();
	}

	void el_control::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const std::shared_ptr<render_item>& ri)
	{
		html_tag::draw(hdc, x, y, clip, ri);

		if(is_range() && css().get_appearance() != appearance_none && !get_document()->text_mask_mode())
		{
			auto* container = get_document()->container();
			position box = ri->pos();
			box.x += x;
			box.y += y;

			web_color accent = css().get_accent_color();
			if(accent.alpha == 0) accent = web_color(0x00, 0x75, 0xff);
			if(disabled()) accent = web_color(0xc0, 0xc0, 0xc0);

			auto fill = [&](const position& rc, pixel_t radius, const web_color& color)
			{
				background_layer layer;
				layer.border_box = layer.clip_box = layer.origin_box = rc;
				layer.border_radius.top_left_x = layer.border_radius.top_left_y = layer.border_radius.top_right_x =
					layer.border_radius.top_right_y = layer.border_radius.bottom_left_x = layer.border_radius.bottom_left_y =
						layer.border_radius.bottom_right_x = layer.border_radius.bottom_right_y = radius;

				container->draw_solid_fill(hdc, layer, color);
			};

			pixel_t thumb = 16_px;
			pixel_t track = 8_px;
			pixel_t mid = box.y + box.height / 2_px;
			pixel_t left = box.x + (box.width - thumb) * (float) range_fraction();

			fill(position(box.x, mid - track / 2_px, box.width, track), track / 2_px, web_color(0xef, 0xef, 0xef));
			fill(position(box.x, mid - track / 2_px, left - box.x + thumb / 2_px, track), track / 2_px, accent);
			fill(position(left, mid - thumb / 2_px, thumb, thumb), thumb / 2_px, accent);
			return;
		}

		if(m_tag == _input_ && type() == "color" && css().get_appearance() != appearance_none && !get_document()->text_mask_mode())
		{
			position box = ri->pos();
			box.x += x;
			box.y += y;
			draw_color(hdc, box);
			return;
		}

		if(is_select() && !is_list_box() && css().get_appearance() != appearance_none && !get_document()->text_mask_mode())
		{
			position box = ri->pos();
			box.x += x;
			box.y += y;
			draw_select_arrow(hdc, box, ri);
			return;
		}

		if(!is_checkable() || (!checked() && !is_mixed()) || css().get_appearance() == appearance_none) return;
		if(get_document()->text_mask_mode()) return;

		auto* container = get_document()->container();
		position box = ri->pos();
		box.x += x;
		box.y += y;

		web_color white(0xff, 0xff, 0xff);
		if(type() == "radio")
		{
			pixel_t d = std::max(1_px, std::min(box.width, box.height) * 5.0f / 11.0f);
			position dot(box.x + (box.width - d) / 2_px, box.y + (box.height - d) / 2_px, d, d);

			background_layer layer;
			layer.border_box = layer.clip_box = layer.origin_box = dot;
			layer.border_radius.top_left_x = layer.border_radius.top_left_y = layer.border_radius.top_right_x =
				layer.border_radius.top_right_y = layer.border_radius.bottom_left_x = layer.border_radius.bottom_left_y =
					layer.border_radius.bottom_right_x = layer.border_radius.bottom_right_y = d / 2_px;

			container->draw_solid_fill(hdc, layer, white);
			return;
		}

		float k = (float) std::min(box.width, box.height) / 11.0f;
		if(is_mixed())
		{
			background_layer dash;
			dash.border_box = dash.clip_box = dash.origin_box =
				position(box.x + pixel_t(2 * k), box.y + (box.height - pixel_t(2 * k)) / 2_px, box.width - pixel_t(4 * k), pixel_t(2 * k));

			container->draw_solid_fill(hdc, dash, white);
			return;
		}

		// checkmark: right and bottom borders of a 3x7 box rotated 45 degrees
		position mark(box.x + (box.width - pixel_t(5 * k)) / 2_px, box.y, pixel_t(5 * k), pixel_t(9 * k));

		borders b;
		b.right.width = b.bottom.width = pixel_t(2 * k);
		b.right.style = b.bottom.style = border_style_solid;
		b.right.color = b.bottom.color = white;

		float cx = (float) (mark.x + mark.width / 2_px);
		float cy = (float) (mark.y + mark.height / 2_px);
		transform_matrix t =
			transform_matrix::translate(cx, cy) * transform_matrix::rotate(3.14159265358979 / 4) * transform_matrix::translate(-cx, -cy);

		container->push_layer(hdc, 1.0f, &t, false);
		container->draw_borders(hdc, b, mark, false);
		container->pop_layer(hdc);
	}

	// the chosen colour in a frame, 2px from the sides and 4px from the top and the bottom
	void el_control::draw_color(uint_ptr hdc, position box) const
	{
		box.x += 2_px;
		box.y += 4_px;
		box.width -= 4_px;
		box.height -= 8_px;
		if(box.width <= 0_px || box.height <= 0_px) return;

		box.round(device_pixel_ratio());

		unsigned long rgb = 0;
		if(m_value.size() == 7 && m_value[0] == '#') rgb = std::strtoul(m_value.c_str() + 1, nullptr, 16);

		background_layer layer;
		layer.border_box = layer.clip_box = layer.origin_box = box;

		borders frame;
		frame.left.width = 1_px;
		frame.left.style = border_style_solid;
		frame.left.color = web_color(0x77, 0x77, 0x77);
		frame.top = frame.right = frame.bottom = frame.left;

		auto* container = get_document()->container();
		container->draw_solid_fill(hdc, layer, web_color((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff));
		container->draw_borders(hdc, frame, box, false);
	}

	// 10px by 6px in the middle of the last 16px inside the border, whatever the font
	void el_control::draw_select_arrow(uint_ptr hdc, position box, const std::shared_ptr<render_item>& ri) const
	{
		box += ri->get_paddings();
		const float center = css().get_direction() == direction_rtl ? (float) box.x + 8 : (float) (box.x + box.width) - 8;

		box += ri->get_borders();
		box.round(device_pixel_ratio());
		const float top = (float) box.y + std::floor((float) box.height / 2) - 3;

		// the right and bottom borders of a square rotated 45 degrees
		borders b;
		b.right.width = b.bottom.width = 1.77f;
		b.right.style = b.bottom.style = border_style_solid;
		b.right.color = b.bottom.color = css().get_color();

		const float side = 6.54f;
		const float middle = top + 1.625f;
		const position square(center - side / 2, middle - side / 2, side, side);
		transform_matrix t = transform_matrix::translate(center, middle) * transform_matrix::rotate(3.14159265358979 / 4) *
		                     transform_matrix::translate(-center, -middle);

		auto* container = get_document()->container();
		container->push_layer(hdc, 1.0f, &t, false);
		container->draw_borders(hdc, b, square, false);
		container->pop_layer(hdc);
	}

	int el_control::look_state() const
	{
		return (checked() || is_mixed() ? 1 : 0) | (disabled() ? 2 : 0) | (type() == "radio" ? 4 : 0);
	}

	void el_control::style_checkable()
	{
		const int state = look_state();
		const bool on = state & 1;
		const bool off = state & 2;
		const bool radio = state & 4;

		// this element, this copy and the style cache: a style of its own would be kept for nothing
		const document::ptr doc = get_document();
		const std::shared_ptr<css_properties> from = css_shared();
		const bool shared = doc && doc->style_cache_on() && from.use_count() > 2;
		if(shared)
		{
			if(const auto made = doc->find_checkable_style(from.get(), state))
			{
				m_css.share(made);
				return;
			}
		}

		web_color accent = css().get_accent_color();
		if(accent.alpha == 0) accent = web_color(0x00, 0x75, 0xff);

		web_color edge =
			off ? (on ? web_color(0xa0, 0xc4, 0xff) : web_color(0xc0, 0xc0, 0xc0)) : (on ? accent : web_color(0x76, 0x76, 0x76));
		web_color fill =
			off ? (on ? web_color(0xa0, 0xc4, 0xff) : web_color(0xf5, 0xf5, 0xf5)) : (on ? accent : web_color(0xff, 0xff, 0xff));

		css_borders borders = css().get_borders();
		for(css_border* side : {&borders.left, &borders.top, &borders.right, &borders.bottom})
		{
			side->width = css_length(1, css_units_px);
			side->style = border_style_solid;
			side->color = edge;
		}

		css_length radius = radio ? css_length(50, css_units_percentage) : css_length(2, css_units_px);
		borders.radius.top_left_x = borders.radius.top_left_y = radius;
		borders.radius.top_right_x = borders.radius.top_right_y = radius;
		borders.radius.bottom_right_x = borders.radius.bottom_right_y = radius;
		borders.radius.bottom_left_x = borders.radius.bottom_left_y = radius;
		css_w().set_borders(borders);

		background bg = css().get_bg();
		bg.m_color = fill;
		bg.m_image.clear();
		css_w().set_bg(bg);

		css_margins padding;
		padding.left = padding.right = padding.top = padding.bottom = css_length(0, css_units_px);
		css_w().set_padding(padding);

		stand_on_baseline();

		if(shared) doc->keep_checkable_style(from, state, css_shared());
	}

	void el_control::stand_on_baseline()
	{
		if(css().get_vertical_align() != va_baseline) return;

		const css_length& below = css().get_margins().bottom;
		if(!below.is_predefined() && !below.has_percentage())
			css_w().raise_from_baseline(css_length(-(float) below.calc_percent(0_px), css_units_px));
	}

	void el_control::compute_styles(bool recursive)
	{
		html_tag::compute_styles(recursive);
		fit_columns_width();
		fit_field_width();
		fit_rows_height();

		if(is_text_field() && css().get_overflow() == overflow_visible) css_w().clip_text_field(m_tag == _textarea_);

		if(is_checkable() && css().get_appearance() != appearance_none) style_checkable();

		if(is_list_box())
		{
			fit_list_height();
		}
		else if(is_select())
		{
			fit_select_width();
			fit_select_text();
		}
	}

	void el_control::on_click()
	{
		if(disabled()) return;

		auto doc = get_document();
		if(is_checkable())
		{
			set_checked(type() == "radio" ? true : !checked(), true);
		}
		else if(is_select())
		{
			if(!is_list_box() && doc && doc->container()) doc->container()->show_select_popup(shared_from_this());
		}
		else if(m_tag == _input_)
		{
			std::string t = type();
			if(t == "submit" || t == "image")
			{
				if(doc) doc->request_submit(form(), shared_from_this());
			}
			else if(t == "reset")
			{
				if(doc) doc->reset_form(form());
			}
		}

		// no bubbling, so a surrounding <label> can't activate it again
	}
} // namespace yurba::html
