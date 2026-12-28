#include "html.h"
#include "css_properties.h"
#include "document.h"
#include "html_tag.h"
#include "document_container.h"
#include <cmath>
#include "css_properties_internal.h"

namespace yurba::html
{
	static const html::pixel_t font_size_table[8][7] = {
		{9_px, 9_px, 9_px, 9_px, 11_px, 14_px, 18_px},    {9_px, 9_px, 9_px, 10_px, 12_px, 15_px, 20_px},
		{9_px, 9_px, 9_px, 11_px, 13_px, 17_px, 22_px},   {9_px, 9_px, 10_px, 12_px, 14_px, 18_px, 24_px},
		{9_px, 9_px, 10_px, 13_px, 16_px, 20_px, 26_px},  {9_px, 9_px, 11_px, 14_px, 17_px, 21_px, 28_px},
		{9_px, 10_px, 12_px, 15_px, 17_px, 23_px, 30_px}, {9_px, 10_px, 13_px, 16_px, 18_px, 24_px, 32_px}};

	int font_script_of_lang(const char* lang)
	{
		std::string l = lang ? lang : "";
		for(auto& c : l)
			c = static_cast<char>(c == '_' ? '-' : tolower(static_cast<unsigned char>(c)));

		std::string primary = l.substr(0, l.find('-'));
		auto has = [&](const char* s)
		{
			return l.contains(s);
		};

		if(primary == "ar" || primary == "fa" || primary == "ur" || primary == "ps" || primary == "ckb" || primary == "sd" ||
		   primary == "ug" || has("-arab"))
			return font_script_arabic;
		if(primary == "he" || primary == "iw" || primary == "yi") return font_script_hebrew;
		if(primary == "ja") return font_script_japanese;
		if(primary == "ko") return font_script_korean;
		if(primary == "zh" || primary == "yue")
		{
			if(has("hant") || has("-tw") || has("-hk") || has("-mo") || primary == "yue") return font_script_traditional_chinese;
			return font_script_simplified_chinese;
		}

		return font_script_none;
	}

	static pixel_t keyword_font_size(const css_length& sz, pixel_t doc_font_size, pixel_t parent_sz)
	{
		int idx_in_table = round_f(doc_font_size.value() - 9);
		if(idx_in_table >= 0 && idx_in_table <= 7)
		{
			if(sz.predef() >= font_size_xx_small && sz.predef() <= font_size_xx_large)
			{
				return font_size_table[idx_in_table][sz.predef()];
			}
			else if(sz.predef() == font_size_smaller)
			{
				return parent_sz / 1.2_px;
			}
			else if(sz.predef() == font_size_larger)
			{
				return parent_sz * 1.2_px;
			}
			else
			{
				return parent_sz;
			}
		}
		else
		{
			switch(sz.predef())
			{
			case font_size_xx_small:
				return doc_font_size * 3_px / 5_px;

			case font_size_x_small:
				return doc_font_size * 3_px / 4_px;

			case font_size_small:
				return doc_font_size * 8_px / 9_px;

			case font_size_medium:
				return doc_font_size;

			case font_size_large:
				return doc_font_size * 6_px / 5_px;

			case font_size_x_large:
				return doc_font_size * 3_px / 2_px;

			case font_size_xx_large:
				return doc_font_size * 2_px;

			case font_size_smaller:
				return parent_sz / 1.2_px;

			case font_size_larger:
				return parent_sz * 1.2_px;

			default:
				return parent_sz;
			}
		}
	}

	// Chrome has a default size of 13px for font-family: monospace, and that name alone
	static bool is_monospace(const std::string& family)
	{
		return family == "monospace";
	}

	static pixel_t monospace_keyword_size(int keyword, pixel_t doc_font_size)
	{
		static constexpr float sizes[] = {9, 10, 12, 13, 16, 20, 26};
		return pixel_t(sizes[keyword - font_size_xx_small]) * doc_font_size / 16_px;
	}

