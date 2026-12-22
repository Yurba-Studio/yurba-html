// A static font from a variable one: outlines, metrics and kerning at the given axis values.
#include "sfnt_internal.h"
#include <set>
#include <algorithm>
#include <cmath>

namespace yurba::html::sfnt
{
	namespace
	{
		struct point
		{
				float x;
				float y;
		};

		// Points, deltas and records handled for one font. Glyphs, variation tuples and GPOS tables may share the same
		// bytes, so a small crafted font can ask for hours of work.
		struct work_budget
		{
				size_t left = size_t(1) << 28;
				bool exhausted = false;

				bool spend(size_t n)
				{
					if(n > left) exhausted = true;
					if(exhausted) return false;

					left -= n;
					return true;
				}
		};

		// points: the outline points, or a composite's component offsets, then 4 phantom points
		struct glyph
		{
				bool composite = false;
				bool empty = true;
				int16_t bbox[4] = {0, 0, 0, 0};
				std::vector<uint16_t> end_points;
				std::vector<uint8_t> on_curve;
				std::string components;
				std::vector<point> points;
		};

		// pos: after the header
		bool parse_simple_glyph(const std::string& data, size_t pos, int16_t contours, glyph& g)
		{
			for(int i = 0; i < contours; i++, pos += 2)
				g.end_points.push_back(u16(data, pos));

			size_t num_points = g.end_points.empty() ? 0 : g.end_points.back() + 1u;

			pos += 2 + u16(data, pos); // instructions

			std::vector<uint8_t> flags;
			while(flags.size() < num_points)
			{
				if(pos >= data.size()) return false;

				uint8_t flag = u8(data, pos++);
				flags.push_back(flag);

				if(flag & 0x08)
				{
					uint8_t repeat = u8(data, pos++);
					while(repeat-- && flags.size() < num_points)
						flags.push_back(flag);
				}
			}

			g.points.resize(num_points);
			int value = 0;
			for(size_t i = 0; i < num_points; i++)
			{
				if(flags[i] & 0x02)
				{
					int d = u8(data, pos++);
					value += (flags[i] & 0x10) ? d : -d;
				}
				else if(!(flags[i] & 0x10))
				{
					value += i16(data, pos);
					pos += 2;
				}

				g.points[i].x = float(value);
			}

			value = 0;
			for(size_t i = 0; i < num_points; i++)
			{
				if(flags[i] & 0x04)
				{
					int d = u8(data, pos++);
					value += (flags[i] & 0x20) ? d : -d;
				}
				else if(!(flags[i] & 0x20))
				{
					value += i16(data, pos);
					pos += 2;
				}

				g.points[i].y = float(value);
			}

			if(pos > data.size()) return false;

			for(auto f : flags)
				g.on_curve.push_back(f & 0x01);

			return true;
		}

		bool parse_composite_glyph(const std::string& data, size_t pos, glyph& g)
		{
			g.composite = true;
			size_t start = pos;
			uint16_t flags;
			do
			{
				if(pos + 4 > data.size()) return false;

				flags = u16(data, pos);
				pos += 4;

				float dx = 0;
				float dy = 0;
				if(flags & 0x0001)
				{
					dx = i16(data, pos);
					dy = i16(data, pos + 2);
					pos += 4;
				}
				else
				{
					dx = int8_t(u8(data, pos));
					dy = int8_t(u8(data, pos + 1));
					pos += 2;
				}

				if(!(flags & 0x0002)) dx = dy = 0; // point numbers, not offsets
				g.points.push_back({dx, dy});

				if(flags & 0x0008)
					pos += 2;
				else if(flags & 0x0040)
					pos += 4;
				else if(flags & 0x0080)
					pos += 8;

				if(pos > data.size()) return false; // put_glyph relies on complete records
			} while(flags & 0x0020);

			g.components = data.substr(start, pos - start);

			return true;
		}

		bool parse_glyph(const std::string& data, glyph& g)
		{
			if(data.size() < 10) return true; // empty glyph

			g.empty = false;
			int16_t contours = i16(data, 0);
			for(int i = 0; i < 4; i++)
				g.bbox[i] = i16(data, 2 + i * 2);

			const size_t pos = 10;
			return contours >= 0 ? parse_simple_glyph(data, pos, contours, g) : parse_composite_glyph(data, pos, g);
		}

