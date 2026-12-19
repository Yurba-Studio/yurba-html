#pragma once
#include "web_color.h"

namespace yurba::html
{
	// NaN maps to min, so byte casts never see it
	float clamp(float x, float min, float max);
	void hsl_to_rgb(float hue, float sat, float light, float& r, float& g, float& b);

	// each is false if the token is another kind of color
	bool parse_func_color(const css_token& tok, web_color& color);
	bool parse_lab_color(const css_token& tok, web_color& color);
	bool parse_color_mix(const css_token& tok, web_color& color, document_container* container);
	bool parse_light_dark(const css_token& tok, web_color& color, document_container* container);
	bool parse_relative_color(const css_token& tok, web_color& color, document_container* container);
} // namespace yurba::html