	// the family is computed already
	pixel_t css_properties::compute_font_size(const html_tag* el, const document::ptr& doc)
	{
		css_length sz =
			el->get_property<css_length>(_font_size_, true, css_length::predef_value(font_size_medium), goffset(text, m_font_size));

		pixel_t parent_sz = 0_px;
		pixel_t doc_font_size = doc->container()->get_default_font_size();
		element::ptr el_parent = el->parent();
		if(el_parent)
		{
			parent_sz = el_parent->css().get_font_size();
		}
		else
		{
			parent_sz = doc_font_size;
		}

		pixel_t font_size = parent_sz;

		// rem in the root's own font-size uses the initial font size
		if(!el_parent)
		{
			g_text().m_font_size = doc_font_size;
		}

		if(sz.is_predefined())
		{
			font_size = keyword_font_size(sz, doc_font_size, parent_sz);
		}
		else if(sz.units() == css_units_percentage)
		{
			font_size = sz.calc_percent(parent_sz);
		}
		else
		{
			// em, ex and ch are the parent's here
			font_metrics fm = el_parent ? el_parent->css().get_font_metrics() : metrics_for_size(parent_sz);
			fm.font_size = parent_sz;
			font_size = doc->to_pixels(sz, fm, parent_sz);
		}

		// sizes relative to the already zoomed parent take only the own zoom
		if(m_zoom != 1 || m_zoom_own != 1)
		{
			if(sz.is_predefined())
			{
				bool relative = sz.predef() == font_size_smaller || sz.predef() == font_size_larger || sz.predef() > font_size_xx_large;
				font_size = font_size * pixel_t(relative ? m_zoom_own : m_zoom);
			}
			else if(sz.units() == css_units_percentage || sz.units() == css_units_em || sz.units() == css_units_ex ||
			        sz.units() == css_units_ch)
			{
				font_size = font_size * pixel_t(m_zoom_own);
			}
		}

		const bool mono = is_monospace(g_text().m_font_family);
		const bool parent_mono = el_parent && is_monospace(el_parent->css().g_text().m_font_family);
		const int parent_kind = el_parent ? el_parent->css().g_text().m_font_size_kind : (int) font_size_medium;
		const pixel_t family_change = mono == parent_mono ? 1_px : mono ? 13_px / 16_px : 16_px / 13_px;

		auto keyword_size = [&](int keyword)
		{
			const pixel_t size = mono ? monospace_keyword_size(keyword, doc_font_size)
			                          : keyword_font_size(css_length::predef_value(keyword), doc_font_size, parent_sz);
			return size * pixel_t(m_zoom);
		};

		int kind = font_size_kind_absolute;
		if(el_parent && !el->cascaded_property(_font_size_).is<css_length>())
		{
			kind = parent_kind;
			if(mono != parent_mono)
			{
				if(kind >= 0)
					font_size = keyword_size(kind);
				else if(kind == font_size_kind_relative)
					font_size = font_size * family_change;
			}
		}
		else if(sz.is_predefined() && sz.predef() >= font_size_xx_small && sz.predef() <= font_size_xx_large)
		{
			kind = sz.predef();
			if(mono) font_size = keyword_size(kind);
		}
		else if(!sz.calc() && (sz.is_predefined() || is_one_of(sz.units(), css_units_percentage, css_units_em, css_units_ex, css_units_ch)))
		{
			if(parent_kind != font_size_kind_absolute)
			{
				kind = font_size_kind_relative;
				font_size = font_size * family_change;
			}
		}
		g_text().m_font_size_kind = kind;

		// Chrome's largest font
		font_size = std::min(font_size.value(), 10000.0f);

		g_text().m_font_size = static_cast<float>(font_size);
		return font_size;
	}

