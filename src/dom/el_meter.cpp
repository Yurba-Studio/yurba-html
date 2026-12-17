#include "html.h"
#include "el_meter.h"
#include "document.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace yurba::html
{
    namespace
    {
        // An internal box. The native fill of a <progress> takes accent-color, which it inherits, once its style is
        // computed: hints can't name it, and the box is restyled alone when the value changes.
        class el_meter_part : public html_tag
        {
          public:
            explicit el_meter_part(const std::shared_ptr<document>& doc) : html_tag(doc) {}

            void compute_styles(bool recursive = true) override
            {
                html_tag::compute_styles(recursive);
                if(m_tag != __tag_meter_native_value_) return;
                auto bar  = parent();
                auto host = bar ? bar->parent() : nullptr;
                if(!host || host->tag() != _progress_) return;
                web_color accent = css().get_accent_color();
                if(accent.alpha == 0 || accent.is_current_color) accent = web_color(0x00, 0x75, 0xff);
                background bg = css().get_bg();
                bg.m_color    = accent;
                css_w().set_bg(bg);
            }
        };

        // as Chrome reads these attributes, like parseFloat: leading whitespace skipped, the longest number at the
        // start taken ("3abc" is 3, "0x5" is 0), no Infinity; anything else is the default
        double number_attr(const html_tag& el, const char* name, double fallback)
        {
            const char* text = el.get_attr(name);
            if(!text) return fallback;
            while(*text == ' ' || *text == '\t' || *text == '\n' || *text == '\f' || *text == '\r') text++;
            const char* p = text;
            if(*p == '+' || *p == '-') p++;
            const char* digits = p;
            while(*p >= '0' && *p <= '9') p++;
            bool any = p > digits;
            if(*p == '.')
            {
                const char* frac = ++p;
                while(*p >= '0' && *p <= '9') p++;
                any = any || p > frac;
            }
            if(!any) return fallback;
            if(*p == 'e' || *p == 'E')
            {
                const char* exp = p + 1;
                if(*exp == '+' || *exp == '-') exp++;
                if(*exp >= '0' && *exp <= '9')
                {
                    p = exp;
                    while(*p >= '0' && *p <= '9') p++;
                }
            }
            double value = std::strtod(std::string(text, p).c_str(), nullptr);
            return std::isfinite(value) ? value : fallback;
        }

        std::string number(double v)
        {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.6g", v);
            return buf;
        }
    } // namespace

    el_meter::el_meter(const std::shared_ptr<document>& doc) : html_tag(doc) {}

    bool el_meter::indeterminate() const
    {
        return is_progress() && !get_attr("value");
    }

    double el_meter::fraction() const
    {
        if(is_progress())
        {
            if(indeterminate()) return 0;
            double max = number_attr(*this, "max", 1);
            if(max <= 0) max = 1;
            double value = number_attr(*this, "value", 0);
            if(value < 0) value = 0;
            return std::min(value, max) / max;
        }
        double min   = number_attr(*this, "min", 0);
        double max   = std::max(number_attr(*this, "max", std::max(1.0, min)), min);
        double value = std::min(std::max(number_attr(*this, "value", 0), min), max);
        if(max <= min) return 0;
        return (value - min) / (max - min);
    }

    el_meter::gauge_zone el_meter::zone() const
    {
        if(is_progress()) return zone_optimum;
        // HTML's gauge regions, as Chrome reads them
        double min     = number_attr(*this, "min", 0);
        double max     = std::max(number_attr(*this, "max", std::max(1.0, min)), min);
        double value   = std::min(std::max(number_attr(*this, "value", 0), min), max);
        double low     = std::min(std::max(number_attr(*this, "low", min), min), max);
        double high    = std::min(std::max(number_attr(*this, "high", max), low), max);
        double optimum = std::min(std::max(number_attr(*this, "optimum", (max + min) / 2), min), max);
        if(optimum < low)
        {
            if(value <= low) return zone_optimum;
            if(value <= high) return zone_suboptimum;
            return zone_even_less_good;
        }
        if(high < optimum)
        {
            if(high <= value) return zone_optimum;
            if(low <= value) return zone_suboptimum;
            return zone_even_less_good;
        }
        return low <= value && value <= high ? zone_optimum : zone_suboptimum;
    }

    element::ptr el_meter::part(string_id tag) const
    {
        // inner > bar > value, native bar > native value
        for(const auto& top : m_children)
        {
            if(!is_part(top->tag())) continue;
            if(top->tag() == tag) return top;
            for(const auto& mid : top->children())
            {
                if(mid->tag() == tag) return mid;
                for(const auto& low : mid->children())
                {
                    if(low->tag() == tag) return low;
                }
            }
        }
        return nullptr;
    }

    void el_meter::ensure_parts()
    {
        if(part(__tag_meter_bar_)) return;
        auto doc = get_document();
        if(!doc) return;
        auto make = [&](string_id tag) {
            auto ret = std::make_shared<el_meter_part>(doc);
            ret->set_tag_id(tag);
            return ret;
        };
        auto inner = make(__tag_meter_inner_), bar = make(__tag_meter_bar_), value = make(__tag_meter_value_);
        auto native_bar = make(__tag_meter_native_bar_), native_value = make(__tag_meter_native_value_);
        bar->appendChild(value);
        inner->appendChild(bar);
        native_bar->appendChild(native_value);
        appendChild(inner);
        appendChild(native_bar);
        m_native_sig.clear();
        set_hints(true);
    }

    // first: the boxes aren't styled yet
    void el_meter::set_hints(bool first)
    {
        auto set = [&](const element::ptr& el, const std::vector<std::pair<string_id, std::string>>& hints) {
            auto tag = std::dynamic_pointer_cast<html_tag>(el);
            if(!tag) return;
            for(const auto& [name, value] : hints)
            {
                if(first) tag->add_presentational_hint(name, value);
                else tag->update_presentational_hint(name, value);
            }
            if(first) tag->save_presentational_hints();
        };
        const double f = fraction();
        // Chrome's inner element: a meter's bar is centered in the middle half of the box (its height: 100% is half
        // the box, height: 10px is centered), a progress's fills it
        if(first)
        {
            set(part(__tag_meter_inner_), {{_display_, "flex"},
                                           {_flex_direction_, "column"},
                                           {_justify_content_, "center"},
                                           {_position_, "relative"},
                                           {_top_, is_progress() ? "0" : "25%"},
                                           {_width_, "100%"},
                                           {_height_, is_progress() ? "100%" : "50%"},
                                           {_box_sizing_, "border-box"}});
        }
        set(part(__tag_meter_bar_), {{_display_, "block"}, {_width_, "100%"}, {_height_, "100%"}, {_box_sizing_, "border-box"},
                                     {_flex_shrink_, "0"}});
        set(part(__tag_meter_value_),
            {{_display_, "block"}, {_height_, "100%"}, {_box_sizing_, "border-box"}, {_width_, number(f * 100) + "%"}});
        // the native look, measured in Chrome: a rounded bar half as tall as the box, centered, with a light track
        // and a half-transparent edge; a progress's fill covers the edge, a meter's sits inside it
        const bool  progress = is_progress();
        const bool  moving   = indeterminate();
        std::string edge     = progress ? "1px solid rgba(118, 118, 118, 0.5)" : "1px solid rgba(118, 118, 118, 0.3)";
        std::string sig      = number(f) + (moving ? "i" : "") + std::to_string((int) zone());
        if(sig == m_native_sig && !first) return;
        m_native_sig = sig;
        set(part(__tag_meter_native_bar_), {{_display_, "block"},
                                            {_position_, "relative"},
                                            {_top_, "25%"},
                                            {_height_, "50%"},
                                            {_box_sizing_, "border-box"},
                                            {_border_, edge},
                                            {_border_radius_, "9999px"},
                                            {_background_color_, "#efefef"},
                                            {_overflow_, moving ? "hidden" : "visible"}});
        std::vector<std::pair<string_id, std::string>> value;
        if(moving)
        {
            value = {{_display_, "block"},
                     {_height_, "100%"},
                     {_width_, "25%"},
                     {_margin_, "0"},
                     {_border_, "none"},
                     {_border_radius_, "9999px"},
                     {_animation_, "-yurba-progress-indeterminate 2s linear infinite"}};
        } else if(f <= 0)
        {
            value = {{_display_, "none"}, {_animation_, "none"}};
        } else if(progress)
        {
            value = {{_display_, "block"},
                     {_box_sizing_, "border-box"},
                     {_height_, "calc(100% + 2px)"},
                     {_width_, "calc(" + number(f * 100) + "% + " + number(f * 2) + "px)"},
                     {_margin_, "-1px 0 0 -1px"},
                     {_border_, edge},
                     {_border_radius_, "9999px"},
                     {_animation_, "none"}};
        } else
        {
            const char* color = zone() == zone_optimum ? "#107c10" : zone() == zone_suboptimum ? "#ffb900" : "#d83b01";
            value = {{_display_, "block"},
                     {_box_sizing_, "border-box"},
                     {_height_, "100%"},
                     {_width_, number(f * 100) + "%"},
                     {_margin_, "0"},
                     {_border_, "none"},
                     {_border_radius_, "9999px"},
                     {_background_color_, color},
                     {_animation_, "none"}};
        }
        set(part(__tag_meter_native_value_), value);
    }

    bool el_meter::attribute_changed(const std::string& name)
    {
        if(!is_one_of(name, "value", "max", "min", "low", "high", "optimum")) return false;
        if(!part(__tag_meter_bar_)) return false;
        set_hints(false);
        // the zone and the indeterminate state also pick the pseudo-elements that match
        if(auto doc = get_document(); doc && initialized()) doc->refresh_style(shared_from_this(), true);
        return true;
    }

    void el_meter::compute_styles(bool recursive)
    {
        html_tag::compute_styles(recursive);
        // an author background or border turns the native look off, as in Chrome
        const auto& c      = css();
        const auto& bg     = c.get_bg();
        const auto& b      = c.get_borders();
        bool        styled = c.get_appearance() == appearance_none || !bg.is_empty() ||
                      b.left.style > border_style_hidden || b.top.style > border_style_hidden ||
                      b.right.style > border_style_hidden || b.bottom.style > border_style_hidden;
        if(m_native_known && m_native == !styled) return;
        const bool was_known = m_native_known;
        m_native             = !styled;
        m_native_known       = true;
        // the other pair gets the boxes
        if(was_known)
        {
            if(auto doc = get_document()) doc->children_changed(shared_from_this());
        }
    }
} // namespace yurba::html
