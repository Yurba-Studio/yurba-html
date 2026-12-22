#include "html.h"
#include <cmath>
#include "css_parser.h"
#include "web_color_internal.h"

namespace yurba::html
{
	namespace
	{
		float srgb_to_linear(float c)
		{
			return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
		}

		float linear_to_srgb(float c)
		{
			return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f;
		}

		void linear_to_oklab(const float rgb[3], float lab[3])
		{
			float l = std::cbrt(0.4122214708f * rgb[0] + 0.5363325363f * rgb[1] + 0.0514459929f * rgb[2]);
			float m = std::cbrt(0.2119034982f * rgb[0] + 0.6806995451f * rgb[1] + 0.1073969566f * rgb[2]);
			float s = std::cbrt(0.0883024619f * rgb[0] + 0.2817188376f * rgb[1] + 0.6299787005f * rgb[2]);

			lab[0] = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
			lab[1] = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
			lab[2] = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
		}

		void oklab_to_linear(const float lab[3], float rgb[3])
		{
			float l = lab[0] + 0.3963377774f * lab[1] + 0.2158037573f * lab[2];
			float m = lab[0] - 0.1055613458f * lab[1] - 0.0638541728f * lab[2];
			float s = lab[0] - 0.0894841775f * lab[1] - 1.2914855480f * lab[2];

			l = l * l * l;
			m = m * m * m;
			s = s * s * s;

			rgb[0] = +4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
			rgb[1] = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
			rgb[2] = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
		}
	} // namespace

	// other color spaces are converted to sRGB and clipped to its gamut
	namespace
	{
		using mat3 = float[3][3];

		void mul(const mat3 m, const float in[3], float out[3])
		{
			for(int i = 0; i < 3; i++)
				out[i] = m[i][0] * in[0] + m[i][1] * in[1] + m[i][2] * in[2];
		}

		const mat3 xyz65_to_lin_srgb = {{3.2409699419045226f, -1.537383177570094f, -0.4986107602930034f},
		                                {-0.9692436362808796f, 1.8759675015077202f, 0.04155505740717559f},
		                                {0.05563007969699366f, -0.20397695888897652f, 1.0569715142428786f}};
		const mat3 d50_to_d65 = {{0.955473421488075f, -0.02309845494876471f, 0.06325924320057072f},
		                         {-0.0283697093338637f, 1.0099953980813041f, 0.021041441191917323f},
		                         {0.012314014864481998f, -0.020507649298898964f, 1.330365926242124f}};
		const mat3 p3_to_xyz65 = {{0.4865709486482162f, 0.26566769316909306f, 0.1982172852343625f},
		                          {0.2289745640697488f, 0.6917385218365064f, 0.079286914093745f},
		                          {0.0f, 0.04511338185890264f, 1.043944368900976f}};
		const mat3 a98_to_xyz65 = {{0.5766690429101305f, 0.1855582379065463f, 0.1882286462349947f},
		                           {0.29734497525053605f, 0.6273635662554661f, 0.07529145849399788f},
		                           {0.02703136138641234f, 0.07068885253582723f, 0.9913375368376388f}};
		const mat3 rec2020_to_xyz65 = {{0.6369580483012914f, 0.14461690358620832f, 0.1688809751641721f},
		                               {0.2627002120112671f, 0.6779980715188708f, 0.05930171646986196f},
		                               {0.0f, 0.028072693049087428f, 1.060985057710791f}};
		const mat3 prophoto_to_xyz50 = {{0.7977666449006423f, 0.13518129740053308f, 0.0313477341283922f},
		                                {0.2880748288194013f, 0.711835234241873f, 0.00008993693872564f},
		                                {0.0f, 0.0f, 0.8251046025104602f}};

		void lab_to_xyz50(const float lab[3], float xyz[3])
		{
			const float k = 24389.0f / 27.0f;
			const float e = 216.0f / 24389.0f;
			const float white[3] = {0.3457f / 0.3585f, 1.0f, (1.0f - 0.3457f - 0.3585f) / 0.3585f};

			float f1 = (lab[0] + 16) / 116;
			float f0 = lab[1] / 500 + f1;
			float f2 = f1 - lab[2] / 200;

			float x = f0 * f0 * f0 > e ? f0 * f0 * f0 : (116 * f0 - 16) / k;
			float y = lab[0] > k * e ? std::pow((lab[0] + 16) / 116, 3.0f) : lab[0] / k;
			float z = f2 * f2 * f2 > e ? f2 * f2 * f2 : (116 * f2 - 16) / k;

			xyz[0] = x * white[0];
			xyz[1] = y * white[1];
			xyz[2] = z * white[2];
		}

