#include "html.h"
#include "grid_internal.h"
#include <algorithm>
#include <cmath>

namespace yurba::html
{
	namespace grid
	{
		static std::vector<css_token_vector> split_args(const css_token_vector& tokens)
		{
			std::vector<css_token_vector> ret(1);

			for(const auto& tok : tokens)
			{
				if(tok.type == COMMA)
				{
					ret.emplace_back();
				}
				else if(tok.type != WHITESPACE)
				{
					ret.back().push_back(tok);
				}
			}

			return ret;
		}

		static bool parse_breadth(const css_token& tok, track_breadth& out, bool allow_flex)
		{
			if(tok.type == DIMENSION && lowcase(tok.unit()) == "fr")
			{
				if(!allow_flex || tok.n.number < 0) return false;

				out.kind = track_breadth::k_flex;
				out.flex = tok.n.number;
				return true;
			}

			if(tok.type == IDENT)
			{
				std::string id = tok.ident();

				if(id == "auto")
					out.kind = track_breadth::k_auto;
				else if(id == "min-content")
					out.kind = track_breadth::k_min_content;
				else if(id == "max-content")
					out.kind = track_breadth::k_max_content;
				else
					return false;

				return true;
			}

			css_length len;
			if(len.from_token(tok, f_length_percentage | f_positive))
			{
				out.len = len;
				out.kind = len.has_percentage() ? track_breadth::k_percentage : track_breadth::k_length;
				return true;
			}

			return false;
		}

		static bool parse_track_size(const css_token& tok, track_size& out)
		{
			if(tok.type == CV_FUNCTION)
			{
				std::string name = lowcase(tok.name());

				if(name == "minmax")
				{
					auto args = split_args(tok.value);
					if(args.size() != 2 || args[0].size() != 1 || args[1].size() != 1) return false;
					if(!parse_breadth(args[0][0], out.min, false)) return false;
					if(!parse_breadth(args[1][0], out.max, true)) return false;

					return true;
				}

				if(name == "fit-content")
				{
					auto args = split_args(tok.value);
					if(args.size() != 1 || args[0].size() != 1) return false;

					css_length len;
					if(!len.from_token(args[0][0], f_length_percentage | f_positive)) return false;

					out.min.kind = track_breadth::k_auto;
					out.max.kind = track_breadth::k_fit_content;
					out.max.len = len;
					return true;
				}
			}

			track_breadth b;
			if(!parse_breadth(tok, b, true)) return false;

			if(b.kind == track_breadth::k_flex)
			{
				out.min.kind = track_breadth::k_auto; // <flex> = minmax(auto, <flex>)
				out.max = b;
			}
			else
			{
				out.min = out.max = b;
			}

			return true;
		}

		line_names parse_line_names(const css_token& tok)
		{
			line_names ret;
			for(const auto& t : tok.value)
			{
				if(t.type == IDENT) ret.push_back(t.name());
			}

			return ret;
		}

		bool parse_track_list(const css_token_vector& tokens, track_list& out, bool allow_repeat)
		{
			out = track_list();
			out.names.resize(1);

			if(tokens.empty() ||
			   (tokens.size() == 1 && (tokens[0].ident() == "none" || tokens[0].ident() == "subgrid" || tokens[0].ident() == "masonry")))
			{
				return true;
			}

			for(const auto& tok : tokens)
			{
				if(tok.type == WHITESPACE) continue;

				if(tok.type == SQUARE_BLOCK)
				{
					out.add_names(parse_line_names(tok));
					continue;
				}

				if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "repeat")
				{
					if(!allow_repeat) return false;

					auto args = split_args(tok.value);
					if(args.size() != 2 || args[0].size() != 1) return false;

					track_list inner;
					if(!parse_track_list(args[1], inner, false) || inner.tracks.empty()) return false;

					inner.names.resize(inner.tracks.size() + 1);

					const css_token& count = args[0][0];
					if(count.type == NUMBER && count.n.number_type == css_number_integer && count.n.number >= 1)
					{
						int n = static_cast<int>(std::min(count.n.number, 10000.0f));
						for(int i = 0; i < n && out.tracks.size() < static_cast<size_t>(max_tracks); i++)
						{
							for(size_t t = 0; t < inner.tracks.size(); t++)
							{
								out.add_names(inner.names[t]);
								out.add_track(inner.tracks[t]);
							}

							out.add_names(inner.names.back());
						}
					}
					else if(count.ident() == "auto-fill" || count.ident() == "auto-fit")
					{
						if(out.has_auto_repeat) return false; // only one auto repeat is allowed

						// <auto-repeat> only takes <fixed-size> tracks
						auto fixed = [](const track_breadth& b)
						{
							return b.kind == track_breadth::k_length || b.kind == track_breadth::k_percentage;
						};

						for(const auto& t : inner.tracks)
						{
							if(!fixed(t.min) && !(fixed(t.max) && t.min.kind != track_breadth::k_flex)) return false;
						}

						out.has_auto_repeat = true;
						out.auto_fit = count.ident() == "auto-fit";
						out.auto_repeat_pos = out.tracks.size();
						out.repeat_tracks = inner.tracks;
						out.repeat_names = inner.names;
					}
					else
					{
						return false;
					}

					continue;
				}

				track_size ts;
				if(!parse_track_size(tok, ts)) return false;

				out.add_track(ts);
			}

