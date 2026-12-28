#include "html.h"
#include "element_animations.h"
#include "element_animations_internal.h"
#include "html_tag.h"
#include "document.h"
#include "render_item.h"
#include "document_container.h"
#include "css_parser.h"
#include <algorithm>
#include <cmath>

namespace yurba::html
{
	namespace
	{
		constexpr double pi = 3.14159265358979323846;

		bool lengths_equal(const css_length& a, const css_length& b)
		{
			return a.units() == b.units() && a.val() == b.val() && !a.calc() && !b.calc();
		}

		css_length lerp_length(const css_length& a, const css_length& b, double t, pixel_t reference)
		{
			if(a.units() == b.units() && !a.calc() && !b.calc())
			{
				return css_length(static_cast<float>(lerp(a.val(), b.val(), t)), a.units());
			}

			return css_length(static_cast<float>(lerp(a.calc_percent(reference), b.calc_percent(reference), t)), css_units_px);
		}

		constexpr int any_size = 100;     // size_basis of calc-size(any, ...)
		constexpr int percent_size = 101; // and of calc-size(<percentage>, ...)

		// a keyword, -1 for a length, -2 when it can't be interpolated
		int size_basis(const css_length& l, int prop, const css_length& other)
		{
			if(l.any_basis()) return any_size;
			if(l.percent_basis()) return percent_size;
			if(l.is_calc_size()) return l.size_basis();
			if(!l.is_predefined()) return -1;
			if((!t_size_keywords && !other.is_calc_size() && !other.any_basis()) ||
			   !is_one_of(prop, ap_width, ap_height, ap_min_width, ap_min_height, ap_max_width, ap_max_height))
				return -2;

			if(l.predef() == 0 && (prop == ap_max_width || prop == ap_max_height)) return -2;
			return l.predef();
		}

		calc_expr::ptr size_expression(const css_length& l)
		{
			if(l.is_predefined()) return calc_expr::make_size();
			if(l.calc()) return l.calc();
			return calc_expr::make_length(l.val(), l.units());
		}

		css_length mixed_size(int ba, int bb, const calc_expr::ptr& mix)
		{
			css_length ret;
			const int basis = ba >= 0 && ba < any_size ? ba : bb >= 0 && bb < any_size ? bb : -1;

			if(basis >= 0)
			{
				ret.set_calc_size(basis, mix);
				if(t_keep_size) ret.keep_calc(mix);
			}
			else
			{
				ret.set_calc(mix);
				ret.set_any_basis();
			}

			if(ba == percent_size || bb == percent_size) ret.set_percent_basis();
			return ret;
		}

		css_length interpolate_length(const css_length& a, const css_length& b, double t, int prop)
		{
			const int ba = size_basis(a, prop, b);
			const int bb = size_basis(b, prop, a);

			if(ba >= 0 || bb >= 0)
				return mixed_size(
					ba, bb, calc_expr::make_mix(size_expression(a), static_cast<float>(1 - t), size_expression(b), static_cast<float>(t)));

			if(a.calc() || b.calc() || (a.units() != b.units() && a.val() != 0 && b.val() != 0))
			{
				css_length ret;
				ret.set_calc(calc_expr::make_mix(size_expression(a), static_cast<float>(1 - t), size_expression(b), static_cast<float>(t)));
				return ret;
			}

			css_units units = a.val() == 0 ? b.units() : a.units();
			return css_length(static_cast<float>(lerp(a.val(), b.val(), t)), units);
		}