		web_color from_linear_srgb(const float lin[3], float alpha)
		{
			byte c[3];
			for(int i = 0; i < 3; i++)
			{
				float v = lin[i] < 0 ? -linear_to_srgb(-lin[i]) : linear_to_srgb(lin[i]);
				v = std::max(0.0f, std::min(1.0f, v));
				c[i] = static_cast<byte>(std::round(v * 255));
			}

			alpha = std::max(0.0f, std::min(1.0f, alpha));
			return web_color(c[0], c[1], c[2], static_cast<byte>(std::round(alpha * 255)));
		}

		// percent_ref is the value of 100%
		bool component(const css_token& t, float percent_ref, bool hue, float& out)
		{
			if(t.type == IDENT && lowcase(t.ident()) == "none")
			{
				out = 0;
				return true;
			}
			if(t.type == NUMBER)
			{
				out = t.n.number;
				return true;
			}
			if(!hue && t.type == PERCENTAGE)
			{
				out = t.n.number / 100.0f * percent_ref;
				return true;
			}
			if(hue && parse_angle(t, out)) return true;

			css_length len;
			if(len.from_token(t, hue ? f_number : (f_number | f_percentage)))
			{
				out = len.units() == css_units_percentage ? len.val() / 100.0f * percent_ref : len.val();
				return true;
			}

			return false;
		}

		bool components(const css_token_vector& in, const float refs[3], const bool hues[3], float out[3], float& alpha)
		{
			css_token_vector t;
			for(const auto& x : in)
			{
				if(x.type != WHITESPACE) t.push_back(x);
			}

			if(t.size() != 3 && t.size() != 5) return false;

			for(int i = 0; i < 3; i++)
			{
				if(!component(t[i], refs[i], hues[i], out[i])) return false;
			}

			alpha = 1;
			if(t.size() == 5)
			{
				if(t[3].ch != '/' || !component(t[4], 1.0f, false, alpha)) return false;
			}

			return true;
		}

		float gamma_a98(float v)
		{
			return std::pow(v, 563.0f / 256.0f);
		}

		float gamma_rec2020(float v)
		{
			const float al = 1.09929682680944f;
			const float be = 0.018053968510807f;
			return v < be * 4.5f ? v / 4.5f : std::pow((v + al - 1) / al, 1 / 0.45f);
		}

		float gamma_prophoto(float v)
		{
			return v <= 16.0f / 512.0f ? v / 16.0f : std::pow(v, 1.8f);
		}

		// preserves sign
		float decode(float v, float (*f)(float))
		{
			return v < 0 ? -f(-v) : f(v);
		}
	} // namespace

	static bool parse_lab_family(const std::string& name, const css_token& tok, web_color& color)
	{
		bool ok_space = name[0] == 'o';
		bool polar = name.back() == 'h';

		// values of 100% for L, a or C, b
		const float refs[3] = {ok_space ? 1.0f : 100.0f, ok_space ? 0.4f : (polar ? 150.0f : 125.0f), ok_space ? 0.4f : 125.0f};
		const bool hues[3] = {false, false, polar};

		float c[3];
		float alpha = 1;
		if(!components(tok.value, refs, hues, c, alpha)) return false;

		float lab[3] = {c[0], c[1], c[2]};
		if(polar)
		{
			float chroma = std::max(0.0f, c[1]);
			float h = c[2] * 3.14159265358979f / 180.0f;
			lab[1] = chroma * std::cos(h);
			lab[2] = chroma * std::sin(h);
		}

		float lin[3];
		if(ok_space)
		{
			lab[0] = std::max(0.0f, std::min(1.0f, lab[0]));
			oklab_to_linear(lab, lin);
		}
		else
		{
			lab[0] = std::max(0.0f, std::min(100.0f, lab[0]));

			float xyz50[3];
			float xyz65[3];

			lab_to_xyz50(lab, xyz50);
			mul(d50_to_d65, xyz50, xyz65);
			mul(xyz65_to_lin_srgb, xyz65, lin);
		}

		color = from_linear_srgb(lin, alpha);
		return true;
	}

