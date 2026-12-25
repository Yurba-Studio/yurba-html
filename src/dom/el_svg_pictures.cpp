#include "el_svg_internal.h"
#include "document_container.h"
#include "render_item.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>

namespace yurba::html
{
	// layer_bodies() as ranges of preorder indexes
	void el_svg::layer_ranges(pixel_t width, pixel_t height, std::vector<std::pair<size_t, size_t>>& ranges,
	                          std::vector<std::string>& keys) const
	{
		ranges.clear();
		keys.clear();

		auto whole = [&]
		{
			ranges.assign(1, {0, m_element_count});
			keys.assign(1, m_content);
		};

		if(m_parts.size() < 2 || (float) width * (float) height < 250000 ||
		   std::none_of(m_parts.begin(), m_parts.end(), [](const part& p) { return p.changing; }))
		{
			return whole();
		}

		for(const char* effect : {" opacity=", " filter=", " mask=", " clip-path="})
		{
			if(m_root_attrs.contains(effect)) return whole();
		}

		if(m_content.contains("mix-blend-mode")) return whole();

		struct group
		{
				bool changing = false;
				size_t first = 0;
				size_t last = 0;
				std::string xml;
				std::set<std::string> ids;
		};

		std::string shared;
		std::vector<group> groups;
		for(const auto& p : m_parts)
		{
			if(p.definitions)
			{
				shared.append(m_content, p.begin, p.end - p.begin);
				continue;
			}

			if(groups.empty() || groups.back().changing != p.changing)
			{
				groups.emplace_back();
				groups.back().changing = p.changing;
				groups.back().first = p.first;
			}

			groups.back().last = p.last;
			groups.back().xml.append(m_content, p.begin, p.end - p.begin);
			groups.back().ids.insert(p.ids.begin(), p.ids.end());
		}

		if(groups.size() < 2 || groups.size() > 3) return whole();

		std::vector<std::string> refs;
		collect_references(shared, refs);
		for(const auto& g : groups)
		{
			for(const auto& id : refs)
			{
				if(g.ids.contains(id)) return whole();
			}
		}

		for(size_t i = 0; i < groups.size(); i++)
		{
			refs.clear();
			collect_references(groups[i].xml, refs);
			for(size_t k = 0; k < groups.size(); k++)
			{
				if(k == i) continue;

				for(const auto& id : refs)
				{
					if(groups[k].ids.contains(id)) return whole();
				}
			}
		}

		for(const auto& g : groups)
		{
			ranges.emplace_back(g.first, g.last);
			keys.push_back(shared + g.xml);
		}
	}

	// The renderer's document built from the elements. A picture draws the elements of a range of preorder
	// indexes: of the others, what draws is left out, or built and skipped if it has an id (a <use> may show it).
	// Groups, definitions and foreignObjects are built into every picture.
	struct svg_builder
	{
			size_t lo = 0;
			size_t hi = 0;
			size_t next = 0;
			size_t drawn = 0;
			bool borrowed = false;         // building definitions of another SVG
			std::vector<std::string> refs; // href="#id" and url(#id) of what was built
			std::vector<std::pair<size_t, yurba::svg::Element>> built;

			void skip(const element::ptr& el) { number_svg(el, next, nullptr, nullptr); }

			void note_references(const std::string& name, const std::string& value)
			{
				if(name.size() >= 4 && name.compare(name.size() - 4, 4, "href") == 0 && value.size() > 1 && value[0] == '#')
				{
					refs.push_back(value.substr(1));
				}

				for(size_t pos = value.find("url("); pos != std::string::npos; pos = value.find("url(", pos + 4))
				{
					size_t start = pos + 4;
					while(start < value.size() && (value[start] == '\'' || value[start] == '"' || value[start] == ' '))
						start++;
					if(start >= value.size() || value[start] != '#') continue;

					size_t end = value.find_first_of("'\") ", start + 1);
					if(end == std::string::npos) end = value.size();
					if(end > start + 1) refs.push_back(value.substr(start + 1, end - start - 1));
				}
			}

