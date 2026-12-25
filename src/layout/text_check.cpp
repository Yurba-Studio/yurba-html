#include "text_check.h"
#include "document.h"
#include "el_text.h"
#include "render_inline.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace yurba::html::text_check
{
	static const char* path()
	{
		static const char* const p = getenv("YURBA_HTML_TEXT_CHECK");
		return p && *p ? p : nullptr;
	}

	bool on()
	{
		return path() != nullptr;
	}

	static void write(const std::string& text)
	{
		static std::mutex lock;
		const std::lock_guard<std::mutex> guard(lock);
		if(FILE* f = fopen(path(), "ab"))
		{
			fwrite(text.data(), 1, text.size(), f);
			fclose(f);
		}
	}

	// so that a file without differences shows that something was compared
	static void count()
	{
		static std::atomic<unsigned> done{0};
		const unsigned n = ++done;
		if((n & (n - 1)) == 0) write("compared " + std::to_string(n) + "\n");
	}

	static void add_text(line& l, const std::shared_ptr<render_item>& ri)
	{
		const auto* t = ri->as_text();
		const element* el = ri->src_el().get();
		if(const auto* pieces = t->line_pieces())
		{
			for(const auto& p : *pieces)
			{
				if(!p.skip) l.parts.push_back({el, p.begin, p.end, t->line_piece_pos(p)});
			}

			return;
		}

		l.parts.push_back(
			{el, t->is_fragment() ? t->m_frag_begin : t->m_piece_begin, t->is_fragment() ? t->m_frag_end : t->m_piece_end, ri->pos()});
	}

	snapshot take(const std::vector<std::unique_ptr<line_box>>& lines, const rendered_width& widths)
	{
		snapshot s;
		s.widths = widths;

		for(const auto& lb : lines)
		{
			const auto w = lb->get_rendered_width();
			line l{float(lb->top()),      float(lb->left()),  float(lb->width()),     float(lb->height()),
			       float(lb->baseline()), float(w.min_width), float(w.natural_width), {}};

			for(const auto& item : lb->items())
			{
				const auto& ri = item->get_el();
				if(item->get_type() == line_box_item::type_text_part)
				{
					if(ri->as_text() && !ri->skip()) add_text(l, ri);
				}
				else if(item->get_type() == line_box_item::type_inline_start)
				{
					ri->for_inline_boxes(
						[&](const position& box, bool, bool)
						{
							s.boxes.push_back({ri->src_el().get(), std::string::npos, std::string::npos, box});
							return true;
						});
				}
			}

			s.lines.push_back(std::move(l));
		}

		return s;
	}

	static bool near_to(float a, float b)
	{
		return std::abs(a - b) <= 1.0f / 32;
	}

	static std::string describe(const placed& p)
	{
		char at[160];
		snprintf(at, sizeof(at), " [%.3f %.3f %.3f %.3f]", float(p.pos.x), float(p.pos.y), float(p.pos.width), float(p.pos.height));

		const auto* text = dynamic_cast<const el_text*>(p.el);
		if(!text) return std::string("<") + p.el->get_tagName() + ">" + at;

		const std::string& all = text->display_text();
		const size_t b = std::min(p.begin, all.size());
		return "\"" + all.substr(b, std::min(p.end, all.size()) - b) + "\"" + at;
	}

	static std::string difference(const std::vector<placed>& a, const std::vector<placed>& b)
	{
		for(size_t i = 0; i < std::min(a.size(), b.size()); i++)
		{
			const auto& p = a[i];
			const auto& q = b[i];
			if(p.el != q.el || p.begin != q.begin || p.end != q.end || !near_to(p.pos.x, q.pos.x) || !near_to(p.pos.y, q.pos.y) ||
			   !near_to(p.pos.width, q.pos.width) || !near_to(p.pos.height, q.pos.height))
			{
				return "part " + std::to_string(i) + ": " + describe(p) + " -> " + describe(q);
			}
		}

		if(a.size() == b.size()) return {};
		return std::to_string(a.size()) + " parts -> " + std::to_string(b.size());
	}

	static std::string difference(const line& a, const line& b)
	{
		const std::pair<const char*, float line::*> fields[] = {{"top", &line::top},
		                                                        {"left", &line::left},
		                                                        {"width", &line::width},
		                                                        {"height", &line::height},
		                                                        {"baseline", &line::baseline},
		                                                        {"min width", &line::min_width},
		                                                        {"natural width", &line::natural_width}};

		for(const auto& [name, field] : fields)
		{
			if(near_to(a.*field, b.*field)) continue;

			char out[120];
			snprintf(out, sizeof(out), "%s %.3f -> %.3f", name, a.*field, b.*field);
			return out;
		}

		return difference(a.parts, b.parts);
	}

	static std::string name_of(const element& block)
	{
		const char* id = block.get_attr("id");
		const char* cls = block.get_attr("class");
		std::string text;
		block.get_text(text);
		return std::string("<") + block.get_tagName() + (id ? std::string(" #") + id : "") + (cls ? std::string(" .") + cls : "") + "> \"" +
		       text.substr(0, 60) + "\"";
	}

	void compare(const element& block, float width, const snapshot& words, const snapshot& flow)
	{
		count();

		std::string what;
		if(words.lines.size() != flow.lines.size())
			what = std::to_string(words.lines.size()) + " lines -> " + std::to_string(flow.lines.size());

		for(size_t i = 0; what.empty() && i < words.lines.size(); i++)
		{
			what = difference(words.lines[i], flow.lines[i]);
			if(!what.empty()) what = "line " + std::to_string(i) + ": " + what;
		}

		if(what.empty()) what = difference(words.boxes, flow.boxes);
		if(what.empty() &&
		   (!near_to(words.widths.min_width, flow.widths.min_width) || !near_to(words.widths.natural_width, flow.widths.natural_width)))
		{
			what = "content widths";
		}

		if(!what.empty()) write("LAYOUT " + name_of(block) + " in " + std::to_string(width) + ": " + what + "\n");
	}

	void compare_widths(const element& block, float min_words, float max_words, float min_flow, float max_flow)
	{
		count();
		if(near_to(min_words, min_flow) && near_to(max_words, max_flow)) return;

		char out[160];
		snprintf(out, sizeof(out), "min %.3f -> %.3f, max %.3f -> %.3f\n", min_words, min_flow, max_words, max_flow);
		write("INTRINSIC " + name_of(block) + ": " + out);
	}
} // namespace yurba::html::text_check