		// different keywords don't add up; the added one replaces the underlying one
		css_length add_lengths(const css_length& a, const css_length& b, int prop)
		{
			const int ba = size_basis(a, prop, b);
			const int bb = size_basis(b, prop, a);
			if(ba == -2 || bb == -2 || (ba >= 0 && bb >= 0 && ba != bb && ba != any_size && bb != any_size)) return b;

			css_length ret;
			if(ba >= 0 || bb >= 0)
			{
				ret = mixed_size(ba, bb, calc_expr::make_mix(size_expression(a), 1, size_expression(b), 1));
			}
			else if(a.calc() || b.calc() || (a.units() != b.units() && a.val() != 0 && b.val() != 0))
			{
				ret.set_calc(calc_expr::make_mix(size_expression(a), 1, size_expression(b), 1));
			}
			else
			{
				ret = css_length(a.val() + b.val(), a.val() == 0 ? b.units() : a.units());
			}

			return ret;
		}

		bool same_length(const css_length& a, const css_length& b)
		{
			if(a.is_predefined() || b.is_predefined()) return a.is_predefined() && b.is_predefined() && a.predef() == b.predef();
			if(a.calc() || b.calc()) return a.calc() && b.calc() && a.to_string() == b.to_string();
			return lengths_equal(a, b);
		}

		// premultiplied sRGB
		web_color lerp_color(const web_color& a, const web_color& b, double t)
		{
			double alpha = lerp(a.alpha, b.alpha, t);
			if(alpha <= 0) return web_color(0, 0, 0, 0);

			auto channel = [&](byte ca, byte cb)
			{
				double v = lerp(ca * (a.alpha / 255.0), cb * (b.alpha / 255.0), t) / (alpha / 255.0);
				return static_cast<byte>(std::max(0.0, std::min(255.0, std::round(v))));
			};

			return web_color(channel(a.red, b.red), channel(a.green, b.green), channel(a.blue, b.blue),
			                 static_cast<byte>(std::max(0.0, std::min(255.0, std::round(alpha)))));
		}

		bool transforms_equal(const css_transform& a, const css_transform& b)
		{
			if(a.size() != b.size()) return false;

			for(size_t i = 0; i < a.size(); i++)
			{
				if(a[i].kind != b[i].kind || !lengths_equal(a[i].tx, b[i].tx) || !lengths_equal(a[i].ty, b[i].ty)) return false;

				for(int j = 0; j < 6; j++)
					if(a[i].v[j] != b[i].v[j]) return false;
			}

			return true;
		}

		// currentcolor equals only currentcolor, whatever the element's color was and is
		bool colors_equal(const web_color& a, const web_color& b)
		{
			return a.follows_color == b.follows_color && (a.follows_color || a == b);
		}

		bool shadows_equal(const std::vector<css_box_shadow>& a, const std::vector<css_box_shadow>& b)
		{
			if(a.size() != b.size()) return false;

			for(size_t i = 0; i < a.size(); i++)
			{
				if(a[i].inset != b[i].inset || !colors_equal(a[i].color, b[i].color) || !lengths_equal(a[i].x, b[i].x) ||
				   !lengths_equal(a[i].y, b[i].y) || !lengths_equal(a[i].blur, b[i].blur) || !lengths_equal(a[i].spread, b[i].spread))
					return false;
			}

			return true;
		}

		css_transform identity_like(const css_transform& t)
		{
			css_transform ret = t;

			for(auto& fn : ret)
			{
				switch(fn.kind)
				{
				case css_transform_function::k_translate:
					fn.tx = css_length(0, css_units_px);
					fn.ty = css_length(0, css_units_px);
					break;

				case css_transform_function::k_scale:
					fn.v[0] = fn.v[1] = 1;
					break;

				case css_transform_function::k_rotate:
				case css_transform_function::k_skew:
					fn.v[0] = fn.v[1] = 0;
					break;

				case css_transform_function::k_matrix:
					fn.v[0] = fn.v[3] = 1;
					fn.v[1] = fn.v[2] = fn.v[4] = fn.v[5] = 0;
					break;
				}
			}

			return ret;
		}

		struct decomposed_matrix
		{
				double tx = 0;
				double ty = 0;
				double sx = 1;
				double sy = 1;
				double angle = 0;
				double m11 = 1;
				double m12 = 0;
				double m21 = 0;
				double m22 = 1;
		};