			out.names.resize(out.tracks.size() + 1);
			return true;
		}

		grid_line parse_grid_line(const css_token_vector& tokens)
		{
			grid_line ret;
			for(const auto& tok : tokens)
			{
				if(tok.type == WHITESPACE) continue;

				if(tok.type == IDENT)
				{
					std::string id = tok.ident();
					if(id == "auto") continue;

					if(id == "span")
					{
						ret.is_span = true;
					}
					else
					{
						ret.name = tok.name();
					}

					ret.is_auto = false;
				}
				else if(tok.type == NUMBER && tok.n.number_type == css_number_integer)
				{
					ret.number =
						static_cast<int>(std::max(-static_cast<float>(max_tracks), std::min(tok.n.number, static_cast<float>(max_tracks))));
					ret.is_auto = false;
				}
				else
				{
					return {}; // invalid -> auto
				}
			}

			if(ret.is_span && ret.number <= 0) ret.number = 1;
			if(!ret.is_span && !ret.is_auto && ret.number == 0 && ret.name.empty()) return {};

			return ret;
		}

		// -1: none
		static int resolve_line(const grid_line& line, bool is_start, const axis_info& axis)
		{
			int explicit_lines = static_cast<int>(axis.tracks.size()) + 1;

			if(!line.name.empty())
			{
				if(line.number == 0)
				{
					int idx = axis.find_line(line.name + (is_start ? "-start" : "-end"), 1);
					if(idx >= 0) return idx;
				}

				int idx = axis.find_line(line.name, line.number);
				if(idx >= 0) return idx;

				// not enough lines with the name: all implicit lines have it
				int count = 0;
				for(const auto& ln : axis.names)
					count += std::ranges::contains(ln, line.name) ? 1 : 0;

				const int n = line.number == 0 ? 1 : line.number;
				if(n > 0) return explicit_lines - 1 + (n - count);

				return 0; // implicit lines before the grid aren't supported
			}

			if(line.number > 0) return line.number - 1;
			if(line.number < 0) return std::max(0, explicit_lines + line.number);

			return -1;
		}

		placement resolve_placement(const grid_line& start, const grid_line& end, const axis_info& axis)
		{
			int explicit_lines = static_cast<int>(axis.tracks.size()) + 1;

			placement ret;

			bool start_definite = !start.is_auto && !start.is_span;
			bool end_definite = !end.is_auto && !end.is_span;
			int s = start_definite ? resolve_line(start, true, axis) : -1;
			int e = end_definite ? resolve_line(end, false, axis) : -1;

			if(s < 0) start_definite = false;
			if(e < 0) end_definite = false;

			if(start_definite && end_definite)
			{
				if(e < s) std::swap(s, e);
				if(e == s) e = s + 1;
				ret.definite = true;

				ret.start = s;
				ret.span = e - s;
			}
			else if(start_definite)
			{
				ret.definite = true;
				ret.start = s;
				ret.span = end.is_span && end.name.empty() ? end.number : 1;

				if(end.is_span && !end.name.empty())
				{
					// lines past the explicit grid all have the name
					int n = std::max(1, end.number);
					int line = s;
					for(int i = s + 1; i < static_cast<int>(axis.names.size()) && n > 0; i++)
					{
						const auto& ln = axis.names[static_cast<size_t>(i)];
						if(std::ranges::contains(ln, end.name) && --n == 0) line = i;
					}

					if(n > 0) line = std::max(s, explicit_lines - 1) + n;
					ret.span = line - s;
				}
			}
			else if(end_definite)
			{
				ret.definite = true;
				ret.span = start.is_span && start.name.empty() ? start.number : 1;

				if(start.is_span && !start.name.empty())
				{
					int n = std::max(1, start.number);
					int line = 0;
					for(int i = std::min(e, static_cast<int>(axis.names.size())) - 1; i >= 0 && n > 0; i--)
					{
						const auto& ln = axis.names[static_cast<size_t>(i)];
						if(std::ranges::contains(ln, start.name) && --n == 0) line = i;
					}

					ret.span = std::max(1, e - line);
				}

				ret.start = std::max(0, e - ret.span);
				ret.span = e - ret.start;
			}
			else
			{
				ret.definite = false;
				if(start.is_span && start.name.empty())
					ret.span = start.number;
				else if(end.is_span && end.name.empty())
					ret.span = end.number;
			}

			ret.span = std::max(1, std::min(ret.span, max_tracks));
			if(ret.definite)
			{
				ret.start = std::max(0, std::min(ret.start, max_tracks - 1));
				ret.span = std::min(ret.span, max_tracks - ret.start);
			}

			return ret;
		}