		void put_glyph(std::string& out, const glyph& g)
		{
			if(g.empty) return;

			size_t num_points = g.points.size() - 4;
			if(!g.composite)
			{
				int16_t bbox[4] = {0, 0, 0, 0};
				for(size_t i = 0; i < num_points; i++)
				{
					int16_t x = int16_t(std::lround(g.points[i].x));
					int16_t y = int16_t(std::lround(g.points[i].y));

					if(i == 0 || x < bbox[0]) bbox[0] = x;
					if(i == 0 || y < bbox[1]) bbox[1] = y;
					if(i == 0 || x > bbox[2]) bbox[2] = x;
					if(i == 0 || y > bbox[3]) bbox[3] = y;
				}

				put16(out, uint16_t(g.end_points.size()));

				for(auto b : bbox)
					put16(out, uint16_t(b));
				for(auto e : g.end_points)
					put16(out, e);

				put16(out, 0); // no instructions: hinting doesn't fit the new outlines

				for(size_t i = 0; i < num_points; i++)
					out += char(g.on_curve[i]); // x and y as int16 deltas

				int prev = 0;
				for(size_t i = 0; i < num_points; i++)
				{
					int x = int(std::lround(g.points[i].x));
					put16(out, uint16_t(int16_t(x - prev)));
					prev = x;
				}

				prev = 0;
				for(size_t i = 0; i < num_points; i++)
				{
					int y = int(std::lround(g.points[i].y));
					put16(out, uint16_t(int16_t(y - prev)));
					prev = y;
				}
			}
			else
			{
				put16(out, 0xFFFF);
				for(auto b : g.bbox)
					put16(out, uint16_t(b));

				const std::string& c = g.components;
				size_t pos = 0;
				size_t idx = 0;
				uint16_t flags;
				do
				{
					flags = u16(c, pos);
					uint16_t index = u16(c, pos + 2);
					pos += 4;

					int a1;
					int a2;
					if(flags & 0x0001)
					{
						a1 = i16(c, pos);
						a2 = i16(c, pos + 2);
						pos += 4;
					}
					else
					{
						a1 = (flags & 0x0002) ? int8_t(u8(c, pos)) : u8(c, pos);
						a2 = (flags & 0x0002) ? int8_t(u8(c, pos + 1)) : u8(c, pos + 1);
						pos += 2;
					}

					if(flags & 0x0002)
					{
						a1 = int(std::lround(g.points[idx].x));
						a2 = int(std::lround(g.points[idx].y));
					}

					// arguments are always written as words, instructions are removed
					put16(out, uint16_t((flags | 0x0001) & ~0x0100));
					put16(out, index);
					put16(out, uint16_t(int16_t(a1)));
					put16(out, uint16_t(int16_t(a2)));

					size_t scale = (flags & 0x0008) ? 2 : (flags & 0x0040) ? 4 : (flags & 0x0080) ? 8 : 0;
					if(pos + scale > c.size()) break;

					out += c.substr(pos, scale);
					pos += scale;
					idx++;
				} while(flags & 0x0020);
			}

			out.append((4 - out.size() % 4) % 4, '\0');
		}

		// gvar's inferred deltas for unreferenced points
		void infer_deltas(const glyph& g, const std::vector<bool>& touched, std::vector<point>& deltas)
		{
			size_t start = 0;
			for(uint16_t end_pt : g.end_points)
			{
				size_t end = end_pt;
				if(end < start || end >= g.points.size() - 4) break;

				std::vector<size_t> refs;
				for(size_t i = start; i <= end; i++)
				{
					if(touched[i]) refs.push_back(i);
				}

				if(!refs.empty() && refs.size() < end - start + 1)
				{
					size_t after = 0; // in refs: the first touched point after i
					for(size_t i = start; i <= end; i++)
					{
						if(touched[i])
						{
							after++;
							continue;
						}

						// the nearest touched points before and after, cyclic within the contour
						const size_t prev = after > 0 ? refs[after - 1] : refs.back();
						const size_t next = after < refs.size() ? refs[after] : refs.front();

						for(int axis = 0; axis < 2; axis++)
						{
							auto coord = [&](size_t k)
							{
								return axis ? g.points[k].y : g.points[k].x;
							};
							auto delta = [&](size_t k)
							{
								return axis ? deltas[k].y : deltas[k].x;
							};

							float c = coord(i);
							float c1 = coord(prev);
							float c2 = coord(next);
							float d1 = delta(prev);
							float d2 = delta(next);

							float d;
							if(c1 == c2)
							{
								d = d1 == d2 ? d1 : 0;
							}
							else
							{
								if(c1 > c2)
								{
									std::swap(c1, c2);
									std::swap(d1, d2);
								}

								if(c <= c1)
									d = d1;
								else if(c >= c2)
									d = d2;
								else
									d = d1 + (c - c1) * (d2 - d1) / (c2 - c1);
							}

							(axis ? deltas[i].y : deltas[i].x) = d;
						}
					}
				}

				start = end + 1;
			}
		}