	static bool parse_hwb(const css_token& tok, web_color& color)
	{
		const float refs[3] = {1.0f, 100.0f, 100.0f};
		const bool hues[3] = {true, false, false};

		float c[3];
		float alpha = 1;
		if(!components(tok.value, refs, hues, c, alpha)) return false;

		float w = c[1] / 100.0f;
		float bl = c[2] / 100.0f;

		float r;
		float g;
		float b;

		if(w + bl >= 1)
		{
			r = g = b = w / (w + bl);
		}
		else
		{
			hsl_to_rgb(c[0], 100, 50, r, g, b);
			r = r * (1 - w - bl) + w;
			g = g * (1 - w - bl) + w;
			b = b * (1 - w - bl) + w;
		}

		float lin[3] = {srgb_to_linear(r), srgb_to_linear(g), srgb_to_linear(b)};
		color = from_linear_srgb(lin, alpha);
		return true;
	}

	static bool parse_color_space(const css_token& tok, web_color& color)
	{
		css_token_vector t;
		for(const auto& x : tok.value)
		{
			if(x.type != WHITESPACE) t.push_back(x);
		}

		if(t.empty() || t[0].type != IDENT) return false;

		std::string space = lowcase(t[0].ident());
		t.erase(t.begin());

		float c[3];
		float alpha = 1;
		const float refs[3] = {1.0f, 1.0f, 1.0f};
		const bool hues[3] = {false, false, false};
		if(!components(t, refs, hues, c, alpha)) return false;

		float lin[3];
		float xyz[3];
		float a[3];

		if(space == "srgb")
		{
			for(int i = 0; i < 3; i++)
				lin[i] = decode(c[i], srgb_to_linear);
		}
		else if(space == "srgb-linear")
		{
			for(int i = 0; i < 3; i++)
				lin[i] = c[i];
		}
		else if(space == "display-p3")
		{
			for(int i = 0; i < 3; i++)
				a[i] = decode(c[i], srgb_to_linear);

			mul(p3_to_xyz65, a, xyz);
			mul(xyz65_to_lin_srgb, xyz, lin);
		}
		else if(space == "a98-rgb")
		{
			for(int i = 0; i < 3; i++)
				a[i] = decode(c[i], gamma_a98);

			mul(a98_to_xyz65, a, xyz);
			mul(xyz65_to_lin_srgb, xyz, lin);
		}
		else if(space == "rec2020")
		{
			for(int i = 0; i < 3; i++)
				a[i] = decode(c[i], gamma_rec2020);

			mul(rec2020_to_xyz65, a, xyz);
			mul(xyz65_to_lin_srgb, xyz, lin);
		}
		else if(space == "prophoto-rgb")
		{
			float x50[3];
			for(int i = 0; i < 3; i++)
				a[i] = decode(c[i], gamma_prophoto);

			mul(prophoto_to_xyz50, a, x50);
			mul(d50_to_d65, x50, xyz);
			mul(xyz65_to_lin_srgb, xyz, lin);
		}
		else if(space == "xyz" || space == "xyz-d65")
		{
			mul(xyz65_to_lin_srgb, c, lin);
		}
		else if(space == "xyz-d50")
		{
			mul(d50_to_d65, c, xyz);
			mul(xyz65_to_lin_srgb, xyz, lin);
		}
		else
		{
			return false;
		}

		color = from_linear_srgb(lin, alpha);
		return true;
	}

	bool parse_lab_color(const css_token& tok, web_color& color)
	{
		if(tok.type != CV_FUNCTION) return false;

		std::string name = lowcase(tok.name());
		if(name == "lab" || name == "lch" || name == "oklab" || name == "oklch") return parse_lab_family(name, tok, color);
		if(name == "hwb") return parse_hwb(tok, color);
		if(name == "color") return parse_color_space(tok, color);

		return false;
	}

	// <color> && <percentage>?
	static bool parse_mix_color(const css_token_vector& item, web_color& color, float& percent, bool& has_percent,
	                            document_container* container)
	{
		bool has_color = false;
		for(const auto& t : item)
		{
			if(t.type == WHITESPACE) continue;

			css_length len;
			if(!has_color && parse_color(t, color, container))
			{
				has_color = true;
			}
			else if(!has_percent && len.from_token(t, f_length_percentage) &&
			        (len.units() == css_units_percentage || len.units() == css_units_calc))
			{
				percent = static_cast<float>(len.calc_percent(100_px).value());
				has_percent = true;
			}
			else
			{
				return false;
			}
		}

		return has_color && !color.is_current_color;
	}

