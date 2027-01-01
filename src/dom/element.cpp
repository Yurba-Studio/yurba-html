#include "html.h"
#include "element.h"
#include "document.h"
#include "document_container.h"
#include "render_item.h"
#include "render_flex.h"
#include "render_grid.h"
#include "render_inline.h"
#include "render_block_context.h"
#include "render_inline_context.h"
#include "el_text.h"
#include "render_table.h"
#include "el_before_after.h"
#include "el_style.h"
#include "el_link.h"
#include "el_image.h"
#include "el_control.h"
#include "el_option.h"
#include "el_meter.h"
#include "el_base.h"
#include <algorithm>
#include <climits>
#include <cstdlib>
#if defined(_M_X64) || defined(_M_IX86) || defined(__SSE__)
#include <xmmintrin.h>
#endif

namespace yurba::html
{

#define YURBA_HTML_EMPTY_FUNC                                                                                                              \
	{                                                                                                                                      \
	}
#define YURBA_HTML_RETURN_FUNC(ret)                                                                                                        \
	{                                                                                                                                      \
		return ret;                                                                                                                        \
	}

	double element::device_pixel_ratio() const
	{
		auto doc = get_document();
		const double dpr = doc && doc->container() ? doc->container()->device_pixel_ratio() : 1;
		return dpr > 0 ? dpr : 1;
	}

	element::element(const document::ptr& doc) : m_doc(doc)
	{
	}

	namespace cell_cache
	{
		// per 16-byte size step up to 1 KiB, the free cells linked through themselves; plain data, so a block freed
		// while the thread's other thread_locals are destroyed still finds it (the guard has emptied it by then).
		// 4 MB by default: a script that makes and drops a few thousand elements between collections reuses them.
		// A host's page thread can keep a whole GC batch (set_limit) and trim it once the burst is over.
		constexpr size_t default_limit = 4u << 20;

		struct cache
		{
				void* heads[64];
				size_t bytes;
				size_t limit; // 0 = default_limit
				size_t reused;
				int64_t live;
				uint64_t made;
				bool closed; // the thread is ending: blocks go straight back
		};

		static thread_local cache t_cache;

		struct guard
		{
				~guard()
				{
					trim();
					t_cache.closed = true;
				}
		};

		static void prefetch(const void* p, size_t size)
		{
#if defined(_M_X64) || defined(_M_IX86) || defined(__SSE__)
			for(size_t at = 0; at < size; at += 64)
				_mm_prefetch(static_cast<const char*>(p) + at, _MM_HINT_T0);
#endif
		}

		void* alloc(size_t size)
		{
			const size_t i = (size + 15) / 16;
			t_cache.live += (int64_t) size;
			t_cache.made += size;

			if(i < 64)
			{
				if(void* p = t_cache.heads[i])
				{
					void* next = *static_cast<void**>(p);
					t_cache.heads[i] = next;
					// a script makes elements in a row, and the free cells are seldom in the processor's cache
					if(next) prefetch(next, i * 16);

					t_cache.bytes -= i * 16;
					t_cache.reused++;
					return p;
				}
			}

			// the whole step: a block goes back to the list of its 16-byte step and can come out again for any size in
			// it (a 456-byte element's block for a 464-byte one). Allocated to the exact size, the larger object wrote
			// past the end on an allocator that doesn't round up as mimalloc does (embed_test's heap corruption).
			return ::operator new(i < 64 ? i * 16 : size);
		}

		void dealloc(void* p, size_t size)
		{
			static thread_local guard g; // registers the trim at thread end on first use
			const size_t i = (size + 15) / 16;
			t_cache.live -= (int64_t) size;

			if(i >= 64 || t_cache.closed || t_cache.bytes + i * 16 > (t_cache.limit ? t_cache.limit : default_limit))
				return ::operator delete(p);

			*static_cast<void**>(p) = t_cache.heads[i];
			t_cache.heads[i] = p;
			t_cache.bytes += i * 16;
		}

		// frees blocks until at most keep bytes are held (the largest sizes, the whole elements, go first)
		void trim(size_t keep)
		{
			for(size_t i = 64; i-- > 0 && t_cache.bytes > keep;)
			{
				void*& head = t_cache.heads[i];
				while(head && t_cache.bytes > keep)
				{
					void* p = head;
					head = *static_cast<void**>(p);
					t_cache.bytes -= i * 16;
					::operator delete(p);
				}
			}
		}