		bool read_points(const std::string& s, size_t& pos, std::vector<uint16_t>& points, bool& all)
		{
			points.clear();
			uint16_t count = u8(s, pos++);

			if(count == 0)
			{
				all = true;
				return true;
			}

			all = false;
			if(count & 0x80) count = uint16_t(((count & 0x7F) << 8) | u8(s, pos++));

			uint16_t last = 0;
			while(points.size() < count)
			{
				if(pos >= s.size()) return false;

				uint8_t ctrl = u8(s, pos++);
				int run = (ctrl & 0x7F) + 1;
				bool words = (ctrl & 0x80) != 0;

				for(int i = 0; i < run && points.size() < count; i++)
				{
					last += words ? u16(s, pos) : u8(s, pos);
					pos += words ? 2 : 1;
					points.push_back(last);
				}
			}

			return true;
		}

		bool read_deltas(const std::string& s, size_t& pos, size_t count, std::vector<float>& deltas)
		{
			deltas.clear();
			while(deltas.size() < count)
			{
				if(pos >= s.size()) return false;

				uint8_t ctrl = u8(s, pos++);
				int run = (ctrl & 0x3F) + 1;

				for(int i = 0; i < run && deltas.size() < count; i++)
				{
					if(ctrl & 0x80)
					{
						deltas.push_back(0);
					}
					else if(ctrl & 0x40)
					{
						deltas.push_back(i16(s, pos));
						pos += 2;
					}
					else
					{
						deltas.push_back(int8_t(u8(s, pos)));
						pos++;
					}
				}
			}

			return true;
		}

		float tuple_scalar(const std::vector<float>& coords, const std::vector<float>& peak, const std::vector<float>* start,
		                   const std::vector<float>* end)
		{
			float scalar = 1;
			for(size_t a = 0; a < coords.size(); a++)
			{
				float p = peak[a];
				if(p == 0) continue;

				float v = coords[a];
				if(v == 0) return 0;

				if(start && end)
				{
					float s = (*start)[a];
					float e = (*end)[a];
					if(s > p || p > e || (s < 0 && e > 0)) continue;
					if(v < s || v > e) return 0;

					if(v < p)
						scalar *= (v - s) / (p - s);
					else if(v > p)
						scalar *= (e - v) / (e - p);
				}
				else
				{
					if(v < std::min(0.0f, p) || v > std::max(0.0f, p)) return 0;
					scalar *= v / p;
				}
			}

			return scalar;
		}

		struct item_variations
		{
				work_budget& work;
				const std::string* t = nullptr;
				size_t base = 0;
				std::vector<float> region_scalars;

				explicit item_variations(work_budget& w) : work(w) {}

				bool init(const std::string& table, size_t store, const std::vector<float>& coords)
				{
					if(!store || store + 8 > table.size() || u16(table, store) != 1) return false;

					t = &table;
					base = store;

					size_t regions = store + u32(table, store + 2);
					uint16_t axis_count = u16(table, regions);
					uint16_t count = u16(table, regions + 2);
					if(axis_count != coords.size() || regions + 4 + size_t(count) * axis_count * 6 > table.size()) return false;

					for(uint16_t r = 0; r < count; r++)
					{
						std::vector<float> start;
						std::vector<float> peak;
						std::vector<float> end;
						for(uint16_t a = 0; a < axis_count; a++)
						{
							size_t p = regions + 4 + (size_t(r) * axis_count + a) * 6;
							start.push_back(f2dot14(table, p));
							peak.push_back(f2dot14(table, p + 2));
							end.push_back(f2dot14(table, p + 4));
						}

						region_scalars.push_back(tuple_scalar(coords, peak, &start, &end));
					}

					return true;
				}

