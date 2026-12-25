#include "html.h"
#include "document.h"
#include "el_control.h"
#include "el_text.h"
#include "html_tag.h"
#include "types.h"
#include "render_item.h"
#include "stylesheet.h"
#include "document_internal.h"

namespace yurba::html
{
	void document::add_text_children(const element::ptr& parent, const std::string& text)
	{
		if(text.empty()) return;

		auto el = make_element<el_text>(text, shared_from_this());
		el->use_pieces();
		parent->appendChild(el);
	}

	// the elements inside a form control
	struct document::field_parts
	{
			document& doc;
			const element::ptr& el;
			el_control* ctl;
			const char* placeholder;
			bool has_placeholder;

			std::shared_ptr<html_tag> internal(string_id tag, const std::vector<std::pair<string_id, std::string>>& hints);
			// white-space: pre, which every text field has two boxes of
			std::shared_ptr<html_tag> internal_pre(string_id tag);
			void add_select();
			void add_textarea();
			void add_range();
			void add_file();
			void add_text(const std::string& type, bool is_button);
	};

	// internal elements let ::placeholder style the placeholder
	void document::add_field_text(const element::ptr& el)
	{
		auto ctl = dynamic_cast<el_control*>(el.get());
		if(!ctl) return;

		const char* placeholder = el->get_attr("placeholder");
		bool has_placeholder = placeholder && *placeholder;

		field_parts parts{*this, el, ctl, placeholder, has_placeholder};

		if(ctl->is_select()) return parts.add_select();
		if(ctl->multi_line()) return parts.add_textarea();

		std::string type = ctl->type();
		if(ctl->is_range()) return parts.add_range();
		if(type == "file") return parts.add_file();

		bool is_button = is_one_of(type, "submit", "button", "reset");
		if(!ctl->is_text_field() && !is_button) return;

		parts.add_text(type, is_button);
	}

	std::shared_ptr<html_tag> document::field_parts::internal(string_id tag, const std::vector<std::pair<string_id, std::string>>& hints)
	{
		auto ret = std::make_shared<html_tag>(doc.shared_from_this());
		ret->set_tag_id(tag);

		for(const auto& hint : hints)
		{
			ret->add_presentational_hint(hint.first, hint.second);
		}

		// saved now: innerHTML resets styles before hints would be saved
		ret->save_presentational_hints();
		return ret;
	}

	std::shared_ptr<html_tag> document::field_parts::internal_pre(string_id tag)
	{
		if(!doc.m_pre_hints)
		{
			doc.m_pre_hints = std::make_shared<style>();
			doc.m_pre_hints->add_property(_white_space_, "pre");
		}

		auto ret = make_element<html_tag>(doc.shared_from_this());
		ret->set_tag_id(tag);
		ret->share_presentational_hints(doc.m_pre_hints);
		return ret;
	}

	void document::field_parts::add_select()
	{
		std::string label;
		int index = ctl->selected_index();
		auto options = ctl->options();
		if(index >= 0 && index < (int) options.size())
		{
			auto it = options.begin();
			std::advance(it, index);
			label = el_control::option_label(*it);
		}

		auto box = internal_pre(__tag_field_text_);
		doc.add_text_children(box, label.empty() ? "\xC2\xA0" : label);
		el->appendChild(box);

		// rebuilt when a script changes the options: a styled select with appearance: none has no arrow, and
		// compute_styles, which hides it, does not run again for the select
		const bool no_arrow = el->css().get_appearance() == appearance_none;
		auto arrow = internal(__tag_select_arrow_, {{_display_, no_arrow ? "none" : "inline-block"},
		                                            {_width_, "0"},
		                                            {_height_, "0"},
		                                            {_border_left_, "4px solid transparent"},
		                                            {_border_right_, "4px solid transparent"},
		                                            {_border_top_, "5px solid #444"},
		                                            {_margin_left_, "6px"},
		                                            {_vertical_align_, "middle"}});
		el->appendChild(arrow);
	}