		size_t held()
		{
			return t_cache.bytes;
		}

		void set_limit(size_t bytes)
		{
			t_cache.limit = bytes;
		}

		size_t reused()
		{
			return t_cache.reused;
		}

		int64_t live_bytes()
		{
			return t_cache.live;
		}

		uint64_t made_bytes()
		{
			return t_cache.made;
		}
	} // namespace cell_cache

	const element::element_rare& element::empty_erare()
	{
		static const element_rare none;
		return none;
	}

	void element::invalidate_paint(bool layer_only)
	{
		auto doc = get_document();
		if(!doc) return;

		unsigned version = doc->next_paint_version();

		for(element* el = this; el;)
		{
			el->m_paint_version = version;
			if(!layer_only || el != this) el->m_content_version = version;

			auto parent = el->m_parent.lock();
			el = parent.get();
		}
	}

	position element::get_placement() const
	{
		position pos;
		bool is_first = true;
		for(const auto& ri_el : m_renders)
		{
			auto ri = ri_el.lock();
			if(ri)
			{
				position ri_pos = ri->get_placement();
				if(is_first)
				{
					is_first = false;
					pos = ri_pos;
				}
				else
				{
					pos.x = std::min(pos.x, ri_pos.x);
					pos.y = std::min(pos.y, ri_pos.y);
				}
			}
		}

		return pos;
	}

	bool element::is_inline() const
	{
		style_display display = css().get_display();
		return display == display_inline || display == display_inline_table || display == display_inline_block ||
		       display == display_inline_text || display == display_inline_flex || display == display_inline_grid;
	}

	bool element::is_inline_box() const
	{
		style_display display = css().get_display();
		return display == display_inline_table || display == display_inline_block || display == display_inline_flex ||
		       display == display_inline_grid;
	}

	bool element::is_ancestor(const ptr& el) const
	{
		element::ptr el_parent = parent();
		while(el_parent && el_parent != el)
		{
			el_parent = el_parent->parent();
		}

		return static_cast<bool>(el_parent);
	}

	bool element::is_table_skip() const
	{
		return is_space() || is_comment() || css().get_display() == display_none;
	}

	std::string element::dump_get_name()
	{
		return "element";
	}

	std::vector<std::tuple<std::string, std::string>> element::dump_get_attrs()
	{
		return css().dump_get_attrs();
	}

	void element::dump(dumper& cout)
	{
		cout.begin_node(dump_get_name());

		auto attrs = dump_get_attrs();
		if(!attrs.empty())
		{
			cout.begin_attrs_group("attributes");
			for(const auto& attr : attrs)
			{
				cout.add_attr(std::get<0>(attr), std::get<1>(attr));
			}
			cout.end_attrs_group();
		}

		if(!m_children.empty())
		{
			cout.begin_attrs_group("children");
			for(const auto& el : m_children)
			{
				el->dump(cout);
			}
			cout.end_attrs_group();
		}

		cout.end_node();
	}

	bool element::has_block_in_flow() const
	{
		for(const auto& el : m_children)
		{
			const auto& c = el->css();
			if(c.get_display() == display_contents)
			{
				if(el->has_block_in_flow()) return true;
				continue;
			}

			if(el->is_block_box() && !el->is_float() && !is_one_of(c.get_position(), element_position_absolute, element_position_fixed))
				return true;
		}

		return false;
	}