				float delta(uint16_t outer, uint16_t inner) const
				{
					if(!t || outer >= u16(*t, base + 6)) return 0;

					size_t data = base + u32(*t, base + 8 + outer * 4u);
					uint16_t items = u16(*t, data);
					uint16_t word_field = u16(*t, data + 2);
					uint16_t count = u16(*t, data + 4);
					bool long_words = (word_field & 0x8000) != 0;
					uint16_t words = std::min<uint16_t>(word_field & 0x7FFF, count);

					if(inner >= items) return 0;

					size_t row_size = long_words ? words * 4u + (count - words) * 2u : words * 2u + (count - words);
					size_t pos = data + 6 + count * 2u + inner * row_size;
					if(pos + row_size > t->size() || !work.spend(count)) return 0;

					float sum = 0;
					for(uint16_t i = 0; i < count; i++)
					{
						int32_t d;
						if(i < words)
						{
							d = long_words ? int32_t(u32(*t, pos)) : i16(*t, pos);
							pos += long_words ? 4 : 2;
						}
						else
						{
							d = long_words ? i16(*t, pos) : int8_t(u8(*t, pos));
							pos += long_words ? 2 : 1;
						}

						uint16_t region = u16(*t, data + 6 + i * 2u);
						if(region < region_scalars.size()) sum += region_scalars[region] * float(d);
					}

					return sum;
				}
		};

		size_t value_record_size(uint16_t format)
		{
			size_t n = 0;
			for(int b = 0; b < 8; b++)
			{
				if(format & (1 << b)) n += 2;
			}
			return n;
		}

		// parent: the table the device offsets are from; done keeps a shared record from getting deltas twice
		void instance_value_record(std::string& gpos, size_t rec, uint16_t format, size_t parent, const item_variations& ivs,
		                           std::set<size_t>& done)
		{
			// a record costs a search in done
			if(!(format & 0xF0) || !ivs.work.spend(16) || !done.insert(rec).second) return;

			// XPlacement, YPlacement, XAdvance, YAdvance, then their device offsets
			size_t field[4];
			size_t pos = rec;
			for(int b = 0; b < 4; b++)
			{
				field[b] = (format & (1 << b)) ? pos : 0;
				if(format & (1 << b)) pos += 2;
			}

			for(int b = 0; b < 4; b++)
			{
				if(!(format & (0x10 << b))) continue;

				uint16_t off = u16(gpos, pos);
				pos += 2;
				size_t dev = parent + off;
				if(!off || !field[b] || u16(gpos, dev + 4) != 0x8000) continue;

				int v = i16(gpos, field[b]) + int(std::lround(ivs.delta(u16(gpos, dev), u16(gpos, dev + 2))));
				set16(gpos, field[b], uint16_t(int16_t(std::clamp(v, -32768, 32767))));
			}
		}

		void instance_gpos_subtable(std::string& gpos, size_t st, uint16_t type, const item_variations& ivs, std::set<size_t>& done,
		                            int depth = 0)
		{
			if(st + 8 > gpos.size() || depth > 1 || !ivs.work.spend(1)) return;

			uint16_t format = u16(gpos, st);

			if(type == 9)
			{
				// extension
				if(format == 1) instance_gpos_subtable(gpos, st + u32(gpos, st + 4), u16(gpos, st + 2), ivs, done, depth + 1);
				return;
			}

			if(type == 1)
			{
				uint16_t vf = u16(gpos, st + 4);
				if(format == 1)
					instance_value_record(gpos, st + 6, vf, st, ivs, done);
				else if(format == 2)
				{
					size_t size = value_record_size(vf);
					for(uint16_t i = 0, n = u16(gpos, st + 6); i < n && st + 8 + (i + 1) * size <= gpos.size() && ivs.work.spend(1); i++)
					{
						instance_value_record(gpos, st + 8 + i * size, vf, st, ivs, done);
					}
				}
			}
			else if(type == 2)
			{
				uint16_t vf1 = u16(gpos, st + 4);
				uint16_t vf2 = u16(gpos, st + 6);
				size_t s1 = value_record_size(vf1);
				size_t s2 = value_record_size(vf2);

				if(!((vf1 | vf2) & 0xF0)) return;

				if(format == 1)
				{
					for(uint16_t i = 0, sets = u16(gpos, st + 8); i < sets && ivs.work.spend(1); i++)
					{
						size_t ps = st + u16(gpos, st + 10 + i * 2u);
						for(uint16_t j = 0, n = u16(gpos, ps); j < n; j++)
						{
							size_t rec = ps + 2 + j * (2 + s1 + s2);
							if(rec + 2 + s1 + s2 > gpos.size() || !ivs.work.spend(1)) break;

							instance_value_record(gpos, rec + 2, vf1, ps, ivs, done);
							instance_value_record(gpos, rec + 2 + s1, vf2, ps, ivs, done);
						}
					}
				}
				else if(format == 2)
				{
					size_t records = size_t(u16(gpos, st + 12)) * u16(gpos, st + 14);
					size_t rec = st + 16;
					for(size_t i = 0; i < records && rec + s1 + s2 <= gpos.size() && ivs.work.spend(1); i++, rec += s1 + s2)
					{
						instance_value_record(gpos, rec, vf1, st, ivs, done);
						instance_value_record(gpos, rec + s1, vf2, st, ivs, done);
					}
				}
			}
		}