		decomposed_matrix decompose(const transform_matrix& m)
		{
			decomposed_matrix d;
			double row0x = m.a;
			double row0y = m.b;
			double row1x = m.c;
			double row1y = m.d;

			d.tx = m.e;
			d.ty = m.f;
			d.sx = std::sqrt(row0x * row0x + row0y * row0y);
			d.sy = std::sqrt(row1x * row1x + row1y * row1y);

			if(row0x * row1y - row0y * row1x < 0)
			{
				if(row0x < row1y)
					d.sx = -d.sx;
				else
					d.sy = -d.sy;
			}

			if(d.sx != 0)
			{
				row0x /= d.sx;
				row0y /= d.sx;
			}

			if(d.sy != 0)
			{
				row1x /= d.sy;
				row1y /= d.sy;
			}

			d.angle = std::atan2(row0y, row0x);
			if(d.angle != 0)
			{
				double sn = -row0y;
				double cs = row0x;
				double m11 = row0x;
				double m12 = row0y;
				double m21 = row1x;
				double m22 = row1y;

				row0x = cs * m11 + sn * m21;
				row0y = cs * m12 + sn * m22;
				row1x = -sn * m11 + cs * m21;
				row1y = -sn * m12 + cs * m22;
			}

			d.m11 = row0x;
			d.m12 = row0y;
			d.m21 = row1x;
			d.m22 = row1y;
			return d;
		}

		// Inverse of decompose(): translate * m * rotate * scale
		transform_matrix recompose(const decomposed_matrix& d)
		{
			return transform_matrix::translate(d.tx, d.ty) * transform_matrix(d.m11, d.m12, d.m21, d.m22, 0, 0) *
			       transform_matrix::rotate(d.angle) * transform_matrix::scale(d.sx, d.sy);
		}

		css_transform interpolate_transform(const css_transform& a, const css_transform& b, double t, size box)
		{
			if(a.empty() && b.empty()) return {};

			css_transform from = a.empty() ? identity_like(b) : a;
			css_transform to = b.empty() ? identity_like(a) : b;

			if(from.size() == to.size())
			{
				bool same = true;
				for(size_t i = 0; i < from.size() && same; i++)
				{
					same = from[i].kind == to[i].kind && from[i].kind != css_transform_function::k_matrix;
				}

				if(same)
				{
					css_transform ret = from;
					for(size_t i = 0; i < ret.size(); i++)
					{
						if(ret[i].kind == css_transform_function::k_translate)
						{
							ret[i].tx = lerp_length(from[i].tx, to[i].tx, t, box.width);
							ret[i].ty = lerp_length(from[i].ty, to[i].ty, t, box.height);
						}
						else
						{
							ret[i].v[0] = static_cast<float>(lerp(from[i].v[0], to[i].v[0], t));
							ret[i].v[1] = static_cast<float>(lerp(from[i].v[1], to[i].v[1], t));
						}
					}

					return ret;
				}
			}

			decomposed_matrix da = decompose(transform_to_matrix(from, box.width, box.height));
			decomposed_matrix db = decompose(transform_to_matrix(to, box.width, box.height));

			if((da.sx < 0 && db.sy < 0) || (da.sy < 0 && db.sx < 0))
			{
				da.sx = -da.sx;
				da.sy = -da.sy;
				da.angle += da.angle < 0 ? pi : -pi;
			}

			// Don't rotate the long way around.
			if(da.angle == 0) da.angle = 2 * pi;
			if(db.angle == 0) db.angle = 2 * pi;
			if(std::fabs(da.angle - db.angle) > pi)
			{
				if(da.angle > db.angle)
					da.angle -= 2 * pi;
				else
					db.angle -= 2 * pi;
			}

			decomposed_matrix d;
			d.tx = lerp(da.tx, db.tx, t);
			d.ty = lerp(da.ty, db.ty, t);
			d.sx = lerp(da.sx, db.sx, t);
			d.sy = lerp(da.sy, db.sy, t);
			d.angle = lerp(da.angle, db.angle, t);
			d.m11 = lerp(da.m11, db.m11, t);
			d.m12 = lerp(da.m12, db.m12, t);
			d.m21 = lerp(da.m21, db.m21, t);
			d.m22 = lerp(da.m22, db.m22, t);

			transform_matrix m = recompose(d);

			css_transform_function fn;
			fn.kind = css_transform_function::k_matrix;
			fn.v[0] = static_cast<float>(m.a);
			fn.v[1] = static_cast<float>(m.b);
			fn.v[2] = static_cast<float>(m.c);
			fn.v[3] = static_cast<float>(m.d);
			fn.v[4] = static_cast<float>(m.e);
			fn.v[5] = static_cast<float>(m.f);
			return {fn};
		}