	std::shared_ptr<render_item> element::create_render_item(const std::shared_ptr<render_item>& parent_ri)
	{
		prepare_box();

		std::shared_ptr<render_item> ret;

		auto make_block = [&]() -> std::shared_ptr<render_item>
		{
			if(has_block_in_flow()) return new_render<render_item_block_context>(shared_from_this());
			return new_render<render_item_inline_context>(shared_from_this());
		};

		const style_display display = css().get_display();
		if(display == display_table_column || display == display_table_column_group || display == display_table_footer_group ||
		   display == display_table_header_group || display == display_table_row_group)
		{
			ret = new_render<render_item_table_part>(shared_from_this());
		}
		else if(display == display_table_row)
		{
			ret = new_render<render_item_table_row>(shared_from_this());
		}
		else if(display == display_block || display == display_table_cell || display == display_table_caption ||
		        display == display_list_item || display == display_inline_block)
		{
			ret = make_block();
		}
		else if(display == display_table || display == display_inline_table)
		{
			ret = new_render<render_item_table>(shared_from_this());
		}
		else if(display == display_inline)
		{
			ret = new_render<render_item_inline>(shared_from_this());
		}
		else if(display == display_inline_text)
		{
			ret = new_render<render_text>(shared_from_this());
		}
		else if(display == display_grid || display == display_inline_grid)
		{
			ret = new_render<render_item_grid>(shared_from_this());
		}
		else if(display == display_flex || display == display_inline_flex)
		{
			ret = new_render<render_item_flex>(shared_from_this());
		}

		// A text field lays out its text as Chrome's LayoutTextControl does, a block whatever its display: with
		// display: flex its single line went to the top instead of the middle (Google's phone number field).
		if((display == display_flex || display == display_inline_flex || display == display_grid || display == display_inline_grid) &&
		   dynamic_cast<const el_control*>(this) && static_cast<const el_control*>(this)->is_text_field())
		{
			ret = make_block();
		}

		if(ret)
		{
			if(display == display_table || display == display_inline_table || display == display_table_caption ||
			   display == display_table_cell || display == display_table_column || display == display_table_column_group ||
			   display == display_table_footer_group || display == display_table_header_group || display == display_table_row ||
			   display == display_table_row_group)
			{
				get_document()->add_tabular(ret);
			}

			ret->parent(parent_ri);
			add_children_render_items(ret);
		}

		return ret;
	}

	// which children of an element get boxes
	struct element::child_boxes
	{
			const element& self;
			document* doc;
			bool top_layer;
			bool assigned;
			const el_meter* meter;
			bool textarea;
			bool label;  // el_option::shows_label
			bool closed; // a <details>: the text beside its summary
			bool own;
			bool in_block;
			bool in_items;

			using child_iter = child_list::const_iterator;

			// ret: the box the children's boxes go into
			static child_boxes of(const element& self, document* doc, const render_item* ret);

			// White space that would get boxes only to lose them in init: render_item_block drops a run of inline boxes
			// that is all white space next to block-level boxes, flex and grid containers drop white space that starts a
			// run of text. Made on every rebuild and dropped once the block's children were made, these were the busiest
			// allocation on Reddit, and freed between the boxes that stay they left heap pages half empty. Skipped only
			// where the neighbours here settle it: past the ends of this list (a display: contents parent) is unknown.
			enum class box_kind
			{
				nothing,
				white_space,
				text,
				block,
				contents,
				other
			};

			bool shown(const element::ptr& el) const
			{
				if(meter) return el->tag() == (meter->native() ? __tag_meter_native_bar_ : __tag_meter_inner_);
				if(textarea) return el->tag() == __tag_field_text_;
				if(label) return el->tag() == __tag_before_;
				if(closed && el->is_text()) return false;
				if(assigned && !el->shown_as()->m_slotted) return false;

				// top-layer boxes are appended to the root
				if(top_layer && doc->in_top_layer(el.get())) return false;

				// <relative-time>Nov 28, 2026</relative-time> showed its fallback text next to the shadow tree's "5 minutes ago"
				if(self.m_shadow_scope != 0 && el->shown_as()->unslotted()) return false;

				// the provisional frame: what a streaming parser would not have reached yet
				if(doc && doc->render_cutoff_hides(el.get())) return false;

				return true;
			}

			box_kind kind_of(const element::ptr& el) const
			{
				if(!shown(el) || el->is_comment()) return box_kind::nothing;

				const style_display d = el->css().get_display();
				if(d == display_none) return box_kind::nothing;

				if(el->is_text())
				{
					auto* t = dynamic_cast<const el_text*>(el.get());
					return t && t->is_white_space() ? box_kind::white_space : box_kind::text;
				}

				if(d == display_contents) return box_kind::contents;

				if(el->is_block_box() && el->css().get_float() == float_none &&
				   !is_one_of(el->css().get_position(), element_position_absolute, element_position_fixed))
				{
					return box_kind::block;
				}

				return box_kind::other;
			}

