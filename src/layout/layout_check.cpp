#include "layout_check.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace yurba::html::layout_check
{
	static const char* path()
	{
		static const char* const p = getenv("YURBA_HTML_LAYOUT_CHECK");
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

	// text and inline boxes are remade by a layout; the size of the block around them shows a difference in them
	static void add(const std::shared_ptr<render_item>& ri, std::vector<box>& out)
	{
		const auto& el = ri->src_el();
		const auto display = ri->css().get_display();
		if(el->is_text() || display == display_none) return;
		if(display != display_inline || el->is_replaced()) out.push_back({ri, ri->pos()});

		for(const auto& child : ri->children())
			add(child, out);
	}

	std::vector<box> take(const std::shared_ptr<render_item>& root)
	{
		std::vector<box> out;
		if(root) add(root, out);
		return out;
	}

	static bool near_to(pixel_t a, pixel_t b)
	{
		return std::abs(static_cast<float>(a) - static_cast<float>(b)) <= 1.0f / 32;
	}

	static bool same(const position& a, const position& b)
	{
		return near_to(a.x, b.x) && near_to(a.y, b.y) && near_to(a.width, b.width) && near_to(a.height, b.height);
	}

	static std::string describe(const position& p)
	{
		char at[120];
		snprintf(at, sizeof(at), "[%.3f %.3f %.3f %.3f]", static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.width),
		         static_cast<float>(p.height));
		return at;
	}

	static std::string path_of(const render_item& ri)
	{
		std::string out;
		int depth = 0;
		for(const render_item* p = &ri; p && depth < 5; p = p->parent_ptr(), depth++)
		{
			const auto& el = p->src_el();
			const char* id = el->get_attr("id");
			const char* cls = el->get_attr("class");
			if(depth) out += " < ";
			out += std::string("<") + el->get_tagName() + (id ? std::string(" #") + id : "") + (cls ? std::string(" .") + cls : "") + ">";
		}

		return out;
	}

	void compare(const std::vector<box>& kept, const std::vector<box>& anew)
	{
		static std::atomic<unsigned> done{0};
		const unsigned n = ++done;
		if((n & (n - 1)) == 0) write("compared " + std::to_string(n) + "\n");

		if(kept.size() != anew.size())
		{
			write("LAYOUT " + std::to_string(kept.size()) + " boxes -> " + std::to_string(anew.size()) + "\n");
			return;
		}

		// a wrong box moves many after it
		int written = 0;
		for(size_t i = 0; i < kept.size() && written < 5; i++)
		{
			if(same(kept[i].pos, anew[i].pos)) continue;

			write("LAYOUT " + path_of(*kept[i].item) + ": " + describe(kept[i].pos) + " -> " + describe(anew[i].pos) + "\n");
			written++;
		}
	}
} // namespace yurba::html::layout_check