		bool interpolate_shadows(const std::vector<css_box_shadow>& a, const std::vector<css_box_shadow>& b, double t,
		                         std::vector<css_box_shadow>& out)
		{
			size_t n = std::max(a.size(), b.size());
			out.clear();

			for(size_t i = 0; i < n; i++)
			{
				css_box_shadow none;
				none.x = none.y = none.blur = none.spread = css_length(0, css_units_px);
				none.color = web_color(0, 0, 0, 0);

				css_box_shadow sa = i < a.size() ? a[i] : none;
				css_box_shadow sb = i < b.size() ? b[i] : none;
				if(i >= a.size()) sa.inset = sb.inset;
				if(i >= b.size()) sb.inset = sa.inset;
				if(sa.inset != sb.inset) return false;

				css_box_shadow sh;
				sh.inset = sa.inset;
				sh.x = lerp_length(sa.x, sb.x, t, 0_px);
				sh.y = lerp_length(sa.y, sb.y, t, 0_px);
				sh.blur = lerp_length(sa.blur, sb.blur, t, 0_px);
				sh.spread = lerp_length(sa.spread, sb.spread, t, 0_px);
				sh.color = lerp_color(sa.color, sb.color, t);

				out.push_back(sh);
			}

			return true;
		}
	} // namespace

	namespace animation_detail
	{
		bool lengths_interpolable(const css_length& a, const css_length& b, int prop)
		{
			// nested calc-size() can blow up; past the node budget it doesn't interpolate
			int budget = 2000;
			if((a.calc() && !a.calc()->fits(budget)) || (b.calc() && !b.calc()->fits(budget))) return false;

			const int ba = size_basis(a, prop, b);
			const int bb = size_basis(b, prop, a);
			if(ba >= 0 || bb >= 0) return ba != -2 && bb != -2 && (ba == bb || ba < 0 || bb < 0 || ba == any_size || bb == any_size);
			return ba != -2 && bb != -2;
		}

		bool values_equal(int prop, const anim_value& a, const anim_value& b)
		{
			if(ap_is_length(prop)) return same_length(a.length, b.length);

			switch(prop)
			{
			case ap_opacity:
			case ap_visibility:
			case ap_flex_grow:
			case ap_flex_shrink:
				return a.number == b.number;
			case ap_transform:
				return transforms_equal(a.transform, b.transform);
			case ap_box_shadow:
				return shadows_equal(a.shadows, b.shadows);
			default:
				return colors_equal(a.color, b.color);
			}
		}

		bool follows_color(int prop, const anim_value& value)
		{
			if(prop == ap_box_shadow) return std::ranges::any_of(value.shadows, [](const auto& sh) { return sh.color.follows_color; });
			return prop >= ap_background_color && prop <= ap_border_left_color && value.color.follows_color;
		}

		anim_value with_color(anim_value value, const web_color& current)
		{
			if(value.color.follows_color) value.color = current;

			for(auto& sh : value.shadows)
			{
				if(sh.color.follows_color) sh.color = current;
			}

			return value;
		}