			// the first neighbour with a box, or nothing at an end
			box_kind neighbour(child_iter at, bool back) const
			{
				for(auto it = at;;)
				{
					if(back)
					{
						if(it == self.m_children.begin()) return box_kind::nothing;
						--it;
					}
					else if(++it == self.m_children.end())
						return box_kind::nothing;

					box_kind k = kind_of(*it);
					if(k != box_kind::nothing && k != box_kind::white_space) return k;
				}
			}

			bool dropped(child_iter at) const
			{
				if(in_block)
				{
					box_kind before = neighbour(at, true);
					box_kind after = neighbour(at, false);

					bool ends = own ? (before == box_kind::nothing || before == box_kind::block) &&
					                      (after == box_kind::nothing || after == box_kind::block)
					                : before == box_kind::block && after == box_kind::block;
					return ends && (before == box_kind::block || after == box_kind::block);
				}

				if(in_items)
				{
					box_kind before = neighbour(at, true);
					return before == box_kind::block || before == box_kind::other || (own && before == box_kind::nothing);
				}

				return false;
			}
	};

	element::child_boxes element::child_boxes::of(const element& self, document* doc, const render_item* ret)
	{
		const bool top_layer = doc && doc->has_top_layer();

		// A slot that was given nodes shows them and not its own children, which are what it shows with none.
		// Reddit's search field has a magnifier in its icon slot and passes its logo into it: both were drawn.
		bool assigned = false;
		if(self.tag() == _slot_)
		{
			for(const auto& el : self.m_children)
			{
				if(el->m_slotted)
				{
					assigned = true;
					break;
				}
			}
		}

		// a <progress> or <meter> shows one pair of its internal boxes, never its fallback content
		const el_meter* meter = is_one_of(self.tag(), _progress_, _meter_) ? dynamic_cast<const el_meter*>(&self) : nullptr;

		const bool own = ret && ret->src_el().get() == &self;
		const bool in_block = ret && (typeid(*ret) == typeid(render_item_block) || typeid(*ret) == typeid(render_item_block_context) ||
		                              typeid(*ret) == typeid(render_item_inline_context));
		const bool in_items = ret && (typeid(*ret) == typeid(render_item_flex) || typeid(*ret) == typeid(render_item_grid));

		const el_option* option = self.tag() == _option_ ? dynamic_cast<const el_option*>(&self) : nullptr;
		const bool label = option && option->shows_label();

		const bool closed = self.tag() == _details_ && !self.get_attr("open");

		return {self, doc, top_layer, assigned, meter, self.tag() == _textarea_, label, closed, own, in_block, in_items};
	}

	void element::add_children_render_items(const std::shared_ptr<render_item>& ret) const
	{
		const auto doc = get_document();
		const child_boxes boxes = child_boxes::of(*this, doc.get(), ret.get());

		for(auto at = m_children.cbegin(); at != m_children.cend(); ++at)
		{
			const auto& el = *at;
			if(!boxes.shown(el)) continue;

			if(el->css().get_display() == display_contents)
			{
				el->add_children_render_items(ret);
				continue;
			}

			if(el->is_text())
			{
				if(auto text = dynamic_cast<el_text*>(el.get()))
				{
					if(!text->is_white_space() || !boxes.dropped(at)) text->add_render_items(ret);
					continue;
				}
			}

			if(auto kept = doc ? doc->take_reusable_render(el.get()) : nullptr)
			{
				kept->parent(ret);
				ret->add_child(kept);
				continue;
			}

			auto ri = el->create_render_item(ret);
			if(ri)
			{
				ret->add_child(ri);
			}
		}
	}