		// single and pair adjustments get their deltas; anchors keep the default instance's values
		void instance_gpos(std::string& gpos, const item_variations& ivs)
		{
			std::set<size_t> done;
			size_t list = u16(gpos, 8);
			if(!list) return;

			for(uint16_t i = 0, count = u16(gpos, list); i < count && ivs.work.spend(1); i++)
			{
				size_t lookup = list + u16(gpos, list + 2 + i * 2u);
				uint16_t type = u16(gpos, lookup);

				for(uint16_t k = 0, n = u16(gpos, lookup + 4); k < n && ivs.work.spend(1); k++)
				{
					instance_gpos_subtable(gpos, lookup + u16(gpos, lookup + 6 + k * 2u), type, ivs, done);
				}
			}
		}

		bool apply_glyph_variations(const std::string& var, const std::vector<float>& coords,
		                            const std::vector<std::vector<float>>& shared_tuples, glyph& g, work_budget& work)
		{
			if(!work.spend(var.size())) return false;
			if(var.size() < 4) return true;

			size_t num_points = g.points.size();
			uint16_t tuple_count = u16(var, 0);
			size_t data_pos = u16(var, 2);
			size_t header_pos = 4;
			size_t axes = coords.size();

			std::vector<uint16_t> shared_points;
			bool shared_all = true;
			if(tuple_count & 0x8000)
			{
				if(!read_points(var, data_pos, shared_points, shared_all)) return false;
			}

			std::vector<point> total(num_points, point{0, 0});
			for(int t = 0; t < (tuple_count & 0x0FFF); t++)
			{
				if(!work.spend(axes + 1)) return false;

				uint16_t data_size = u16(var, header_pos);
				uint16_t index = u16(var, header_pos + 2);
				header_pos += 4;

				std::vector<float> peak;
				std::vector<float> start;
				std::vector<float> end;
				if(index & 0x8000)
				{
					for(size_t a = 0; a < axes; a++)
						peak.push_back(f2dot14(var, header_pos + a * 2));

					header_pos += axes * 2;
				}
				else
				{
					if((index & 0x0FFF) >= shared_tuples.size()) return false;
					peak = shared_tuples[index & 0x0FFF];
				}

				bool intermediate = (index & 0x4000) != 0;
				if(intermediate)
				{
					for(size_t a = 0; a < axes; a++)
						start.push_back(f2dot14(var, header_pos + a * 2));

					header_pos += axes * 2;

					for(size_t a = 0; a < axes; a++)
						end.push_back(f2dot14(var, header_pos + a * 2));

					header_pos += axes * 2;
				}

				size_t this_data = data_pos;
				data_pos += data_size;

				float scalar = tuple_scalar(coords, peak, intermediate ? &start : nullptr, intermediate ? &end : nullptr);
				if(scalar == 0) continue;

				std::vector<uint16_t> points;
				bool all = shared_all;
				if(!(index & 0x2000))
					points = shared_points;
				else if(!read_points(var, this_data, points, all))
					return false;

				size_t count = all ? num_points : points.size();
				if(!work.spend(num_points + count)) return false;

				std::vector<float> dx;
				std::vector<float> dy;
				if(!read_deltas(var, this_data, count, dx) || !read_deltas(var, this_data, count, dy)) return false;

				std::vector<point> deltas(num_points, point{0, 0});
				std::vector<bool> touched(num_points, all);
				for(size_t i = 0; i < count; i++)
				{
					size_t p = all ? i : points[i];
					if(p >= num_points) continue;

					deltas[p].x += dx[i];
					deltas[p].y += dy[i];
					touched[p] = true;
				}

				if(!all && !g.composite) infer_deltas(g, touched, deltas);

				for(size_t i = 0; i < num_points; i++)
				{
					total[i].x += deltas[i].x * scalar;
					total[i].y += deltas[i].y * scalar;
				}
			}

			for(size_t i = 0; i < num_points; i++)
			{
				g.points[i].x += total[i].x;
				g.points[i].y += total[i].y;
			}

			return true;
		}