	void document::field_parts::add_textarea()
	{
		// the text children stay for scripts and get no boxes; the internal box shows the value
		ctl->read_default_value();

		int rows = 2;
		if(const char* r = el->get_attr("rows"))
		{
			rows = std::max(1, atoi(r));
		}

		auto box =
			internal(__tag_field_text_, {{_display_, "block"}, {_white_space_, "pre-wrap"}, {_min_height_, std::to_string(rows) + "lh"}});

		if(!ctl->value().empty())
		{
			doc.add_text_children(box, ctl->value());
		}
		else if(has_placeholder)
		{
			auto ph = internal(__tag_placeholder_, {});
			doc.add_text_children(ph, placeholder);
			box->appendChild(ph);
		}

		el->appendChild(box);
		ctl->note_built_text();
	}

	void document::field_parts::add_range()
	{
		// two gaps split the free track length by the value
		double f = ctl->range_fraction();

		auto box = internal(__tag_field_text_, {{_display_, "flex"}, {_align_items_, "center"}, {_width_, "100%"}, {_height_, "100%"}});
		auto track = internal(__tag_slider_track_, {{_display_, "flex"},
		                                            {_flex_, "1 1 0"},
		                                            {_min_width_, "0"},
		                                            {_align_self_, "center"},
		                                            {_align_items_, "flex-start"},
		                                            {_box_sizing_, "border-box"}});

		auto gap = [&](double grow)
		{
			return internal(
				__tag_slider_gap_,
				{{_display_, "block"}, {_flex_grow_, std::to_string(grow)}, {_flex_shrink_, "1"}, {_flex_basis_, "0"}, {_min_width_, "0"}});
		};

		auto thumb = internal(__tag_slider_thumb_, {{_display_, "block"}, {_box_sizing_, "border-box"}, {_flex_shrink_, "0"}});

		track->appendChild(gap(f));
		track->appendChild(thumb);
		track->appendChild(gap(1 - f));
		box->appendChild(track);
		el->appendChild(box);
	}

	void document::field_parts::add_file()
	{
		bool multiple = el->get_attr("multiple") != nullptr;
		auto box = internal_pre(__tag_field_text_);
		auto button = internal(__tag_field_text_, {{_display_, "inline-block"},
		                                           {_border_, "1px solid #767676"},
		                                           {_border_radius_, "2px"},
		                                           {_padding_, "1px 6px"},
		                                           {_background_color_, "#efefef"},
		                                           {_margin_right_, "4px"}});

		doc.add_text_children(button, multiple ? "Выберите файлы" : "Выберите файл");
		box->appendChild(button);

		std::string label = ctl->value();
		if(label.empty())
		{
			label = multiple ? "Файлы не выбраны" : "Файл не выбран";
		}

		doc.add_text_children(box, label);
		el->appendChild(box);
	}

	void document::field_parts::add_text(const std::string& type, bool is_button)
	{
		std::string text;
		if(is_button)
		{
			text = el->get_attr("value", "");
			if(text.empty() && !el->get_attr("value")) text = type == "reset" ? "Reset" : (type == "submit" ? "Submit" : "");
		}
		else if(ctl->is_password())
		{
			for(unsigned char ch : ctl->value())
			{
				if((ch & 0xC0) != 0x80) text += "\xE2\x80\xA2";
			}
		}
		else
		{
			text = ctl->value();
		}

		auto box = internal_pre(__tag_field_text_);
		if(!text.empty())
		{
			doc.add_text_children(box, text);
		}
		else
		{
			// a no-break space keeps the line height
			auto ph = internal_pre(__tag_placeholder_);
			doc.add_text_children(ph, has_placeholder ? placeholder : "\xC2\xA0");
			box->appendChild(ph);
		}

		el->appendChild(box);
		ctl->note_built_text();
	}
} // namespace yurba::html