	bool element::block_level_children(bool items, std::vector<element::ptr>& out) const
	{
		const auto doc = get_document();
		const child_boxes boxes = child_boxes::of(*this, doc.get(), nullptr);
		if(boxes.meter || boxes.textarea || boxes.label) return false;

		for(const auto& el : m_children)
		{
			const auto kind = boxes.kind_of(el);
			if(kind == child_boxes::box_kind::nothing) continue;
			if(kind == child_boxes::box_kind::text) return false;

			if(kind == child_boxes::box_kind::white_space)
			{
				if(!items && !el->is_dropped_space()) return false;
				continue;
			}

			if(kind == child_boxes::box_kind::contents)
			{
				if(!el->block_level_children(items, out)) return false;
				continue;
			}

			const auto& c = el->css();

			// outside a table these get anonymous tables around them
			if(is_one_of(c.get_display(), display_table_cell, display_table_row, display_table_row_group, display_table_header_group,
			             display_table_footer_group, display_table_caption, display_table_column, display_table_column_group))
				return false;

			const bool out_of_flow = is_one_of(c.get_position(), element_position_absolute, element_position_fixed);
			if(items ? !el->is_block_box() : el->is_inline() && !out_of_flow) return false;

			out.push_back(el);
		}

		return true;
	}

	int element::tree_scope() const
	{
		// hot: called for every matched rule
		uint32_t gen = document::shadow_generation();
		if(m_scope_gen == gen) return m_scope_cache;

		int scope = 0;
		if(m_scope_root)
		{
			scope = m_scope_root;
		}
		else if(m_slotted)
		{
			// a slotted light child is in the scope of the slot's host
			auto slot = parent();
			int inner = slot ? slot->tree_scope() : 0;
			auto host = slot;
			while(host && (inner == 0 || host->m_shadow_scope != inner))
				host = host->parent();

			scope = host ? host->tree_scope() : 0;
		}
		else if(auto p = parent())
		{
			scope = p->tree_scope();
		}

		m_scope_cache = scope;
		m_scope_gen = gen;
		return scope;
	}

	bool element::unslotted() const
	{
		auto p = parent();
		if(!p || p->m_shadow_scope == 0 || m_scope_root == p->m_shadow_scope) return false;

		// the host's ::before and ::after are in neither tree
		return tag() != __tag_before_ && tag() != __tag_after_;
	}

	bool element::undistributed() const
	{
		const element* node = shown_as();
		if(node->unslotted()) return true;

		const element* p = node->parent_ptr();
		if(!p || p->tag() != _slot_ || node->m_slotted) return false;

		return std::any_of(p->m_children.begin(), p->m_children.end(), [](const element::ptr& child) { return child->m_slotted; });
	}

	void element::set_shadow_scope(int scope)
	{
		m_shadow_scope = scope;

		if(auto doc = get_document())
		{
			doc->shadow_changed();
			if(scope) doc->note_shadow_host(scope, shared_from_this());
		}
	}

	void element::set_scope_mark(int scope_root, bool slotted)
	{
		if(m_scope_root == scope_root && m_slotted == slotted) return;

		m_scope_root = scope_root;
		m_slotted = slotted;

		// a fragment's children are marked before they go into a shadow root, and their cached scope (and their
		// descendants') must go too
		if(auto doc = get_document())
			doc->shadow_changed();
		else
			document::bump_shadow_generation();
	}

	void element::add_render(const std::shared_ptr<render_item>& ri)
	{
		// prune only at powers of two or after a rebuild, to stay linear
		const size_t size = m_renders.size();
		if((size & (size - 1)) == 0 || m_renders.front().expired()) prune_renders();

		m_renders.push_back(ri);
	}

	void element::prune_renders()
	{
		std::erase_if(m_renders, [](const std::weak_ptr<render_item>& r) { return r.expired(); });
	}

	element::ptr element::_add_before_after(int type, const style& /*style*/)
	{
		element::ptr el;
		m_pseudo_children = true;

		if(type == 0)
		{
			el = std::make_shared<el_before>(get_document());
			m_children.insert(m_children.begin(), el);
		}
		else
		{
			el = std::make_shared<el_after>(get_document());
			m_children.insert(m_children.end(), el);
		}

		el->parent(shared_from_this());
		return el;
	}

	void element::remove_content_children()
	{
		for(auto it = m_children.begin(); it != m_children.end();)
		{
			if((*it)->tag() == __tag_before_ || (*it)->tag() == __tag_after_)
			{
				++it;
				continue;
			}

			(*it)->parent(nullptr);
			it = m_children.erase(it);
		}

		content_removed();
	}