		void parse_areas(const css_token_vector& tokens, std::map<std::string, area_rect>& areas, int& rows, int& cols)
		{
			rows = cols = 0;
			std::vector<std::vector<std::string>> grid;

			for(const auto& tok : tokens)
			{
				if(tok.type != STRING) continue;

				std::vector<std::string> row;
				const std::string& s = tok.str();

				size_t i = 0;
				while(i < s.size())
				{
					if(isspace(static_cast<unsigned char>(s[i])))
					{
						i++;
						continue;
					}

					size_t b = i;
					if(s[i] == '.')
					{
						while(i < s.size() && s[i] == '.')
							i++;

						row.emplace_back(".");
					}
					else
					{
						while(i < s.size() && !isspace(static_cast<unsigned char>(s[i])) && s[i] != '.')
							i++;

						row.push_back(s.substr(b, i - b));
					}
				}

				if(!grid.empty() && row.size() != grid[0].size()) return; // invalid declaration

				grid.push_back(row);
			}

			if(grid.empty()) return;

			rows = static_cast<int>(grid.size());
			cols = static_cast<int>(grid[0].size());

			for(int r = 0; r < rows; r++)
			{
				for(int c = 0; c < cols; c++)
				{
					const auto& name = grid[r][c];
					if(name == ".") continue;

					auto it = areas.find(name);
					if(it == areas.end())
					{
						areas[name] = {r, r + 1, c, c + 1};
					}
					else
					{
						it->second.row_start = std::min(it->second.row_start, r);
						it->second.row_end = std::max(it->second.row_end, r + 1);
						it->second.col_start = std::min(it->second.col_start, c);
						it->second.col_end = std::max(it->second.col_end, c + 1);
					}
				}
			}
		}

		static int auto_repeat_count(const track_list& list, float avail, bool avail_definite, float gap, const render_item* container,
		                             float min_avail)
		{
			auto fixed_size = [&](const track_size& t)
			{
				auto px = [&](const track_breadth& b)
				{
					if(b.kind == track_breadth::k_length) return to_px(b.len, container, 0);
					if(b.kind == track_breadth::k_percentage && avail_definite) return to_px(b.len, container, avail);
					return -1.0f;
				};

				float most = px(t.max);
				float least = px(t.min);

				return most >= 0 ? std::max(most, least) : std::max(least, 0.0f);
			};

			float other = 0;
			for(const auto& t : list.tracks)
				other += fixed_size(t);

			float rep = 0;
			for(const auto& t : list.repeat_tracks)
				rep += fixed_size(t);

			int count = 1;
			if(avail_definite && rep > 0)
			{
				float other_gaps = gap * static_cast<float>(list.tracks.size());
				float n = (avail - other - other_gaps + gap) / (rep + gap * static_cast<float>(list.repeat_tracks.size()));
				float f = std::floor(n + 0.001f);
				count = f >= 1000 ? 1000 : (f >= 1 ? static_cast<int>(f) : 1); // no float->int UB
			}
			else if(!avail_definite && min_avail > 0 && rep > 0)
			{
				float other_gaps = gap * static_cast<float>(list.tracks.size());
				float n = (min_avail - other - other_gaps + gap) / (rep + gap * static_cast<float>(list.repeat_tracks.size()));
				float c = std::ceil(n - 0.001f);
				count = c >= 1000 ? 1000 : (c >= 1 ? static_cast<int>(c) : 1);
			}

			return count;
		}

		static axis_info expand_auto_repeat(const track_list& list, int count)
		{
			axis_info expanded;
			expanded.names.resize(1);

			auto add_names = [&](const line_names& ln)
			{
				auto& dst = expanded.names.back();
				dst.insert(dst.end(), ln.begin(), ln.end());
			};

			for(size_t i = 0; i <= list.tracks.size(); i++)
			{
				if(i == list.auto_repeat_pos)
				{
					for(int r = 0; r < count && expanded.tracks.size() < static_cast<size_t>(max_tracks); r++)
					{
						for(size_t t = 0; t < list.repeat_tracks.size(); t++)
						{
							add_names(list.repeat_names[t]);
							expanded.tracks.push_back(list.repeat_tracks[t]);
							expanded.auto_fit.push_back(list.auto_fit);
							expanded.names.emplace_back();
						}

						add_names(list.repeat_names.back());
					}
				}

				if(i < list.names.size()) add_names(list.names[i]);

				if(i < list.tracks.size())
				{
					expanded.tracks.push_back(list.tracks[i]);
					expanded.auto_fit.push_back(false);
					expanded.names.emplace_back();
				}
			}

			return expanded;
		}