			void set_attributes(const element::ptr& el, yurba::svg::Element& made)
			{
				const std::string css = svg_css_declarations(el);
				std::string name_buf;
				for(const auto& attr : el->attributes())
				{
					const std::string& name = svg_attribute_name(attr.first, name_buf);
					if(name.empty() || name == "style") continue;

					std::string resolved;
					const std::string* value = &attr.second;
					if(svg_var_attribute(el, name, attr.second, resolved))
					{
						if(resolved.empty()) continue;
						value = &resolved;
					}

					made.setMarkupAttribute(el_svg::svg_name(name), *value);
					note_references(name, *value);
				}

				if(!css.empty())
				{
					made.setMarkupAttribute("style", css);
					note_references("style", css);
				}
			}

			// whole: inside definitions or inside an element that draws, built as it is
			void add(const element::ptr& el, yurba::svg::Element& parent, bool whole)
			{
				if(el->is_comment()) return;

				if(el->is_text())
				{
					std::string text;
					el->get_text(text);
					parent.appendText(text);
					return;
				}

				const size_t index = next;
				const std::string tag = lowcase(el->get_tagName());
				const bool foreign = tag == "foreignobject";
				const bool container = !whole && (tag == "g" || tag == "a" || tag == "svg" || tag == "switch");
				const bool definition = whole || svg_definitions(el);
				const bool drawing = !container && !definition && !foreign;
				const bool in_range = index >= lo && index < hi;

				if(drawing && !in_range && !el->get_attr("id"))
				{
					skip(el);
					return;
				}

				yurba::svg::Element made = parent.appendChild(el_svg::svg_name(el->get_tagName()));
				if(made.isNull())
				{
					// the renderer would not draw it either
					skip(el);
					return;
				}

				next++;
				set_attributes(el, made);
				if(!borrowed)
				{
					made.setSourceOffset(static_cast<int>(index));
					built.emplace_back(index, made);
				}

				if(drawing)
				{
					if(in_range)
						drawn++;
					else
						made.setSkipped(true);
				}

				// a foreignObject's HTML is drawn by render_item_svg
				if(foreign) return;

				for(const auto& child : el->children())
					add(child, made, whole || drawing || definition);
			}
	};

	static void set_root_attributes(el_svg& svg, yurba::svg::Element& root, pixel_t width, pixel_t height, const web_color& color,
	                                const std::string& paint)
	{
		std::string name_buf;
		for(const auto& attr : svg.attributes())
		{
			const std::string& name = svg_attribute_name(attr.first, name_buf);
			if(name.empty()) continue;

			if(std::any_of(std::begin(svg_root_skip), std::end(svg_root_skip), [&](const char* skip) { return name == skip; })) continue;

			root.setMarkupAttribute(el_svg::svg_name(name), attr.second);
		}

		root.setMarkupAttribute("width", format_number((float) width));
		root.setMarkupAttribute("height", format_number((float) height));

		const std::string color_str = "rgba(" + std::to_string(color.red) + "," + std::to_string(color.green) + "," +
		                              std::to_string(color.blue) + "," + format_number(color.alpha / 255.0f) + ")";
		root.setMarkupAttribute("color", color_str);

		if(!paint.empty())
		{
			// YurbaSVG may resolve the root's currentColor before its color attribute
			std::string declarations = paint.substr(1);
			for(size_t pos = declarations.find("currentColor"); pos != std::string::npos;
			    pos = declarations.find("currentColor", pos + color_str.size()))
			{
				declarations.replace(pos, 12, color_str);
			}

			root.setMarkupAttribute("style", declarations);
		}
	}

	struct shape_values
	{
			yurba::svg::Box paint;
			yurba::svg::Box fill;
			yurba::svg::Matrix matrix;

			explicit shape_values(const yurba::svg::Element& shape)
				: paint(shape.getBoundingBox()), fill(shape.getFillBoundingBox()), matrix(shape.getGlobalMatrix())
			{
			}

			void write(float paint_box[4], float fill_box[4], float to[6]) const
			{
				const float all[] = {paint.x, paint.y,  paint.w,  paint.h,  fill.x,   fill.y,   fill.w,
				                     fill.h,  matrix.a, matrix.b, matrix.c, matrix.d, matrix.e, matrix.f};
				std::copy_n(all, 4, paint_box);
				std::copy_n(all + 4, 4, fill_box);
				std::copy_n(all + 8, 6, to);
			}
	};