	void css_properties::compute_text_decoration(const html_tag* el, const document::ptr& doc)
	{
		auto& paint = g_paint();
		paint.m_text_decoration_line =
			el->get_property<int>(_text_decoration_line_, false, text_decoration_line_none, goffset(paint, m_text_decoration_line));
		paint.m_text_decoration_thickness = css_length::predef_value(text_decoration_thickness_auto);
		paint.m_text_decoration_style = text_decoration_style_solid;
		paint.m_text_decoration_color = web_color::current_color;

		if(paint.m_text_decoration_line & ~text_decoration_line_blink)
		{
			css_length& thickness = paint.m_text_decoration_thickness;
			thickness =
				el->get_property<css_length>(_text_decoration_thickness_, false, thickness, goffset(paint, m_text_decoration_thickness));
			if(!thickness.is_predefined())
			{
				if(thickness.units() != css_units_percentage) doc->cvt_units(thickness, g_text().m_font_metrics, 0_px);
				thickness = css_length((float) thickness.calc_percent(get_font_size()), css_units_px);
			}

			paint.m_text_decoration_style = static_cast<text_decoration_style>(el->get_property<int>(
				_text_decoration_style_, false, text_decoration_style_solid, goffset(paint, m_text_decoration_style)));
			paint.m_text_decoration_color = el->get_property<web_color>(_text_decoration_color_, false, web_color::current_color,
			                                                            goffset(paint, m_text_decoration_color))
			                                    .for_scheme(g_text().m_dark_scheme);
		}

		const auto parent = el->parent();
		refresh_text_decorations(doc.get(), parent ? &parent->css() : nullptr);
	}

	void css_properties::refresh_text_decorations(document* doc, const css_properties* parent)
	{
		const bool gets_outer =
			!is_one_of(m_display, display_inline_block, display_inline_table, display_inline_flex, display_inline_grid) &&
			m_float == float_none && !is_one_of(m_el_position, element_position_absolute, element_position_fixed);

		text_decorations list;
		if(gets_outer && parent && parent->get_text_decorations())
			list = pass_text_decorations(parent->get_text_decorations(), parent->current_decoration_color(), baseline_above(*parent));

		if(g_paint().m_text_decoration_line & ~text_decoration_line_blink) list = own_text_decoration(doc, list);
		g_paint().m_text_decorations = std::move(list);
	}

	// how far the baseline is above the parent's
	float css_properties::baseline_above(const css_properties& parent) const
	{
		if(m_display != display_inline) return 0;

		switch(m_vertical_align)
		{
		case va_super:
			return parent.get_font_metrics().super_shift.value();

		case va_sub:
			return -parent.get_font_metrics().sub_shift.value();

		case va_length:
			return m_va_shift.calc_percent(line_height().computed_value).value();

		default:
			return 0;
		}
	}

	// the computed properties and the font's metrics as the lines to draw; the numbers are Blink's
	text_decorations css_properties::own_text_decoration(document* doc, const text_decorations& outer) const
	{
		const auto& paint = g_paint();
		const font_metrics& fm = g_text().m_font_metrics;
		const css_length& thickness = paint.m_text_decoration_thickness;
		const css_length& offset = g_ext().m_extra.text_underline_offset;
		const double dpr = doc && doc->container() ? doc->container()->device_pixel_ratio() : 1;

		double thick = get_font_size().value() * dpr / 10;
		if(!thickness.is_predefined())
			thick = std::floor(thickness.val() * dpr + 0.5);
		else if(thickness.predef() == text_decoration_thickness_from_font && fm.underline_thickness > 0_px)
			thick = fm.underline_thickness.value() * dpr;
		thick = std::max(1.0, thick);

		const double away = offset.is_predefined() ? 0 : offset.val() * dpr;
		double underline = std::ceil(thick / 2);
		if(g_ext().m_extra.text_underline_position & 1)
			underline = std::floor(fm.em_descent.value() * dpr + away) + 1;
		else if(!offset.is_predefined())
			underline = away;

		auto own = std::make_shared<text_decoration>();
		own->line = paint.m_text_decoration_line & ~text_decoration_line_blink;
		own->style = paint.m_text_decoration_style;
		own->color = paint.m_text_decoration_color;
		own->thickness = static_cast<float>(thick / dpr);
		own->solid_thickness = static_cast<float>(std::floor(thick) / dpr);
		own->underline = static_cast<float>(underline / dpr);
		own->ascent = (fm.ascent - fm.content_inset_top).value();
		own->outer = outer;
		return own;
	}