		anim_value interpolate(int prop, const anim_value& a, const anim_value& b, double t, size box, const web_color& current)
		{
			if(!follows_color(prop, a) && !follows_color(prop, b)) return interpolate(prop, a, b, t, box);
			return interpolate(prop, with_color(a, current), with_color(b, current), t, box);
		}

		anim_value interpolate(int prop, const anim_value& a, const anim_value& b, double t, size box)
		{
			anim_value ret;

			if(ap_is_length(prop))
			{
				if(!lengths_interpolable(a.length, b.length, prop)) return t < 0.5 ? a : b;

				ret.length = interpolate_length(a.length, b.length, t, prop);
				if(prop == ap_flex_basis && !ret.length.is_predefined() && !ret.length.calc() && ret.length.val() < 0)
					ret.length = css_length(0, ret.length.units());
				return ret;
			}

			switch(prop)
			{
			case ap_opacity:
				ret.number = static_cast<float>(std::max(0.0, std::min(1.0, lerp(a.number, b.number, t))));
				break;

			case ap_flex_grow:
			case ap_flex_shrink:
				ret.number = static_cast<float>(std::max(0.0, lerp(a.number, b.number, t)));
				break;

			case ap_visibility:
				if(a.number == b.number) return a;

				if(a.number == float(visibility_visible) || b.number == float(visibility_visible))
				{
					if(t <= 0) return a;
					if(t >= 1) return b;

					ret.number = visibility_visible;
				}
				else
				{
					return t < 0.5 ? a : b;
				}
				break;

			case ap_transform:
				ret.transform = interpolate_transform(a.transform, b.transform, t, box);
				break;

			case ap_box_shadow:
				if(!interpolate_shadows(a.shadows, b.shadows, t, ret.shadows)) return t < 0.5 ? a : b;
				break;

			default:
				ret.color = lerp_color(a.color, b.color, t);
				break;
			}

			return ret;
		}

		anim_value add_value(int prop, const anim_value& under, const anim_value& value)
		{
			anim_value ret = value;

			if(ap_is_length(prop))
			{
				ret.length = add_lengths(under.length, value.length, prop);
				return ret;
			}

			switch(prop)
			{
			case ap_opacity:
			case ap_flex_grow:
			case ap_flex_shrink:
				ret.number = under.number + value.number;
				break;

			case ap_visibility:
				break;

			case ap_transform:
				ret.transform = under.transform;
				ret.transform.insert(ret.transform.end(), value.transform.begin(), value.transform.end());
				break;

			case ap_box_shadow:
				ret.shadows = under.shadows;
				ret.shadows.insert(ret.shadows.end(), value.shadows.begin(), value.shadows.end());
				break;

			default:
			{
				auto add = [](byte x, byte y)
				{
					return static_cast<byte>(std::min(255, x + y));
				};

				ret.color = web_color(add(under.color.red, value.color.red), add(under.color.green, value.color.green),
				                      add(under.color.blue, value.color.blue), add(under.color.alpha, value.color.alpha));
			}
			break;
			}

			return ret;
		}
	} // namespace animation_detail

	void element_animations::get_value(const css_properties& css, int prop, anim_value& out)
	{
		if(ap_is_length(prop))
		{
			out.length = *length_field(css, prop);
			// The field may hold the used length of a calc-size().
			if(prop <= ap_max_height && css.calc_size(size_slot(prop)).is_calc_size()) out.length = css.calc_size(size_slot(prop));

			return;
		}

		switch(prop)
		{
		case ap_opacity:
			out.number = css.m_opacity;
			break;

		case ap_transform:
			out.transform = css.g_xform().m_transform;
			break;

		case ap_color:
			out.color = css.g_text().m_color;
			break;

		case ap_background_color:
			out.color = css.g_paint().m_bg.m_color;
			break;

		case ap_border_top_color:
			out.color = css.g_box().m_css_borders.top.color;
			break;

		case ap_border_right_color:
			out.color = css.g_box().m_css_borders.right.color;
			break;

		case ap_border_bottom_color:
			out.color = css.g_box().m_css_borders.bottom.color;
			break;

		case ap_border_left_color:
			out.color = css.g_box().m_css_borders.left.color;
			break;

		case ap_box_shadow:
			out.shadows = css.g_paint().m_box_shadows;
			break;

		case ap_visibility:
			out.number = static_cast<float>(css.g_text().m_visibility);
			break;

		case ap_flex_grow:
			out.number = css.m_flex_grow;
			break;

		case ap_flex_shrink:
			out.number = css.m_flex_shrink;
			break;
		}
	}

