#pragma once
#include "el_svg.h"
#include <yurba/svg/svg.h>
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace yurba::html
{
	namespace el_svg_detail
	{
		// what the root's markup leaves to the box and to the CSS
		inline constexpr const char* svg_root_skip[] = {"width",
		                                                "height",
		                                                "style",
		                                                "color",
		                                                "fill",
		                                                "fill-opacity",
		                                                "fill-rule",
		                                                "stroke",
		                                                "stroke-width",
		                                                "stroke-opacity",
		                                                "stroke-linecap",
		                                                "stroke-linejoin",
		                                                "stroke-miterlimit",
		                                                "stroke-dasharray",
		                                                "stroke-dashoffset"};

		std::string format_number(float value);
		bool is_foreign_object(const element::ptr& el);

		// children that only define what others use
		bool svg_definitions(const element::ptr& el);

		// The SVG's elements in preorder, which indexes them for the pictures. A foreignObject's HTML is not in it.
		void number_svg(const element::ptr& el, size_t& next, std::vector<std::pair<size_t, std::weak_ptr<element>>>* foreign,
		                std::vector<std::weak_ptr<element>>* order);

		// the attribute's name in the markup, "" to leave it out; buf holds it when it is not the key
		const std::string& svg_attribute_name(const std::string& key, std::string& buf);

		// false: leave the attribute as it is; true with an empty out: invalid at computed-value time, so left out
		bool svg_var_attribute(const element::ptr& el, const std::string& name, const std::string& value, std::string& out);

		// The SVG is drawn from markup, so CSS rules are written into style attributes: the whole style attribute of the
		// element, with its own declarations in it
		std::string svg_css_declarations(const element::ptr& el);

		void escape_attribute(const std::string& str, std::string& out);

		// starts: where each element's tag begins in out
		void serialize_svg_element(const element::ptr& el, std::string& out, std::set<std::string>& ids, document* doc, bool root,
		                           std::vector<std::pair<size_t, element*>>* starts = nullptr);
		bool invert_matrix(const transform_matrix& m, transform_matrix& out);

		// the box the image is made for, see draw()
		inline pixel_t image_side(pixel_t side)
		{
			return std::max(1_px, pixel_t(std::round(static_cast<float>(side))));
		}
	} // namespace el_svg_detail

	using namespace el_svg_detail;

	// one picture of the content, see el_svg
	struct el_svg::slice
	{
			// preorder indexes of the elements it draws
			size_t lo = 0;
			size_t hi = 0;

			std::string key; // pictures of the same key and range are the same
			std::shared_ptr<svg_picture> picture;
			bool draws = false;

			// the elements built into it by preorder index, sorted; handles into picture->doc, used under its lock
			std::vector<std::pair<size_t, yurba::svg::Element>> elements;
	};

	struct el_svg::pictures
	{
			pixel_t width = 0;
			pixel_t height = 0;
			web_color color;
			std::string paint;
			uint64_t definitions = 0;
			std::string root;                          // the root's attributes in the markup
			std::vector<slice> slices;                 // bottom first
			std::vector<std::weak_ptr<element>> order; // the elements by preorder index
	};
} // namespace yurba::html