	web_color css_properties::current_decoration_color() const
	{
		const auto& text = g_text();
		if(!text.m_text_stroke_width.is_predefined() && text.m_text_stroke_width.val() > 0)
		{
			const web_color stroke = text.m_text_stroke_color.is_current_color ? text.m_color : text.m_text_stroke_color;
			if(stroke.alpha != 0) return stroke;
		}
		return text.m_text_fill_color.is_current_color ? text.m_color : text.m_text_fill_color;
	}

	void css_properties::compute_text_emphasis(const html_tag* el)
	{
		g_text().m_text_emphasis_style =
			el->get_property<std::string>(_text_emphasis_style_, true, "", goffset(text, m_text_emphasis_style));
		g_text().m_text_emphasis_position =
			el->get_property<int>(_text_emphasis_position_, true, text_emphasis_position_over, goffset(text, m_text_emphasis_position));
		g_text().m_text_emphasis_color =
			get_color_property(el, _text_emphasis_color_, true, web_color::current_color, goffset(text, m_text_emphasis_color));
	}

	void css_properties::compute_font_weight(const html_tag* el)
	{
		if(!g_text().m_font_weight.is_predefined()) return;

		// the root inherits the initial weight
		const int inherited = el->parent() ? static_cast<int>(el->parent()->css().g_text().m_font_weight.val()) : 400;
		switch(g_text().m_font_weight.predef())
		{
		case font_weight_bold:
			g_text().m_font_weight = 700;
			break;

		case font_weight_bolder:
			if(inherited < 400)
				g_text().m_font_weight = 400;
			else if(inherited < 600)
				g_text().m_font_weight = 700;
			else
				g_text().m_font_weight = 900;
			break;

		case font_weight_lighter:
			if(inherited < 600)
				g_text().m_font_weight = 100;
			else if(inherited < 800)
				g_text().m_font_weight = 400;
			else
				g_text().m_font_weight = 700;
			break;

		default:
			g_text().m_font_weight = 400;
			break;
		}
	}

	// computed as px so children inherit px
	void css_properties::compute_spacing(const html_tag* el, const document::ptr& doc, pixel_t font_size)
	{
		g_text().m_letter_spacing =
			el->get_property<css_length>(_letter_spacing_, true, css_length(0, css_units_px), goffset(text, m_letter_spacing));
		if(g_text().m_letter_spacing.is_predefined())
		{
			g_text().m_letter_spacing = css_length(0, css_units_px);
		}
		else
		{
			doc->cvt_units(g_text().m_letter_spacing, metrics_for_size(font_size), 0_px);
			g_text().m_letter_spacing =
				css_length(static_cast<float>(g_text().m_letter_spacing.calc_percent(font_size).value()), css_units_px);
		}

		g_text().m_word_spacing =
			el->get_property<css_length>(_word_spacing_, true, css_length(0, css_units_px), goffset(text, m_word_spacing));
		if(g_text().m_word_spacing.is_predefined())
		{
			g_text().m_word_spacing = css_length(0, css_units_px);
		}
		else
		{
			doc->cvt_units(g_text().m_word_spacing, metrics_for_size(font_size), 0_px);
			g_text().m_word_spacing = css_length(static_cast<float>(g_text().m_word_spacing.calc_percent(font_size).value()), css_units_px);
		}
	}