	bool element::is_block_formatting_context() const
	{
		const auto& c = css();
		const auto display = c.get_display();

		if(is_one_of(display, display_inline_block, display_table_cell, display_inline_flex, display_flex, display_inline_grid,
		             display_grid, display_table_caption))
			return true;

		if(c.get_float() != float_none || is_one_of(c.get_position(), element_position_absolute, element_position_fixed) ||
		   c.get_overflow() > overflow_visible || c.is_independent_fc() || c.is_multicol())
			return true;

		const element* par = parent_ptr();
		if(!par || tag() == _fieldset_ || (tag() == _legend_ && par->tag() == _fieldset_)) return true;

		return display == display_block &&
		       is_one_of(par->css().get_display(), display_inline_flex, display_flex, display_inline_grid, display_grid);
	}

	bool element::is_dropped_space() const
	{
		return is_text() && is_white_space() && is_one_of(css().get_white_space(), white_space_normal, white_space_nowrap);
	}

	// a whole number with an optional sign
	static bool counter_number(const std::string& token, int& out)
	{
		if(token.empty() || isspace((unsigned char) token[0])) return false;

		char* end = nullptr;
		const long n = strtol(token.c_str(), &end, 10);
		if(*end) return false;

		out = (int) std::clamp(n, (long) INT_MIN, (long) INT_MAX);
		return true;
	}

	void html::element::parse_counter_tokens(const string_vector& tokens, int default_value,
	                                         const std::function<void(string_id, int)>& handler)
	{
		std::string name;
		int value = default_value;
		auto flush = [&]
		{
			if(!name.empty() && t_strcasecmp(name.c_str(), "none") != 0) handler(_id(name), value);

			name.clear();
			value = default_value;
		};

		for(const auto& token : tokens)
		{
			if(token.find_first_not_of(whitespace) == std::string::npos) continue;
			if(!name.empty() && counter_number(token, value)) continue;

			flush();
			name = token;
		}

		flush();
	}

	pixel_t html::element::v_scroll(pixel_t dy) const
	{
		auto ri_el = const_cast<element*>(this)->get_render_item();
		if(!ri_el)
		{
			return 0_px;
		}

		return ri_el->v_scroll(dy);
	}

	pixel_t html::element::h_scroll(pixel_t dx) const
	{
		auto ri_el = const_cast<element*>(this)->get_render_item();
		if(!ri_el)
		{
			return 0_px;
		}

		return ri_el->h_scroll(dx);
	}

	namespace
	{
		bool is_row(style_display display)
		{
			return is_one_of(display, display_table_row, display_table_row_group, display_table_header_group, display_table_footer_group);
		}

		bool is_column(style_display display)
		{
			return is_one_of(display, display_table_column, display_table_column_group);
		}

		// up from a cell
		std::shared_ptr<render_item> part_around(const element* part, const element* inside)
		{
			for(const auto& child : inside->children())
			{
				auto ri = child->get_render_item();
				if(!ri && is_row(child->css().get_display()))
				{
					if(auto found = part_around(part, child.get())) return found;
				}

				for(ri = ri ? ri->parent() : nullptr; ri; ri = ri->parent())
				{
					if(ri->src_el().get() == part) return ri;
					if(is_one_of(ri->css().get_display(), display_table, display_inline_table)) break;
				}
			}

			return nullptr;
		}

		std::shared_ptr<render_item> part_below(const element* part, const render_item& around)
		{
			for(const auto& ri : around.children())
			{
				if(ri->src_el().get() == part) return ri;

				const style_display display = ri->css().get_display();
				if(!is_row(display) && !is_column(display)) continue;

				if(auto found = part_below(part, *ri)) return found;
			}

			return nullptr;
		}
	} // namespace

	std::shared_ptr<render_item> html::element::painted_item()
	{
		if(auto own = get_render_item()) return own;

		const style_display display = css().get_display();
		if(!is_row(display) && !is_column(display)) return nullptr;

		if(is_row(display))
		{
			if(auto found = part_around(this, this)) return found;
		}

		// without cells: down from the table
		for(auto p = parent_ptr(); p; p = p->parent_ptr())
		{
			if(is_one_of(p->css().get_display(), display_table, display_inline_table))
			{
				const auto table = p->get_render_item();
				return table ? part_below(this, *table) : nullptr;
			}
		}

		return nullptr;
	}