	// mixes only in srgb, srgb-linear or oklab; hue interpolation is ignored
	bool parse_color_mix(const css_token& tok, web_color& color, document_container* container)
	{
		if(tok.type != CV_FUNCTION || lowcase(tok.name()) != "color-mix")
		{
			return false;
		}

		auto list = parse_comma_separated_list(tok.value);
		if(list.size() != 3)
		{
			return false;
		}

		css_token_vector method;
		for(const auto& t : list[0])
		{
			if(t.type != WHITESPACE) method.push_back(t);
		}

		if(method.size() < 2 || method[0].ident() != "in")
		{
			return false;
		}

		std::string space = method[1].ident();

		enum
		{
			mix_srgb,
			mix_linear,
			mix_oklab
		} mode = mix_srgb;

		if(space == "srgb-linear" || space == "xyz" || space == "xyz-d65" || space == "xyz-d50")
		{
			mode = mix_linear;
		}
		else if(space == "oklab" || space == "oklch" || space == "lab" || space == "lch" || space == "hsl" || space == "hwb")
		{
			mode = mix_oklab;
		}

		web_color colors[2];
		float percents[2] = {0, 0};
		bool has_percent[2] = {false, false};

		for(int i = 0; i < 2; i++)
		{
			if(!parse_mix_color(list[i + 1], colors[i], percents[i], has_percent[i], container)) return false;
		}

		if(!has_percent[0] && !has_percent[1])
		{
			percents[0] = percents[1] = 50;
		}
		else if(!has_percent[0])
		{
			percents[0] = 100 - percents[1];
		}
		else if(!has_percent[1])
		{
			percents[1] = 100 - percents[0];
		}

		percents[0] = std::max(0.0f, percents[0]);
		percents[1] = std::max(0.0f, percents[1]);

		float sum = percents[0] + percents[1];
		if(sum <= 0) return false;

		float alpha_scale = std::min(sum, 100.0f) / 100;
		float w[2] = {percents[0] / sum, percents[1] / sum};

		// premultiplied alpha
		float comp[2][3];
		float alpha[2];
		for(int i = 0; i < 2; i++)
		{
			float rgb[3] = {colors[i].red / 255.0f, colors[i].green / 255.0f, colors[i].blue / 255.0f};
			alpha[i] = colors[i].alpha / 255.0f;

			if(mode != mix_srgb)
			{
				for(auto& c : rgb)
					c = srgb_to_linear(c);
			}

			if(mode == mix_oklab)
			{
				linear_to_oklab(rgb, comp[i]);
			}
			else
			{
				std::copy(rgb, rgb + 3, comp[i]);
			}
		}

		float a = alpha[0] * w[0] + alpha[1] * w[1];
		float res[3] = {0, 0, 0};
		if(a > 0)
		{
			for(int k = 0; k < 3; k++)
			{
				res[k] = (comp[0][k] * alpha[0] * w[0] + comp[1][k] * alpha[1] * w[1]) / a;
			}
		}

		if(mode == mix_oklab)
		{
			float rgb[3];
			oklab_to_linear(res, rgb);
			std::copy(rgb, rgb + 3, res);
		}
		if(mode != mix_srgb)
		{
			for(auto& c : res)
				c = linear_to_srgb(std::max(0.0f, c));
		}

		auto to_byte = [](float v)
		{
			return static_cast<byte>(std::round(clamp(v, 0.0f, 1.0f) * 255));
		};

		color = web_color(to_byte(res[0]), to_byte(res[1]), to_byte(res[2]), to_byte(a * alpha_scale));
		return true;
	}

	// both colors are kept; the used color-scheme picks one when styles are computed
	bool parse_light_dark(const css_token& tok, web_color& color, document_container* container)
	{
		if(tok.type != CV_FUNCTION || lowcase(tok.name()) != "light-dark")
		{
			return false;
		}

		auto list = parse_comma_separated_list(tok.value);
		if(list.size() != 2)
		{
			return false;
		}

		web_color colors[2];
		for(int i = 0; i < 2; i++)
		{
			css_token_vector value;
			for(const auto& t : list[i])
			{
				if(t.type != WHITESPACE) value.push_back(t);
			}

			if(value.size() != 1 || !parse_color(value[0], colors[i], container))
			{
				return false;
			}
		}

		if(colors[0].is_current_color || colors[1].is_current_color) return false;

		color = colors[0].for_scheme(false);
		web_color dark = colors[1].for_scheme(true);

		color.has_dark = true;
		color.dark_red = dark.red;
		color.dark_green = dark.green;
		color.dark_blue = dark.blue;
		color.dark_alpha = dark.alpha;
		return true;
	}