	void css_properties::compute_columns(const html_tag* el, const document::ptr& doc, pixel_t font_size)
	{
		css_length count =
			el->get_property<css_length>(_column_count_, false, css_length::predef_value(0), goffset(rare, m_column_count_value));
		g_rare().m_column_count_value = count;
		g_rare().m_column_count = count.is_predefined() ? 0 : std::max(1, (int) std::min(1000.0f, count.val()));

		g_rare().m_column_width =
			el->get_property<css_length>(_column_width_, false, css_length::predef_value(0), goffset(rare, m_column_width));

		font_metrics fm = metrics_for_size(font_size);
		doc->cvt_units(g_rare().m_column_width, fm, 0_px);

		g_rare().m_column_fill = el->get_property<int>(_column_fill_, false, column_fill_balance, goffset(rare, m_column_fill));
		g_rare().m_column_span = el->get_property<int>(_column_span_, false, column_span_none, goffset(rare, m_column_span));
		g_rare().m_break_inside = el->get_property<int>(_break_inside_, false, break_inside_auto, goffset(rare, m_break_inside));
		g_rare().m_break_before = el->get_property<int>(_break_before_, false, break_between_auto, goffset(rare, m_break_before));
		g_rare().m_break_after = el->get_property<int>(_break_after_, false, break_between_auto, goffset(rare, m_break_after));

		g_rare().m_column_rule_style =
			el->get_property<int>(_column_rule_style_, false, border_style_none, goffset(rare, m_column_rule_style));
		g_rare().m_column_rule_color =
			el->get_property<web_color>(_column_rule_color_, false, web_color::current_color, goffset(rare, m_column_rule_color))
				.for_scheme(g_text().m_dark_scheme);
		g_rare().m_column_rule_width = el->get_property<css_length>(
			_column_rule_width_, false, css_length(border_width_medium_value, css_units_px), goffset(rare, m_column_rule_width));
		snap_border_width(g_rare().m_column_rule_width, doc);

		if(is_multicol())
		{
			css_length gap = el->get_property<css_length>(_column_gap_, false, css_length::predef_value(0), offset(m_column_gap));
			if(gap.is_predefined()) gap = css_length(1, css_units_em);
			doc->cvt_units(gap, fm, 0_px);
			g_rare().m_multicol_gap = gap;
		}
	}

	void css_properties::compute_font(const html_tag* el, const document::ptr& doc)
	{
		g_text().m_font_family =
			el->get_property<std::string>(_font_family_, true, doc->container()->get_default_font_name(), goffset(text, m_font_family));
		const pixel_t font_size = compute_font_size(el, doc);

		g_text().m_font_weight =
			el->get_property<css_length>(_font_weight_, true, css_length::predef_value(font_weight_normal), goffset(text, m_font_weight));
		g_text().m_font_style =
			static_cast<font_style>(el->get_property<int>(_font_style_, true, font_style_normal, goffset(text, m_font_style)));

		compute_text_emphasis(el);
		compute_font_weight(el);
		compute_spacing(el, doc, font_size);

		g_paint().m_outline_width = el->get_property<css_length>(
			_outline_width_, false, css_length(border_width_medium_value, css_units_px), goffset(paint, m_outline_width));
		snap_border_width(g_paint().m_outline_width, doc);

		g_paint().m_outline_offset =
			el->get_property<css_length>(_outline_offset_, false, css_length(0, css_units_px), goffset(paint, m_outline_offset));
		doc->cvt_units(g_paint().m_outline_offset, metrics_for_size(font_size), 0_px);
		g_paint().m_outline_offset =
			css_length(static_cast<float>(snap_to_device(g_paint().m_outline_offset.calc_percent(font_size).value(), doc)), css_units_px);

		compute_columns(el, doc, font_size);

		g_text().m_font_variation_settings =
			el->get_property<std::string>(_font_variation_settings_, true, "", goffset(text, m_font_variation_settings));

		const char* lang = el->get_attr("lang");
		if(!lang) lang = el->get_attr("xml:lang");

		if(lang)
			g_text().m_lang_script = font_script_of_lang(lang);
		else if(auto p = el->parent())
			g_text().m_lang_script = p->css().get_lang_script();
		else
			g_text().m_lang_script = font_script_none;

		compute_font_extra(el, doc);
		g_text().m_font = doc->get_font(font_descr(), &g_text().m_font_metrics);
	}