	void html::element::run_on_renderers(const std::function<bool(const std::shared_ptr<render_item>&)>& func)
	{
		for(const auto& weak_ri : m_renders)
		{
			auto ri = weak_ri.lock();
			if(ri)
			{
				if(!func(ri))
				{
					break;
				}
			}
		}
	}

	const background* element::get_background(bool /*own_only*/) YURBA_HTML_RETURN_FUNC(nullptr);

	void element::add_style(const style& /*style*/) YURBA_HTML_EMPTY_FUNC;
	void element::select_all(const css_selector& /*selector*/, elements_list& /*res*/) YURBA_HTML_EMPTY_FUNC;
	elements_list element::select_all(const css_selector& /*selector*/) YURBA_HTML_RETURN_FUNC(elements_list());
	elements_list element::select_all(const std::string& /*selector*/) YURBA_HTML_RETURN_FUNC(elements_list());
	element::ptr element::select_one(const css_selector& /*selector*/) YURBA_HTML_RETURN_FUNC(nullptr);
	element::ptr element::select_one(const std::string& /*selector*/) YURBA_HTML_RETURN_FUNC(nullptr);
	element::ptr element::find_adjacent_sibling(const element::ptr& /*el*/, css_compound_ref /*selector*/, bool /*apply_pseudo*/ /*= true*/,
	                                            bool* /*is_pseudo*/ /*= 0*/) YURBA_HTML_RETURN_FUNC(nullptr);
	element::ptr element::find_sibling(const element::ptr& /*el*/, css_compound_ref /*selector*/, bool /*apply_pseudo*/ /*= true*/,
	                                   bool* /*is_pseudo*/ /*= 0*/) YURBA_HTML_RETURN_FUNC(nullptr);
	bool element::is_nth_last_child(const element::ptr& /*el*/, int /*num*/, int /*off*/, bool /*of_type*/,
	                                const css_selector::vector& /*selector_list*/) const YURBA_HTML_RETURN_FUNC(false);
	bool element::is_nth_child(const element::ptr&, int /*num*/, int /*off*/, bool /*of_type*/,
	                           const css_selector::vector& /*selector_list*/) const YURBA_HTML_RETURN_FUNC(false);
	bool element::is_only_child(const element::ptr& /*el*/, bool /*of_type*/) const YURBA_HTML_RETURN_FUNC(false);
	void element::get_content_size(size& /*sz*/, pixel_t /*max_width*/) YURBA_HTML_EMPTY_FUNC;

	element::ptr element::content_at(pixel_t /*x*/, pixel_t /*y*/, pixel_t /*width*/, pixel_t /*height*/)
	{
		return shared_from_this();
	}

	bool element::appendChild(const ptr& /*el*/) YURBA_HTML_RETURN_FUNC(false);
	bool element::insertBefore(const ptr& /*el*/, const ptr& /*before*/) YURBA_HTML_RETURN_FUNC(false);
	bool element::removeChild(const ptr& /*el*/) YURBA_HTML_RETURN_FUNC(false);
	void element::clearRecursive() YURBA_HTML_EMPTY_FUNC;

	const string_map& element::attributes() const
	{
		static const string_map empty;
		return empty;
	}

	void element::remove_attr(const char* /*name*/) YURBA_HTML_EMPTY_FUNC;

	void element::reset_styles()
	{
		m_used_styles.clear();

		for(auto& el : m_children)
		{
			el->reset_styles();
		}
	}

	string_id element::id() const YURBA_HTML_RETURN_FUNC(empty_id);
	const char* element::get_tagName() const YURBA_HTML_RETURN_FUNC("");
	void element::set_tagName(const char* /*tag*/) YURBA_HTML_EMPTY_FUNC;
	void element::set_data(const char* /*data*/) YURBA_HTML_EMPTY_FUNC;
	void element::set_attr(const char* /*name*/, const char* /*val*/) YURBA_HTML_EMPTY_FUNC;
	void element::apply_stylesheet(const html::css& /*stylesheet*/) YURBA_HTML_EMPTY_FUNC;
	void element::refresh_styles(bool /*recursive*/) YURBA_HTML_EMPTY_FUNC;
	void element::on_click() YURBA_HTML_EMPTY_FUNC;
	void element::compute_styles(bool /*recursive*/) YURBA_HTML_EMPTY_FUNC;
	const char* element::get_attr(const char* /*name*/, const char* def /*= 0*/) const YURBA_HTML_RETURN_FUNC(def);
	bool element::is_white_space() const YURBA_HTML_RETURN_FUNC(false);
	bool element::is_space() const YURBA_HTML_RETURN_FUNC(false);
	bool element::is_body() const YURBA_HTML_RETURN_FUNC(false);
	bool element::is_break() const YURBA_HTML_RETURN_FUNC(false);