		// -1 to 1 per axis
		std::vector<float> normalized_coords(const std::vector<axis>& axes, const std::vector<std::pair<uint32_t, float>>& values)
		{
			std::vector<float> coords;
			for(const auto& a : axes)
			{
				float v = a.default_value;
				for(const auto& value : values)
				{
					if(value.first == a.tag) v = value.second;
				}

				v = std::min(std::max(v, a.min_value), a.max_value);

				float n = 0;
				if(v < a.default_value && a.default_value > a.min_value)
					n = (v - a.default_value) / (a.default_value - a.min_value);
				else if(v > a.default_value && a.max_value > a.default_value)
					n = (v - a.default_value) / (a.max_value - a.default_value);

				// F2Dot14, as HarfBuzz, FreeType and DirectWrite keep normalized coordinates
				coords.push_back(std::round(n * 16384) / 16384);
			}

			return coords;
		}

		void apply_avar(const std::string& avar, std::vector<float>& coords)
		{
			size_t pos = 8;
			for(size_t a = 0; a < coords.size() && pos + 2 <= avar.size(); a++)
			{
				uint16_t count = u16(avar, pos);
				std::vector<float> from;
				std::vector<float> to;
				for(uint16_t i = 0; i < count; i++)
				{
					from.push_back(f2dot14(avar, pos + 2 + i * 4));
					to.push_back(f2dot14(avar, pos + 4 + i * 4));
				}

				pos += 2 + count * 4u;

				float v = coords[a];
				for(size_t i = 0; i < from.size(); i++)
				{
					if(v <= from[i])
					{
						if(i == 0 || from[i] == from[i - 1])
							v = to[i];
						else
							v = to[i - 1] + (v - from[i - 1]) * (to[i] - to[i - 1]) / (from[i] - from[i - 1]);
						break;
					}
				}

				coords[a] = std::round(v * 16384) / 16384;
			}
		}

		// advance deltas from HVAR when present: gvar's phantom points round differently
		struct hvar_advances
		{
				const std::string* hvar = nullptr;
				item_variations store;
				size_t map = 0;
				bool used = false;

				hvar_advances(const std::string* table, const std::vector<float>& coords, work_budget& work) : hvar(table), store(work)
				{
					used = hvar && u16(*hvar, 0) == 1 && store.init(*hvar, u32(*hvar, 4), coords);
					if(used) map = u32(*hvar, 8);
				}

				float delta(uint16_t gi) const
				{
					uint16_t outer = 0;
					uint16_t inner = gi;
					if(map)
					{
						// DeltaSetIndexMap: entries of (outer, inner), the last one for glyphs past the end
						const std::string& h = *hvar;
						uint8_t format = u8(h, map);
						uint8_t entry = u8(h, map + 1);
						uint32_t count = format == 0 ? u16(h, map + 2) : u32(h, map + 2);
						size_t data = map + (format == 0 ? 4 : 6);
						size_t size = ((entry >> 4) & 3) + 1;
						unsigned bits = (entry & 0x0F) + 1;

						if(!count) return 0;

						size_t pos = data + std::min<uint32_t>(gi, count - 1) * size;
						uint32_t v = 0;
						for(size_t b = 0; b < size; b++)
							v = (v << 8) | u8(h, pos + b);

						outer = uint16_t(v >> bits);
						inner = uint16_t(v & ((1u << bits) - 1));
					}

					return store.delta(outer, inner);
				}
		};