	// The shape in a document with nothing but it and the groups around it: what else is in the SVG has no part in where
	// it is. Nothing if something has, a style sheet or an element it refers to, or if it is most of the SVG.
	static std::optional<shape_values> shape_alone(el_svg& svg, const element::ptr& el, size_t most, pixel_t width, pixel_t height)
	{
		size_t count = 0;
		number_svg(el, count, nullptr, nullptr);
		if(count > most) return std::nullopt;

		std::vector<element::ptr> groups;
		for(element::ptr e = el->parent(); e.get() != &svg; e = e->parent())
		{
			if(!e) return std::nullopt;

			const std::string tag = lowcase(e->get_tagName());
			if(tag != "g" && tag != "a" && tag != "svg") return std::nullopt;
			groups.push_back(e);
		}

		auto doc = yurba::svg::Document::create();
		yurba::svg::Element at = doc->documentElement();
		set_root_attributes(svg, at, width, height, svg.css().get_color(), svg.css().get_svg_paint());

		svg_builder b;
		b.hi = SIZE_MAX;
		for(auto e = groups.rbegin(); e != groups.rend(); ++e)
		{
			at = at.appendChild(el_svg::svg_name((*e)->get_tagName()));
			if(at.isNull()) return std::nullopt;
			b.set_attributes(*e, at);
		}

		b.refs.clear();
		b.add(el, at, false);
		if(b.built.empty() || !b.refs.empty()) return std::nullopt;

		doc->finishBuild();
		return shape_values(b.built.front().second);
	}

	std::shared_ptr<svg_picture> el_svg::build_picture(size_t lo, size_t hi, pixel_t width, pixel_t height, const web_color& color,
	                                                   const std::string& paint, slice& out)
	{
		auto doc = yurba::svg::Document::create();
		yurba::svg::Element root = doc->documentElement();

		set_root_attributes(*this, root, width, height, color, paint);

		svg_builder b;
		b.lo = lo;
		b.hi = hi;

		for(const auto& child : m_children)
			b.add(child, root, false);

		// elements of other inline SVGs this one refers to
		yurba::svg::Element defs;
		std::set<std::string> looked;
		b.borrowed = true;
		for(size_t i = 0; i < b.refs.size(); i++)
		{
			const std::string id = b.refs[i];
			if(!looked.insert(id).second || !doc->getElementById(id).isNull()) continue;

			element::ptr def = get_document()->get_svg_definition_element(id);
			if(!def) continue;

			if(defs.isNull()) defs = root.appendChild("defs");
			b.add(def, defs, true);
		}

		doc->finishBuild();

		auto picture = std::make_shared<svg_picture>();
		picture->doc = std::shared_ptr<yurba::svg::Document>(std::move(doc));
		picture->width = (float) width;
		picture->height = (float) height;

		out.draws = b.drawn > 0;
		out.elements = std::move(b.built);
		return picture;
	}

	el_svg::pictures* el_svg::get_pictures(pixel_t width, pixel_t height)
	{
		auto doc = get_document();
		if(!doc || m_content.empty() || width <= 0_px || height <= 0_px) return nullptr;

		const web_color color = css().get_color();
		const std::string& paint = css().get_svg_paint();
		const uint64_t definitions = doc->svg_definitions_version();

		const bool same_frame = m_pictures && m_pictures->width == width && m_pictures->height == height && m_pictures->color == color &&
		                        m_pictures->paint == paint && m_pictures->definitions == definitions;
		if(same_frame && !m_pictures_stale) return m_pictures.get();

		auto made = std::make_unique<pictures>();
		made->width = width;
		made->height = height;
		made->color = color;
		made->paint = paint;
		made->definitions = definitions;

		size_t next = 0;
		for(const auto& child : m_children)
			number_svg(child, next, nullptr, &made->order);

		// the layers, each split where a foreignObject is drawn
		std::vector<std::pair<size_t, size_t>> ranges;
		std::vector<std::string> keys;
		layer_ranges(width, height, ranges, keys);

		for(size_t r = 0; r < ranges.size(); r++)
		{
			size_t lo = ranges[r].first;
			auto plan = [&](size_t to)
			{
				slice s;
				s.lo = lo;
				s.hi = to;
				s.key = keys[r];
				made->slices.push_back(std::move(s));
			};

			for(const auto& f : m_foreign)
			{
				if(f.first < lo || f.first >= ranges[r].second) continue;

				plan(f.first);
				lo = f.first + 1;
			}

			plan(ranges[r].second);
		}

		for(auto& s : made->slices)
		{
			if(same_frame)
			{
				auto kept = std::find_if(m_pictures->slices.begin(), m_pictures->slices.end(),
				                         [&](const slice& o) { return o.picture && o.lo == s.lo && o.hi == s.hi && o.key == s.key; });
				if(kept != m_pictures->slices.end())
				{
					s.picture = std::move(kept->picture);
					s.draws = kept->draws;
					s.elements = std::move(kept->elements);
					continue;
				}
			}

			s.picture = build_picture(s.lo, s.hi, width, height, color, paint, s);
		}

		m_pictures_stale = false;
		m_pictures = std::move(made);
		return m_pictures.get();
	}