	bool element::on_mouse_over() YURBA_HTML_RETURN_FUNC(false);
	bool element::on_mouse_leave() YURBA_HTML_RETURN_FUNC(false);
	bool element::on_lbutton_down() YURBA_HTML_RETURN_FUNC(false);
	bool element::on_lbutton_up(const bool /*is_click*/) YURBA_HTML_RETURN_FUNC(false);
	bool element::set_pseudo_class(string_id /*cls*/, bool /*add*/) YURBA_HTML_RETURN_FUNC(false);
	bool element::set_class(const char* /*pclass*/, bool /*add*/) YURBA_HTML_RETURN_FUNC(false);
	bool element::is_replaced() const YURBA_HTML_RETURN_FUNC(false);
	void element::draw(uint_ptr /*hdc*/, pixel_t /*x*/, pixel_t /*y*/, const position* /*clip*/,
	                   const std::shared_ptr<render_item>& /*ri*/) YURBA_HTML_EMPTY_FUNC;
	void element::draw_background(uint_ptr /*hdc*/, pixel_t /*x*/, pixel_t /*y*/, const position* /*clip*/,
	                              const std::shared_ptr<render_item>& /*ri*/) YURBA_HTML_EMPTY_FUNC;
	void element::get_text(std::string& /*text*/) const YURBA_HTML_EMPTY_FUNC;
	void element::parse_attributes() YURBA_HTML_EMPTY_FUNC;
	int element::select(const css_selector::vector& /*selector_list*/, bool /*apply_pseudo*/) YURBA_HTML_RETURN_FUNC(select_no_match);
	int element::select(const std::string& /*selector*/) YURBA_HTML_RETURN_FUNC(select_no_match);
	int element::select(const css_selector& /*selector*/, bool /*apply_pseudo*/) YURBA_HTML_RETURN_FUNC(select_no_match);
	int element::select_chain(css_compound_ref /*selector*/, bool /*apply_pseudo*/) YURBA_HTML_RETURN_FUNC(select_no_match);
	int element::select(const css_element_selector& /*selector*/, bool /*apply_pseudo*/) YURBA_HTML_RETURN_FUNC(select_no_match);
	element::ptr element::find_ancestor(const css_selector& /*selector*/, bool /*apply_pseudo*/, bool* /*is_pseudo*/)
		YURBA_HTML_RETURN_FUNC(nullptr);

	void element::adopt(const std::shared_ptr<document>& doc)
	{
		auto old_doc = get_document();
		if(old_doc != doc)
		{
			if(auto style = dynamic_cast<el_style*>(this))
				style->sheet_removed();
			else if(auto link = dynamic_cast<el_link*>(this))
				link->sheet_removed();

			// documents hold raw pointers to these; the destructor unregisters only from m_doc
			if(auto image = dynamic_cast<el_image*>(this))
			{
				if(old_doc) old_doc->remove_image_element(image);
				if(doc) doc->add_image_element(image);
			}
			else if(dynamic_cast<el_base*>(this))
			{
				if(old_doc) old_doc->remove_base_element(this);
				if(doc) doc->add_base_element(this);
			}
			else if(is_one_of(tag(), _iframe_, _embed_, _object_))
			{
				if(old_doc) old_doc->remove_frame_element(this);
				if(doc) doc->add_frame_element(shared_from_this());
			}

			m_doc = doc;
			// the boxes stay in the old document's tree until its next layout
			m_renders.clear();
			if(auto html = as_html_tag(); html && old_doc && doc && old_doc->mode() != doc->mode()) html->read_names();

			m_initialized = false;
			m_used_styles.clear();
			m_text_css.reset();
		}

		for(const auto& c : m_children)
			c->adopt(doc);
	}
} // namespace yurba::html
