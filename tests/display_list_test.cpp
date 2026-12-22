#include <yurba/html/display_list.h>
#include <cstdio>
#include <cstring>

using namespace yurba::html;

static int failures = 0;

static void check(bool ok, const char* what)
{
	if(!ok)
	{
		printf("FAIL %s\n", what);
		failures++;
	}
}

namespace
{
	struct no_resources : display_list::wire_reader
	{
			uint_ptr font_handle(uint64_t) override { return 0; }

			bool svg(uint64_t, std::shared_ptr<svg_picture>&, std::string&) override { return false; }
	};

	// the bytes display_list::write() makes, in any order of commands
	class list_bytes
	{
		public:
			template<class Cmd>
			list_bytes& plain()
			{
				pod(static_cast<uint8_t>(display_list::command(Cmd{}).index()));
				m_count++;
				return *this;
			}

			list_bytes& push_layer(float opacity)
			{
				plain<display_list::push_layer_cmd>();
				pod(opacity);
				pod<uint8_t>(0);
				transform();
				pod<uint8_t>(0);
				pod<uint8_t>(0);
				box();
				pod<int32_t>(0);
				return *this;
			}

			list_bytes& cached_layer(float opacity)
			{
				plain<display_list::cached_layer_cmd>();
				pod<uint64_t>(1);
				pod<uint64_t>(1);
				box();
				pod(opacity);
				pod<uint8_t>(0);
				transform();
				return *this;
			}

			list_bytes& pop_layer() { return plain<display_list::pop_layer_cmd>(); }

			list_bytes& end_cached_layer() { return plain<display_list::end_cached_layer_cmd>(); }

			bool accepted() const
			{
				const uint32_t head[2] = {1, m_count}; // the format's version
				const std::string all = std::string(reinterpret_cast<const char*>(head), sizeof(head)) + m_bytes;

				display_list list;
				no_resources reader;
				return display_list::read(all.data(), all.size(), list, reader);
			}

		private:
			std::string m_bytes;
			uint32_t m_count = 0;

			template<class T>
			void pod(T v)
			{
				m_bytes.append(reinterpret_cast<const char*>(&v), sizeof(T));
			}

			void box()
			{
				for(int i = 0; i < 4; i++)
					pod(10.0f);
			}

			void transform()
			{
				for(double v : {1.0, 0.0, 0.0, 1.0, 0.0, 0.0})
					pod(v);
			}
	};
} // namespace

int main()
{
	check(list_bytes().accepted(), "an empty list");
	check(list_bytes().push_layer(0.5f).pop_layer().accepted(), "a closed layer");
	check(list_bytes().cached_layer(1).push_layer(0.5f).pop_layer().end_cached_layer().accepted(), "nested layers");

	check(!list_bytes().pop_layer().accepted(), "a pop without its push");
	check(!list_bytes().push_layer(0.5f).accepted(), "a layer left open");
	check(!list_bytes().cached_layer(1).accepted(), "a cached layer left open");
	check(!list_bytes().cached_layer(0).push_layer(0.5f).end_cached_layer().pop_layer().accepted(), "layers closed in the wrong order");
	check(!list_bytes().plain<display_list::del_clip_cmd>().accepted(), "a clip ended without its start");
	check(!list_bytes().plain<display_list::begin_mask_cmd>().accepted(), "a mask outside a layer");

	printf("%s\n", failures ? "display_list_test: failed" : "display_list_test: all passed");
	return failures;
}