		// the new glyf, loca and hmtx
		struct glyph_instancer
		{
				const std::string& gv; // gvar
				const std::string& glyf;
				const std::string& loca;
				const std::string& hmtx;
				const std::vector<float>& coords;
				const bool long_loca;
				const uint16_t num_metrics;
				std::vector<float>* fractions;
				work_budget& work;

				uint16_t glyph_count = 0;
				bool long_offsets = false;
				size_t data_array = 0;
				std::vector<std::vector<float>> shared_tuples;

				std::string new_glyf;
				std::string new_loca;
				std::string new_hmtx;
				uint16_t max_advance = 0;

				bool read_gvar();
				bool add(uint16_t gi, const hvar_advances& advances);

				size_t var_offset(size_t i) const { return long_offsets ? u32(gv, 20 + i * 4) : u16(gv, 20 + i * 2) * 2u; }
		};

		bool glyph_instancer::read_gvar()
		{
			if(u16(gv, 4) != coords.size()) return false;

			uint16_t shared_count = u16(gv, 6);
			size_t shared_pos = u32(gv, 8);
			glyph_count = u16(gv, 12);
			long_offsets = (u16(gv, 14) & 1) != 0;
			data_array = u32(gv, 16);

			if(shared_count && (shared_pos > gv.size() || size_t(shared_count) * coords.size() * 2 > gv.size() - shared_pos)) return false;

			shared_tuples.resize(shared_count);
			for(uint16_t i = 0; i < shared_count; i++)
			{
				for(size_t a = 0; a < coords.size(); a++)
					shared_tuples[i].push_back(f2dot14(gv, shared_pos + (i * coords.size() + a) * 2));
			}

			return true;
		}

		bool glyph_instancer::add(uint16_t gi, const hvar_advances& advances)
		{
			size_t start = long_loca ? u32(loca, gi * 4u) : u16(loca, gi * 2u) * 2u;
			size_t end = long_loca ? u32(loca, gi * 4u + 4) : u16(loca, gi * 2u + 2) * 2u;
			if(end < start || end > glyf.size()) return false;

			glyph g;
			if(!parse_glyph(glyf.substr(start, end - start), g)) return false;

			// phantom points: left side, advance, top and bottom
			uint16_t advance = u16(hmtx, std::min<size_t>(gi, num_metrics - 1) * 4u);
			int16_t lsb = gi < num_metrics ? i16(hmtx, gi * 4u + 2) : i16(hmtx, num_metrics * 4u + (gi - num_metrics) * 2u);
			float left = float(g.bbox[0] - lsb);
			g.points.push_back({left, 0});
			g.points.push_back({left + advance, 0});
			g.points.push_back({0, 0});
			g.points.push_back({0, 0});

			size_t v_start = data_array + var_offset(gi);
			size_t v_end = data_array + var_offset(gi + 1u);
			if(v_end > v_start && v_end <= gv.size())
			{
				if(!apply_glyph_variations(gv.substr(v_start, v_end - v_start), coords, shared_tuples, g, work)) return false;
			}

			size_t n = g.points.size();
			float new_left = g.points[n - 4].x;
			float exact_adv = advances.used ? advance + advances.delta(gi) : g.points[n - 3].x - new_left;
			if(work.exhausted) return false;

			int new_adv = std::max(0, int(std::lround(exact_adv)));
			if(fractions) fractions->push_back(std::max(0.0f, exact_adv) - float(new_adv));

			std::string data;
			put_glyph(data, g);

			int16_t x_min = data.size() >= 4 ? i16(data, 2) : 0;

			put32(new_loca, uint32_t(new_glyf.size()));
			new_glyf += data;

			// glyphs sharing one huge outline could otherwise grow without bound
			if(new_glyf.size() > std::max<size_t>(64u << 20, glyf.size() * 8)) return false;

			put16(new_hmtx, uint16_t(new_adv));
			put16(new_hmtx, uint16_t(int16_t(std::lround(x_min - new_left))));

			max_advance = std::max(max_advance, uint16_t(new_adv));

			return true;
		}