	bool element_animations::set_value(css_properties& css, int prop, const anim_value& value)
	{
		anim_value current;
		get_value(css, prop, current);
		if(values_equal(prop, current, value)) return false;

		// ap_color comes first, so the color is the one shown now
		if(follows_color(prop, value))
		{
			const anim_value shown = with_color(value, css.get_color().followed());
			return set_known_value(css, prop, shown);
		}

		return set_known_value(css, prop, value);
	}

	bool element_animations::set_known_value(css_properties& css, int prop, const anim_value& value)
	{
		if(ap_is_length(prop))
		{
			if(prop <= ap_max_height)
			{
				css.set_calc_size(size_slot(prop), value.length);

				if(value.length.is_calc_size())
				{
					*length_field(css, prop) = css_length::predef_value(value.length.size_basis());
					return true;
				}
			}

			*length_field(css, prop) = value.length;
			return true;
		}

		switch(prop)
		{
		case ap_opacity:
			css.m_opacity = value.number;
			break;

		case ap_transform:
			css.g_xform().m_transform = value.transform;
			break;

		case ap_color:
			css.set_color(value.color);
			break;

		case ap_background_color:
			css.g_paint().m_bg.m_color = value.color;
			break;

		case ap_border_top_color:
			css.g_box().m_css_borders.top.color = value.color;
			break;

		case ap_border_right_color:
			css.g_box().m_css_borders.right.color = value.color;
			break;

		case ap_border_bottom_color:
			css.g_box().m_css_borders.bottom.color = value.color;
			break;

		case ap_border_left_color:
			css.g_box().m_css_borders.left.color = value.color;
			break;

		case ap_box_shadow:
			css.g_paint().m_box_shadows = value.shadows;
			break;

		case ap_visibility:
			css.g_text().m_visibility = static_cast<visibility>(static_cast<int>(value.number));
			break;

		case ap_flex_grow:
			css.m_flex_grow = value.number;
			break;

		case ap_flex_shrink:
			css.m_flex_shrink = value.number;
			break;
		}

		return true;
	}

	int element_animations::size_slot(int prop)
	{
		switch(prop)
		{
		case ap_width:
			return 0;
		case ap_height:
			return 1;
		case ap_min_width:
			return 2;
		case ap_min_height:
			return 3;
		case ap_max_width:
			return 4;
		default:
			return 5;
		}
	}

	css_length* element_animations::length_field(css_properties& css, int prop)
	{
		css.g_box(); // make the box group private so writes touch no other style
		return const_cast<css_length*>(length_field(static_cast<const css_properties&>(css), prop));
	}