	// relative colors: rgb(from <color> r g b / alpha) and the like
	namespace
	{
		void srgb_to_hsl(float r, float g, float b, float& h, float& s, float& l)
		{
			float mx = std::max({r, g, b});
			float mn = std::min({r, g, b});
			float d = mx - mn;

			l = (mx + mn) / 2;
			h = 0;
			s = 0;

			if(d > 0)
			{
				s = (l == 0 || l == 1) ? 0 : (mx - l) / std::min(l, 1 - l);

				if(mx == r)
					h = (g - b) / d + (g < b ? 6 : 0);
				else if(mx == g)
					h = (b - r) / d + 2;
				else
					h = (r - g) / d + 4;

				h *= 60;
			}
		}

		void lin_srgb_to_lab(const float lin[3], float lab[3])
		{
			const mat3 to_xyz65 = {{0.41239079926595934f, 0.357584339383878f, 0.1804807884018343f},
			                       {0.21263900587151027f, 0.715168678767756f, 0.07219231536073371f},
			                       {0.01933081871559182f, 0.11919477979462598f, 0.9505321522496607f}};
			const mat3 d65_to_d50 = {{1.0479298208405488f, 0.022946793341019088f, -0.05019222954313557f},
			                         {0.029627815688159344f, 0.990434484573249f, -0.01707382502938514f},
			                         {-0.009243058152591178f, 0.015055144896577895f, 0.7518742899580008f}};

			float xyz65[3];
			float xyz50[3];
			mul(to_xyz65, lin, xyz65);
			mul(d65_to_d50, xyz65, xyz50);

			const float k = 24389.0f / 27.0f;
			const float e = 216.0f / 24389.0f;
			const float white[3] = {0.3457f / 0.3585f, 1.0f, (1.0f - 0.3457f - 0.3585f) / 0.3585f};

			float f[3];
			for(int i = 0; i < 3; i++)
			{
				float t = xyz50[i] / white[i];
				f[i] = t > e ? std::cbrt(t) : (k * t + 16) / 116;
			}

			lab[0] = 116 * f[1] - 16;
			lab[1] = 500 * (f[0] - f[1]);
			lab[2] = 200 * (f[1] - f[2]);
		}

		void to_polar(float a, float b, float& c, float& h)
		{
			c = std::sqrt(a * a + b * b);
			h = c < 1e-4f ? 0 : std::atan2(b, a) * 180.0f / 3.14159265358979f;
			if(h < 0) h += 360;
		}

		// inside calc() too
		void substitute_channels(css_token_vector& tokens, const std::vector<std::pair<std::string, float>>& channels)
		{
			for(auto& t : tokens)
			{
				if(t.type == IDENT)
				{
					std::string name = lowcase(t.ident());
					for(const auto& [ch, v] : channels)
					{
						if(name == ch)
						{
							t = css_token(NUMBER, v, css_number_number);
							break;
						}
					}
				}
				else if(t.type == CV_FUNCTION || t.type == ROUND_BLOCK)
				{
					substitute_channels(t.value.vec(), channels);
				}
			}
		}

		bool relative_component(css_token t, const std::vector<std::pair<std::string, float>>& channels, float percent_ref, bool hue,
		                        float& out)
		{
			if(t.type == IDENT && lowcase(t.ident()) == "none")
			{
				out = 0;
				return true;
			}

			css_token_vector one{t};
			substitute_channels(one, channels);
			return component(one[0], percent_ref, hue, out);
		}
	} // namespace

