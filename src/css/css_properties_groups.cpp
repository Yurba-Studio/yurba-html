#include "html.h"
#include "css_properties.h"
#include <cstdlib>
#include <cstring>

namespace yurba::html
{
	namespace
	{
		// Groups this thread computed recently. Elements with no rules for a group compute identical values, which differ
		// from a default-constructed group (width auto, not 0), so these are what they match.
		template<class T>
		struct recent_groups
		{
				static constexpr int count = 8;
				style_group<T> groups[count];
				int next = 0;
		};

		template<class T>
		void share_group(style_group<T>& own, const style_group<T>* parent = nullptr)
		{
			if(parent && own.share_if_same(*parent)) return;

			thread_local recent_groups<T> recent;
			for(const auto& g : recent.groups)
			{
				if(own.share_if_same(g)) return;
			}

			own.settle();
			recent.groups[recent.next] = own;
			recent.next = (recent.next + 1) % recent_groups<T>::count;
		}

		// The inherited groups are kept longer, found by a few of their values first. The style cache tells parents apart
		// by these groups' addresses (css_properties::parent_value_key): a list item whose text group was a copy of its
		// previous sibling's made every element below it miss the cache. A YouTube list item has more distinct text groups
		// than the eight recent ones, so inserted items computed nearly every element in full.
		uint64_t group_print(const style_text& t)
		{
			uint64_t h = 1469598103934665603ull;
			auto mix = [&h](uint64_t v)
			{
				h = (h ^ v) * 1099511628211ull;
			};

			auto col = [](const web_color& c)
			{
				return (uint64_t) c.red | (uint64_t) c.green << 8 | (uint64_t) c.blue << 16 | (uint64_t) c.alpha << 24 |
				       (uint64_t) c.is_current_color << 32 | (uint64_t) c.has_dark << 33;
			};

			auto len = [](const css_length& l)
			{
				uint32_t bits = 0;
				float v = l.val();
				static_assert(sizeof(bits) == sizeof(v));
				std::memcpy(&bits, &v, sizeof(bits));
				return (uint64_t) bits | (uint64_t) l.units() << 32;
			};

			mix((uint64_t) t.m_font);
			mix(col(t.m_color));
			mix(len(t.m_font_size));
			mix(len(t.m_css_line_height));
			mix((uint64_t) t.m_visibility | (uint64_t) t.m_white_space << 8 | (uint64_t) t.m_text_align << 16 |
			    (uint64_t) (uint32_t) t.m_pointer_events << 24 | (uint64_t) (uint32_t) t.m_user_select << 32);
			mix(t.m_cursor.size() | (uint64_t) t.m_font_family.size() << 16 | (uint64_t) t.m_svg_paint.size() << 32);
			mix(len(t.m_letter_spacing));
			return h;
		}

		uint64_t group_print(const style_ext& g)
		{
			const auto& e = g.m_extra;
			uint64_t h = 1469598103934665603ull;
			auto mix = [&h](uint64_t v)
			{
				h = (h ^ v) * 1099511628211ull;
			};

			mix((uint64_t) (uint32_t) e.isolation | (uint64_t) (uint32_t) e.will_change << 32);
			mix((uint64_t) (uint32_t) e.transform_style | (uint64_t) (uint32_t) e.backface_visibility << 32);
			mix((uint64_t) (uint32_t) e.transform_box | (uint64_t) (uint32_t) e.unicode_bidi << 32);
			mix((uint64_t) (uint32_t) e.user_drag | (uint64_t) (uint32_t) e.text_align_last << 32);
			mix((uint64_t) (uint32_t) e.font_smoothing | (uint64_t) (uint32_t) e.font_variant_ligatures << 32);
			mix(e.touch_action.size() | (uint64_t) e.quotes.size() << 16 | (uint64_t) e.will_change_text.size() << 32 |
			    (uint64_t) e.font_feature_settings.size() << 48);
			return h;
		}

		template<class T>
		struct kept_groups
		{
				static constexpr int count = 64;
				style_group<T> groups[count];
				uint64_t prints[count] = {};
				int next = 0;
		};

		template<class T>
		void share_inherited_group(style_group<T>& own, const style_group<T>* parent)
		{
			if(parent && own.share_if_same(*parent)) return;
			if(own.is_initial()) return;

			thread_local kept_groups<T> kept;
			const uint64_t print = group_print(own.get());

			for(int i = 0; i < kept_groups<T>::count; i++)
			{
				if(kept.prints[i] == print && own.share_if_same(kept.groups[i])) return;
			}

			own.settle();
			kept.groups[kept.next] = own;
			kept.prints[kept.next] = print;
			kept.next = (kept.next + 1) % kept_groups<T>::count;
		}
	} // namespace

	// after compute: switch to the parent's group (inherited ones) or a recent one wherever the values match
	void css_properties::share_groups(const css_properties* parent)
	{
		static const bool off = getenv("YURBA_HTML_NO_STYLE_GROUP_SHARING") != nullptr; // for comparisons
		if(off)
		{
			m_text.settle();
			m_ext.settle();
			m_box.settle();
			m_paint.settle();
			m_grid.settle();
			m_anim.settle();
			m_rare.settle();
			m_xform.settle();
			return;
		}

		share_inherited_group(m_text, parent ? &parent->m_text : nullptr);
		share_inherited_group(m_ext, parent ? &parent->m_ext : nullptr);

		share_group(m_box);
		share_group(m_paint);
		share_group(m_grid);
		share_group(m_anim);
		share_group(m_rare);
		share_group(m_xform);
	}
} // namespace yurba::html