	const css_length* element_animations::length_field(const css_properties& css, int prop)
	{
		switch(prop)
		{
		case ap_width:
			return &css.g_box().m_css_width;
		case ap_height:
			return &css.g_box().m_css_height;
		case ap_min_width:
			return &css.g_box().m_css_min_width;
		case ap_min_height:
			return &css.g_box().m_css_min_height;
		case ap_max_width:
			return &css.g_box().m_css_max_width;
		case ap_max_height:
			return &css.g_box().m_css_max_height;
		case ap_left:
			return &css.g_box().m_css_offsets.left;
		case ap_right:
			return &css.g_box().m_css_offsets.right;
		case ap_top:
			return &css.g_box().m_css_offsets.top;
		case ap_bottom:
			return &css.g_box().m_css_offsets.bottom;
		case ap_margin_left:
			return &css.g_box().m_css_margins.left;
		case ap_margin_right:
			return &css.g_box().m_css_margins.right;
		case ap_margin_top:
			return &css.g_box().m_css_margins.top;
		case ap_margin_bottom:
			return &css.g_box().m_css_margins.bottom;
		case ap_padding_left:
			return &css.g_box().m_css_padding.left;
		case ap_padding_right:
			return &css.g_box().m_css_padding.right;
		case ap_padding_top:
			return &css.g_box().m_css_padding.top;
		case ap_padding_bottom:
			return &css.g_box().m_css_padding.bottom;
		case ap_row_gap:
			return &css.m_row_gap;
		case ap_flex_basis:
			return &css.m_flex_basis;
		default:
			return &css.m_column_gap;
		}
	}

	void element_animations::snapshot(const css_properties& css, anim_value* values)
	{
		for(int p = 0; p < ap_count; p++)
		{
			get_value(css, p, values[p]);
		}
	}

	size element_animations::border_box_size(const html_tag* el)
	{
		for(const auto& weak_ri : el->m_renders)
		{
			if(auto ri = weak_ri.lock())
			{
				position pos = ri->pos();
				pos += ri->get_paddings();
				pos += ri->get_borders();
				return {pos.width, pos.height};
			}
		}

		return {};
	}

	bool element_animations::keyframe_length(const html_tag* el, const style& st, int prop, anim_value& out)
	{
		const css_properties& css = el->css();

		static const string_id names[] = {_width_,      _height_,        _min_width_,    _min_height_,    _max_width_,   _max_height_,
		                                  _left_,       _right_,         _top_,          _bottom_,        _margin_left_, _margin_right_,
		                                  _margin_top_, _margin_bottom_, _padding_left_, _padding_right_, _padding_top_, _padding_bottom_,
		                                  _row_gap_,    _column_gap_,    _flex_basis_};

		// In a keyframe a logical size is kept as it was written.
		auto logical = [&]() -> const property_value&
		{
			static const string_id sizes[] = {_inline_size_,    _block_size_,      _min_inline_size_,
			                                  _min_block_size_, _max_inline_size_, _max_block_size_};

			const int i = prop - ap_width;
			const bool vertical = css.get_writing_mode() != writing_mode_horizontal_tb;

			if(i >= 6 || !st.get_property(names[i]).is<invalid>()) return st.get_property(names[i]);
			return st.get_property(sizes[vertical ? i ^ 1 : i]);
		};

		const property_value& v = logical();
		if(v.is<initial>() || v.is<unset>())
		{
			const bool zero = prop >= ap_margin_left && prop != ap_flex_basis;
			out.length = zero ? css_length(0, css_units_px) : css_length::predef_value(prop == ap_flex_basis ? flex_basis_auto : 0);
			return true;
		}

		if(v.is<inherit>())
		{
			auto parent = el->parent();
			if(!parent) return false;

			get_value(parent->css(), prop, out);
			return true;
		}

		if(!v.is<css_length>()) return false;

		out.length = v.get<css_length>();
		el->get_document()->cvt_units(out.length, css.g_text().m_font_metrics, 0_px);
		return true;
	}