	// the origin color in the components of the function, and what 100% of each is
	static void relative_channels(const std::string& name, const std::string& space, const web_color& origin,
	                              std::vector<std::pair<std::string, float>>& ch, float refs[3], bool hues[3])
	{
		const float r = origin.red / 255.0f;
		const float g = origin.green / 255.0f;
		const float b = origin.blue / 255.0f;
		const float a = origin.alpha / 255.0f;

		float lin[3] = {srgb_to_linear(r), srgb_to_linear(g), srgb_to_linear(b)};

		if(name == "rgb")
		{
			ch = {{"r", origin.red}, {"g", origin.green}, {"b", origin.blue}};
			refs[0] = refs[1] = refs[2] = 255;
		}
		else if(name == "hsl" || name == "hwb")
		{
			float h;
			float s;
			float l;
			srgb_to_hsl(r, g, b, h, s, l);

			if(name == "hsl")
				ch = {{"h", h}, {"s", s * 100}, {"l", l * 100}};
			else
				ch = {{"h", h}, {"w", std::min({r, g, b}) * 100}, {"b", (1 - std::max({r, g, b})) * 100}};

			refs[1] = refs[2] = 100;
			hues[0] = true;
		}
		else if(name == "lab" || name == "lch")
		{
			float lab[3];
			lin_srgb_to_lab(lin, lab);

			if(name == "lab")
			{
				ch = {{"l", lab[0]}, {"a", lab[1]}, {"b", lab[2]}};
				refs[0] = 100;
				refs[1] = refs[2] = 125;
			}
			else
			{
				float c;
				float h;
				to_polar(lab[1], lab[2], c, h);

				ch = {{"l", lab[0]}, {"c", c}, {"h", h}};
				refs[0] = 100;
				refs[1] = 150;
				hues[2] = true;
			}
		}
		else if(name == "oklab" || name == "oklch")
		{
			float lab[3];
			linear_to_oklab(lin, lab);

			if(name == "oklab")
			{
				ch = {{"l", lab[0]}, {"a", lab[1]}, {"b", lab[2]}};
				refs[0] = 1;
				refs[1] = refs[2] = 0.4f;
			}
			else
			{
				float c;
				float h;
				to_polar(lab[1], lab[2], c, h);

				ch = {{"l", lab[0]}, {"c", c}, {"h", h}};
				refs[0] = 1;
				refs[1] = 0.4f;
				hues[2] = true;
			}
		}
		else
		{
			bool linear = space == "srgb-linear";
			ch = {{"r", linear ? lin[0] : r}, {"g", linear ? lin[1] : g}, {"b", linear ? lin[2] : b}};
		}

		ch.push_back({"alpha", a});
	}

	bool parse_relative_color(const css_token& tok, web_color& color, document_container* container)
	{
		if(tok.type != CV_FUNCTION) return false;

		std::string name = lowcase(tok.name());
		if(name == "rgba") name = "rgb";
		if(name == "hsla") name = "hsl";

		static const char* spaces[] = {"rgb", "hsl", "hwb", "lab", "lch", "oklab", "oklch", "color"};
		if(!std::ranges::any_of(spaces, [&](const char* s) { return name == s; })) return false;

		css_token_vector t;
		for(const auto& x : tok.value)
		{
			if(x.type != WHITESPACE) t.push_back(x);
		}

		if(t.size() < 2 || t[0].type != IDENT || lowcase(t[0].ident()) != "from") return false;

		web_color origin;
		if(!parse_color(t[1], origin, container) || origin.is_current_color) return false;

		size_t i = 2;
		std::string space;
		if(name == "color")
		{
			if(i >= t.size() || t[i].type != IDENT) return false;

			space = lowcase(t[i].ident());
			if(space != "srgb" && space != "srgb-linear") return false;

			i++;
		}

		if(t.size() != i + 3 && t.size() != i + 5) return false;
		if(t.size() == i + 5 && t[i + 3].ch != '/') return false;

		std::vector<std::pair<std::string, float>> ch;
		float refs[3] = {1, 1, 1};
		bool hues[3] = {false, false, false};
		relative_channels(name, space, origin, ch, refs, hues);

		float v[3];
		float alpha = origin.alpha / 255.0f;
		for(int k = 0; k < 3; k++)
		{
			if(!relative_component(t[i + k], ch, refs[k], hues[k], v[k])) return false;
		}

		if(t.size() == i + 5 && !relative_component(t[i + 4], ch, 1.0f, false, alpha)) return false;

		// build the absolute function and let its parser convert
		css_token fn(CV_FUNCTION, name);

		auto num = [&](float x)
		{
			return css_token(NUMBER, x, css_number_number);
		};

		auto pct = [&](float x)
		{
			return css_token(PERCENTAGE, x, css_number_number);
		};

		// the parsers don't need whitespace between components
		if(name == "color") fn.value.push_back(css_token(IDENT, space));
		for(int k = 0; k < 3; k++)
		{
			// hsl() and hwb() want percentages here
			bool as_pct = (name == "hsl" || name == "hwb") && k > 0;
			fn.value.push_back(as_pct ? pct(v[k]) : num(v[k]));
		}

		fn.value.push_back(css_token((css_token_type) '/'));
		fn.value.push_back(num(std::max(0.0f, std::min(1.0f, alpha))));

		return parse_func_color(fn, color) || parse_lab_color(fn, color);
	}
} // namespace yurba::html