		// OS/2 usWeightClass, so GDI doesn't embolden the font again
		void set_weight_class(std::string& os2, const std::vector<axis>& axes, const std::vector<std::pair<uint32_t, float>>& values)
		{
			for(const auto& a : axes)
			{
				if(a.tag != make_tag("wght")) continue;

				float w = a.default_value;
				for(const auto& value : values)
				{
					if(value.first == a.tag) w = std::min(std::max(value.second, a.min_value), a.max_value);
				}

				set16(os2, 4, uint16_t(std::lround(w)));
			}
		}

		bool instantiate_unchecked(std::string& font, const std::vector<std::pair<uint32_t, float>>& values, std::vector<float>* fractions)
		{
			uint32_t version;
			tables_map tables;
			if(!read_tables(font, version, tables) || version == 0x4F54544F) return false; // CFF2 is not supported

			auto get = [&](const char (&tag)[5]) -> std::string*
			{
				auto it = tables.find(make_tag(tag));
				return it == tables.end() ? nullptr : &it->second;
			};

			std::string* gvar = get("gvar");
			std::string* glyf = get("glyf");
			std::string* loca = get("loca");
			std::string* head = get("head");
			std::string* hhea = get("hhea");
			std::string* hmtx = get("hmtx");
			std::string* maxp = get("maxp");

			std::vector<axis> axes = get_axes(font);
			if(!gvar || !glyf || !loca || !head || !hhea || !hmtx || !maxp || axes.empty()) return false;

			std::vector<float> coords = normalized_coords(axes, values);
			if(std::string* avar = get("avar")) apply_avar(*avar, coords);

			uint16_t num_glyphs = u16(*maxp, 4);

			work_budget work;
			glyph_instancer glyphs{*gvar, *glyf, *loca, *hmtx, coords, i16(*head, 50) != 0, u16(*hhea, 34), fractions, work};
			if(!glyphs.read_gvar()) return false;
			if(num_glyphs != glyphs.glyph_count || glyphs.num_metrics == 0) return false;

			const hvar_advances advances(get("HVAR"), coords, work);
			for(uint16_t gi = 0; gi < num_glyphs; gi++)
			{
				if(!glyphs.add(gi, advances)) return false;
			}

			put32(glyphs.new_loca, uint32_t(glyphs.new_glyf.size()));

			tables[make_tag("glyf")] = glyphs.new_glyf;
			tables[make_tag("loca")] = glyphs.new_loca;
			tables[make_tag("hmtx")] = glyphs.new_hmtx;

			set16(*head, 50, 1);                  // long loca offsets
			set16(*hhea, 34, num_glyphs);         // numberOfHMetrics
			set16(*hhea, 10, glyphs.max_advance); // advanceWidthMax

			if(std::string* os2 = get("OS/2")) set_weight_class(*os2, axes, values);

			// GPOS deltas from GDEF's variation store (GDEF 1.3)
			std::string* gdef = get("GDEF");
			std::string* gpos = get("GPOS");
			if(gdef && gpos && u16(*gdef, 0) == 1 && u16(*gdef, 2) >= 3)
			{
				item_variations ivs(work);
				if(ivs.init(*gdef, u32(*gdef, 14), coords)) instance_gpos(*gpos, ivs);
				if(work.exhausted) return false;
			}

			// variation and hinting tables go: the glyphs lost their instructions
			for(uint32_t tag : {make_tag("fvar"), make_tag("gvar"), make_tag("avar"), make_tag("HVAR"), make_tag("VVAR"), make_tag("MVAR"),
			                    make_tag("STAT"), make_tag("cvar"), make_tag("cvt "), make_tag("fpgm"), make_tag("prep"), make_tag("hdmx"),
			                    make_tag("LTSH"), make_tag("VDMX")})
			{
				tables.erase(tag);
			}

			font = write_tables(version, tables);
			return true;
		}
	} // namespace
} // namespace yurba::html::sfnt

// web fonts are untrusted: a crafted one must fail, not take the process down
bool yurba::html::sfnt::instantiate(std::string& font, const std::vector<std::pair<uint32_t, float>>& values, std::vector<float>* fractions)
{
	try
	{
		std::string copy = font;
		if(!instantiate_unchecked(copy, values, fractions)) return false;

		font.swap(copy);
		return true;
	}
	catch(const std::exception&)
	{
		if(fractions) fractions->clear();
		return false;
	}
}