	static bool keyframe_transform(const style_xform& own, const style_text& text, document& doc, const style& st, css_transform& out)
	{
		const string_id names[4] = {_translate_, _rotate_, _scale_, _transform_};
		const css_token_vector* values[4] = {&own.m_translate_tokens, &own.m_rotate_tokens, &own.m_scale_tokens, &own.m_transform_tokens};

		bool found = false;
		for(int i = 0; i < 4; i++)
		{
			const property_value& v = st.get_property(names[i]);
			if(v.is<css_token_vector>())
			{
				values[i] = &v.get<css_token_vector>();
				found = true;
			}
		}

		if(!found) return false;

		css_token_vector all;
		for(int i = 0; i < 4; i++)
		{
			if(i == 3 && values[i]->size() == 1 && (*values[i])[0].ident() == "none") continue;
			all.insert(all.end(), values[i]->begin(), values[i]->end());
		}

		out.clear();
		if(!all.empty() && !parse_transform(all, out)) return false;

		for(auto& fn : out)
		{
			doc.cvt_units(fn.tx, text.m_font_metrics, 0_px);
			doc.cvt_units(fn.ty, text.m_font_metrics, 0_px);
		}

		return true;
	}

	static bool keyframe_shadows(const style_text& text, document& doc, const style& st, std::vector<css_box_shadow>& out)
	{
		const property_value& v = st.get_property(_box_shadow_);
		if(!v.is<css_token_vector>()) return false;

		out.clear();
		if(!parse_box_shadows(v.get<css_token_vector>(), doc.container(), out)) return false;

		for(auto& sh : out)
		{
			doc.cvt_units(sh.x, text.m_font_metrics, 0_px);
			doc.cvt_units(sh.y, text.m_font_metrics, 0_px);
			doc.cvt_units(sh.blur, text.m_font_metrics, 0_px);
			doc.cvt_units(sh.spread, text.m_font_metrics, 0_px);
			if(sh.color.is_current_color) sh.color = text.m_color.followed();
		}

		return true;
	}

	bool element_animations::keyframe_value(const html_tag* el, const style& st, int prop, anim_value& out) const
	{
		if(ap_is_length(prop)) return keyframe_length(el, st, prop, out);

		const css_properties& css = el->css();

		auto color_value = [&](string_id name, web_color current)
		{
			const property_value& v = st.get_property(name);
			if(!v.is<web_color>()) return false;

			out.color = v.get<web_color>();
			if(out.color.is_current_color) out.color = prop == ap_color ? current : current.followed();
			return true;
		};

		switch(prop)
		{
		case ap_opacity:
		{
			const property_value& v = st.get_property(_opacity_);
			if(!v.is<float>()) return false;

			out.number = v.get<float>();
			return true;
		}

		case ap_visibility:
		{
			const property_value& v = st.get_property(_visibility_);
			if(!v.is<int>()) return false;

			out.number = static_cast<float>(v.get<int>());
			return true;
		}

		case ap_flex_grow:
		case ap_flex_shrink:
		{
			const property_value& v = st.get_property(prop == ap_flex_grow ? _flex_grow_ : _flex_shrink_);
			if(v.is<initial>() || v.is<unset>())
			{
				out.number = prop == ap_flex_grow ? 0.f : 1.f;
				return true;
			}

			if(v.is<inherit>())
			{
				auto parent = el->parent();
				if(!parent) return false;

				get_value(parent->css(), prop, out);
				return true;
			}

			if(!v.is<float>()) return false;

			out.number = v.get<float>();
			return true;
		}

		case ap_color:
		{
			auto parent = el->parent();
			return color_value(_color_, parent ? parent->css().get_color() : web_color::black);
		}

		case ap_background_color:
			return color_value(_background_color_, css.g_text().m_color);
		case ap_border_top_color:
			return color_value(_border_top_color_, css.g_text().m_color);
		case ap_border_right_color:
			return color_value(_border_right_color_, css.g_text().m_color);
		case ap_border_bottom_color:
			return color_value(_border_bottom_color_, css.g_text().m_color);
		case ap_border_left_color:
			return color_value(_border_left_color_, css.g_text().m_color);

		case ap_transform:
			return keyframe_transform(css.g_xform(), css.g_text(), *el->get_document(), st, out.transform);
		case ap_box_shadow:
			return keyframe_shadows(css.g_text(), *el->get_document(), st, out.shadows);
		}

		return false;
	}
} // namespace yurba::html