	bool css_properties::refresh_font(document* doc)
	{
		font_metrics fm;
		uint_ptr font = doc->get_font(font_descr(), &fm);
		if(font == g_text().m_font) return false;

		g_text().m_font = font;
		g_text().m_font_metrics = fm;
		if(g_text().m_line_height.css_value.is_predefined()) g_text().m_line_height.computed_value = fm.height;
		return true;
	}

	font_description css_properties::font_descr() const
	{
		font_description descr;
		descr.family = g_text().m_font_family;
		descr.script = g_text().m_lang_script;
		descr.size = get_font_size().value();
		descr.style = g_text().m_font_style;
		descr.weight = static_cast<int>(g_text().m_font_weight.val());
		descr.emphasis_style = g_text().m_text_emphasis_style;
		descr.emphasis_color = g_text().m_text_emphasis_color;
		descr.emphasis_position = g_text().m_text_emphasis_position;
		descr.letter_spacing = g_text().m_letter_spacing.val();
		descr.word_spacing = g_text().m_word_spacing.val();
		descr.variation_settings = g_text().m_font_variation_settings;
		descr.features = g_ext().m_extra.font_features;

		{
			static const float widths[] = {50, 62.5f, 75, 87.5f, 100, 112.5f, 125, 150, 200};
			float best = 1e9f;
			for(int i = 0; i < 9; i++)
			{
				float d = std::abs(g_ext().m_extra.font_stretch - widths[i]);
				if(d < best)
				{
					best = d;
					descr.stretch = i + 1;
				}
			}
		}

		descr.synthesis = (g_ext().m_extra.font_synthesis_weight == 0 ? 1 : 0) | (g_ext().m_extra.font_synthesis_style == 0 ? 2 : 0);
		return descr;
	}

	static void set_font_features(css_extra& x, bool letter_spacing)
	{
		std::map<std::string, int> f;

		// letter spacing turns off optional ligatures
		if(letter_spacing)
		{
			f["liga"] = f["clig"] = f["dlig"] = f["hlig"] = 0;
		}

		// optimizeSpeed: matches Chrome
		if(x.text_rendering == 1)
		{
			f["kern"] = 0;
			f["liga"] = f["clig"] = 0;
		}

		if(x.font_kerning == 2) f["kern"] = 0;
		if(x.font_kerning == 1) f["kern"] = 1;

		const int lig = x.font_variant_ligatures;
		if(lig == 256)
		{
			f["liga"] = f["clig"] = f["dlig"] = f["hlig"] = f["calt"] = 0;
		}
		else
		{
			if(lig & 1) f["liga"] = f["clig"] = 1;
			if(lig & 2) f["liga"] = f["clig"] = 0;
			if(lig & 4) f["dlig"] = 1;
			if(lig & 8) f["dlig"] = 0;
			if(lig & 16) f["hlig"] = 1;
			if(lig & 32) f["hlig"] = 0;
			if(lig & 64) f["calt"] = 1;
			if(lig & 128) f["calt"] = 0;
		}

		static const char* numeric[] = {"lnum", "onum", "pnum", "tnum", "frac", "afrc", "ordn", "zero"};
		for(int i = 0; i < 8; i++)
		{
			if(x.font_variant_numeric & (1 << i)) f[numeric[i]] = 1;
		}

		static const char* east_variant[] = {"", "jp78", "jp83", "jp90", "jp04", "smpl", "trad"};
		if(int v = x.font_variant_east_asian & 7) f[east_variant[v]] = 1;
		if(x.font_variant_east_asian & 8) f["fwid"] = 1;
		if(x.font_variant_east_asian & 16) f["pwid"] = 1;
		if(x.font_variant_east_asian & 32) f["ruby"] = 1;

		switch(x.font_variant_caps)
		{
		case 1:
			f["smcp"] = 1;
			break;

		case 2:
			f["smcp"] = f["c2sc"] = 1;
			break;

		case 3:
			f["pcap"] = 1;
			break;

		case 4:
			f["pcap"] = f["c2pc"] = 1;
			break;

		case 5:
			f["unic"] = 1;
			break;

		case 6:
			f["titl"] = 1;
			break;

		default:
			break;
		}

		if(x.font_variant_position == 1) f["subs"] = 1;
		if(x.font_variant_position == 2) f["sups"] = 1;
		if(x.font_variant_alternates.contains("historical-forms")) f["hist"] = 1;

		// stored as "tag=value,..."
		for(size_t pos = 0; pos < x.font_feature_settings.size();)
		{
			size_t end = x.font_feature_settings.find(',', pos);
			if(end == std::string::npos) end = x.font_feature_settings.size();
			std::string item = x.font_feature_settings.substr(pos, end - pos);

			size_t eq = item.find('=');
			if(eq == 4) f[item.substr(0, 4)] = atoi(item.c_str() + 5);
			pos = end + 1;
		}

		x.font_features.clear();
		for(const auto& [tag, v] : f)
		{
			if(!x.font_features.empty()) x.font_features += ",";
			x.font_features += tag + "=" + std::to_string(v);
		}
	}