	static transform_matrix svg_matrix(const yurba::svg::Matrix& m)
	{
		return transform_matrix(m.a, m.b, m.c, m.d, m.e, m.f);
	}

	namespace el_svg_detail
	{
		bool invert_matrix(const transform_matrix& m, transform_matrix& out)
		{
			const double det = m.a * m.d - m.b * m.c;
			if(std::abs(det) < 1e-12) return false;

			out = transform_matrix(m.d / det, -m.b / det, -m.c / det, m.a / det, (m.c * m.f - m.d * m.e) / det,
			                       (m.b * m.e - m.a * m.f) / det);
			return true;
		}
	} // namespace el_svg_detail

	svg_foreign_geometry el_svg::foreign_geometry(size_t index, pixel_t width, pixel_t height)
	{
		svg_foreign_geometry out;
		pictures* pics = get_pictures(width, height);
		if(!pics || pics->slices.empty()) return out;

		// every picture has the foreignObjects
		const slice& s = pics->slices.front();
		auto it = std::lower_bound(s.elements.begin(), s.elements.end(), index, [](const auto& e, size_t at) { return e.first < at; });
		if(it == s.elements.end() || it->first != index) return out;

		std::lock_guard<std::mutex> guard(*s.picture->lock);

		const yurba::svg::Element& fo = it->second;
		yurba::svg::Box box;
		if(!fo.foreignObjectBox(box) || !(box.w > 0) || !(box.h > 0) || !fo.rendered()) return out;

		const transform_matrix m = svg_matrix(fo.getGlobalMatrix()) * transform_matrix::translate(box.x, box.y);
		transform_matrix to_box;
		if(!invert_matrix(m, to_box)) return out;

		out.width = box.w;
		out.height = box.h;
		out.matrix = m;

		// An element is filtered, then clipped. The blurs are taken as one on the innermost element with a blur: the
		// clips there and around it come after it.
		double blur = 0; // squared
		for(yurba::svg::Element e = fo; !e.isNull(); e = e.parentElement())
		{
			if(e != fo) out.opacity *= e.opacity();

			const transform_matrix g = svg_matrix(e.getGlobalMatrix());
			float bx = 0;
			float by = 0;
			if(e.filter(bx, by) == yurba::svg::Element::Filter::Blur)
			{
				const double deviation = std::max(bx, by) * std::sqrt(std::abs(g.a * g.d - g.b * g.c));
				blur += deviation * deviation;
			}

			const bool outer = blur > 0;
			const transform_matrix to = outer ? g : to_box * g;

			std::string data;
			bool evenodd = false;
			if(e.clipPathData(yurba::svg::Matrix((float) to.a, (float) to.b, (float) to.c, (float) to.d, (float) to.e, (float) to.f), data,
			                  evenodd))
			{
				// clipped away
				if(data.empty()) return out;
				(outer ? out.outer_clips : out.clips).emplace_back(std::move(data), evenodd);
			}
		}

		out.blur = (float) std::sqrt(blur);
		out.shown = out.opacity > 0;
		return out;
	}