		axis_info build_axis(const track_list& list, const css_token_vector& auto_tokens, int min_tracks, float avail, bool avail_definite,
		                     float gap, const render_item* container, float min_avail)
		{
			axis_info axis;
			axis.tracks = list.tracks;
			axis.names = list.names;
			axis.auto_fit.assign(axis.tracks.size(), false);

			if(list.has_auto_repeat)
			{
				axis_info expanded = expand_auto_repeat(list, auto_repeat_count(list, avail, avail_definite, gap, container, min_avail));

				axis.tracks = expanded.tracks;
				axis.names = expanded.names;
				axis.auto_fit = expanded.auto_fit;
			}

			track_list auto_list;
			if(parse_track_list(auto_tokens, auto_list, false)) axis.auto_sizes = auto_list.tracks;

			// areas may define more tracks than the template; grid-auto-* sizes them
			size_t template_count = axis.tracks.size();
			while(static_cast<int>(axis.tracks.size()) < min_tracks)
			{
				size_t i = axis.tracks.size() - template_count;
				track_size ts;
				if(!axis.auto_sizes.empty()) ts = axis.auto_sizes[i % axis.auto_sizes.size()];

				axis.tracks.push_back(ts);
				axis.auto_fit.push_back(false);
			}

			axis.names.resize(axis.tracks.size() + 1);
			return axis;
		}

		bool is_subgrid_value(const css_token_vector& tokens)
		{
			for(const auto& t : tokens)
			{
				if(t.type == WHITESPACE) continue;

				return t.type == IDENT && t.ident() == "subgrid";
			}

			return false;
		}

		// subgrid <line-name-list>: span + 1 names
		std::vector<line_names> subgrid_line_names(const css_token_vector& tokens, int span)
		{
			std::vector<line_names> before;
			std::vector<line_names> fill;
			std::vector<line_names> after;
			bool seen_fill = false;
			bool seen_subgrid = false;

			for(const auto& tok : tokens)
			{
				if(tok.type == WHITESPACE) continue;

				if(!seen_subgrid)
				{
					seen_subgrid = true;
					continue;
				}

				auto& dst = seen_fill ? after : before;

				if(tok.type == SQUARE_BLOCK)
					dst.push_back(parse_line_names(tok));
				else if(tok.type == CV_FUNCTION && lowcase(tok.name()) == "repeat")
				{
					auto args = split_args(tok.value);
					if(args.size() != 2 || args[0].size() != 1) continue;

					std::vector<line_names> group;
					for(const auto& t : args[1])
					{
						if(t.type == SQUARE_BLOCK) group.push_back(parse_line_names(t));
					}

					const css_token& count = args[0][0];
					if(count.ident() == "auto-fill" && !seen_fill)
					{
						seen_fill = true;
						fill = group;
					}
					else if(count.type == NUMBER && count.n.number >= 1)
					{
						for(int i = 0; i < static_cast<int>(std::min(count.n.number, 1000.0f)); i++)
						{
							dst.insert(dst.end(), group.begin(), group.end());
						}
					}
				}
			}

			std::vector<line_names> ret = before;
			const int lines = span + 1;

			if(!fill.empty())
			{
				int room = lines - static_cast<int>(before.size() + after.size());
				for(int n = room / static_cast<int>(fill.size()); n > 0; n--)
					ret.insert(ret.end(), fill.begin(), fill.end());
			}

			ret.insert(ret.end(), after.begin(), after.end());
			ret.resize(static_cast<size_t>(std::max(lines, 0)));
			return ret;
		}

		void subgrid_tracks(track_list& list, const std::vector<float>& sizes, int span)
		{
			list = track_list();
			int n = sizes.empty() ? span : static_cast<int>(sizes.size());

			for(int i = 0; i < n; i++)
			{
				track_size ts;
				if(!sizes.empty())
				{
					ts.min.kind = ts.max.kind = track_breadth::k_length;
					ts.min.len = ts.max.len = css_length(std::max(0.0f, sizes[static_cast<size_t>(i)]), css_units_px);
				}

				list.add_track(ts);
			}

			list.names.resize(list.tracks.size() + 1);
		}
	} // namespace grid

	using namespace grid;

	bool grid_tracks_valid(const css_token_vector& tokens, bool auto_tracks)
	{
		if(!auto_tracks && is_subgrid_value(tokens)) return true;

		track_list list;
		return parse_track_list(tokens, list, !auto_tracks);
	}
} // namespace yurba::html