	void css_properties::compute_font_extra(const html_tag* el, const document::ptr& doc)
	{
		css_extra& x = g_ext().m_extra;
		css_extra defaults;

#define EXTRA(member) (goffset(ext, m_extra) + offsetof(css_extra, member))

		x.text_underline_offset =
			el->get_property<css_length>(_text_underline_offset_, true, css_length::predef_value(0), EXTRA(text_underline_offset));
		if(!x.text_underline_offset.is_predefined())
		{
			// a percentage is of 1em; inherited as px
			doc->cvt_units(x.text_underline_offset, metrics_for_size(get_font_size()), 0_px);
			x.text_underline_offset = css_length((float) x.text_underline_offset.calc_percent(get_font_size()), css_units_px);
		}

		x.text_underline_position = el->get_property<int>(_text_underline_position_, true, 0, EXTRA(text_underline_position));
		x.font_feature_settings = el->get_property<std::string>(_font_feature_settings_, true, "", EXTRA(font_feature_settings));
		x.font_variant_ligatures = el->get_property<int>(_font_variant_ligatures_, true, 0, EXTRA(font_variant_ligatures));
		x.font_variant_numeric = el->get_property<int>(_font_variant_numeric_, true, 0, EXTRA(font_variant_numeric));
		x.font_variant_east_asian = el->get_property<int>(_font_variant_east_asian_, true, 0, EXTRA(font_variant_east_asian));
		x.font_variant_caps = el->get_property<int>(_font_variant_caps_, true, 0, EXTRA(font_variant_caps));
		x.font_variant_position = el->get_property<int>(_font_variant_position_, true, 0, EXTRA(font_variant_position));
		x.font_variant_emoji = el->get_property<int>(_font_variant_emoji_, true, 0, EXTRA(font_variant_emoji));
		x.font_variant_alternates = el->get_property<std::string>(_font_variant_alternates_, true, defaults.font_variant_alternates,
		                                                          EXTRA(font_variant_alternates));
		x.font_kerning = el->get_property<int>(_font_kerning_, true, 0, EXTRA(font_kerning));
		x.font_optical_sizing = el->get_property<int>(_font_optical_sizing_, true, 0, EXTRA(font_optical_sizing));
		x.font_synthesis_weight = el->get_property<int>(_font_synthesis_weight_, true, 0, EXTRA(font_synthesis_weight));
		x.font_synthesis_style = el->get_property<int>(_font_synthesis_style_, true, 0, EXTRA(font_synthesis_style));
		x.font_synthesis_small_caps = el->get_property<int>(_font_synthesis_small_caps_, true, 0, EXTRA(font_synthesis_small_caps));
		x.font_stretch = el->get_property<float>(_font_stretch_, true, 100.0f, EXTRA(font_stretch));
		x.text_rendering = el->get_property<int>(_text_rendering_, true, 0, EXTRA(text_rendering));
#undef EXTRA

		// css-fonts-4 feature precedence: properties first, then font-feature-settings
		set_font_features(x, g_text().m_letter_spacing.val() != 0);
	}
} // namespace yurba::html