	element::ptr el_svg::content_at(pixel_t x, pixel_t y, pixel_t width, pixel_t height)
	{
		element::ptr self = shared_from_this();
		pictures* pics = get_pictures(image_side(width), image_side(height));
		if(!pics) return self;

		auto svg_ri = std::dynamic_pointer_cast<render_item_svg>(get_render_item());
		size_t f = svg_ri ? svg_ri->foreigns().size() : 0;

		// top first: what draw() drew last
		for(size_t k = pics->slices.size(); k-- > 0;)
		{
			const slice& s = pics->slices[k];
			for(; f > 0 && svg_ri->foreigns()[f - 1].index >= s.lo; f--)
			{
				if(element::ptr hit = svg_ri->foreign_at(f - 1, x, y)) return hit;
			}

			if(!s.draws) continue;

			std::lock_guard<std::mutex> guard(*s.picture->lock);

			yurba::svg::Element shape = s.picture->doc->elementFromPoint(static_cast<float>(x), static_cast<float>(y));
			// inside a <use> the pointer is over the <use>
			while(!shape.isNull() && shape.sourceOffset() < 0)
				shape = shape.parentElement();

			if(shape.isNull() || (size_t) shape.sourceOffset() >= pics->order.size()) continue;
			if(element::ptr el = pics->order[(size_t) shape.sourceOffset()].lock()) return el;
		}

		for(; f > 0; f--)
		{
			if(element::ptr hit = svg_ri->foreign_at(f - 1, x, y)) return hit;
		}

		return self;
	}

	bool el_svg::shape_geometry(const element::ptr& el, float paint_box[4], float fill_box[4], float matrix[6])
	{
		auto ri = get_render_item();
		if(!ri || !el) return false;

		static const bool check = std::getenv("YURBA_HTML_SVG_CHECK") != nullptr;
		const pixel_t width = image_side(ri->pos().width);
		const pixel_t height = image_side(ri->pos().height);

		std::optional<shape_values> alone;
		if(m_pictures_stale && m_shapes_alone < 4 && width > 0_px && height > 0_px && !m_content.contains("<style"))
		{
			alone = shape_alone(*this, el, m_element_count / 4, width, height);
			if(alone) m_shapes_alone++;
			if(alone && !check)
			{
				alone->write(paint_box, fill_box, matrix);
				return true;
			}
		}

		pictures* pics = get_pictures(width, height);
		if(!pics) return false;

		auto mine = std::find_if(pics->order.begin(), pics->order.end(), [&](const auto& e) { return e.lock() == el; });
		if(mine == pics->order.end()) return false;

		const size_t index = (size_t) (mine - pics->order.begin());

		// the picture that draws it, else one that has it (a group, a definition)
		const slice* found = nullptr;
		yurba::svg::Element shape;
		for(const auto& s : pics->slices)
		{
			auto it = std::lower_bound(s.elements.begin(), s.elements.end(), index, [](const auto& e, size_t at) { return e.first < at; });
			if(it == s.elements.end() || it->first != index) continue;

			const bool draws = index >= s.lo && index < s.hi;
			if(!found || draws)
			{
				found = &s;
				shape = it->second;
			}

			if(draws) break;
		}

		if(!found) return false;

		std::lock_guard<std::mutex> guard(*found->picture->lock);
		shape_values(shape).write(paint_box, fill_box, matrix);

		if(alone)
		{
			float p[4];
			float f[4];
			float m[6];
			alone->write(p, f, m);
			const bool same =
				!std::memcmp(p, paint_box, sizeof(p)) && !std::memcmp(f, fill_box, sizeof(f)) && !std::memcmp(m, matrix, sizeof(m));
			std::fprintf(stderr, "svg check: %s %s\n", el->get_tagName(), same ? "same" : "DIFFERENT");
			if(!same)
			{
				std::fprintf(stderr, "  alone %g %g %g %g, %g %g %g %g, %g %g %g %g %g %g\n", p[0], p[1], p[2], p[3], f[0], f[1], f[2],
				             f[3], m[0], m[1], m[2], m[3], m[4], m[5]);
				std::fprintf(stderr, "  whole %g %g %g %g, %g %g %g %g, %g %g %g %g %g %g\n", paint_box[0], paint_box[1], paint_box[2],
				             paint_box[3], fill_box[0], fill_box[1], fill_box[2], fill_box[3], matrix[0], matrix[1], matrix[2], matrix[3],
				             matrix[4], matrix[5]);
			}
		}

		return true;
	}
} // namespace yurba::html
