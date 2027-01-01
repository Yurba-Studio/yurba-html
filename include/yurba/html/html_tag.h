#ifndef YURBA_HTML_HTML_TAG_H
#define YURBA_HTML_HTML_TAG_H

#include "element.h"
#include "background.h"
#include "css_selector.h"
#include "document_types.h"
#include "line_box.h"
#include "style.h"
#include "style_pool.h"
#include "stylesheet.h"
#include "table.h"
#include "scrollbar.h"
#include <cstring>

namespace yurba::html
{
	class element_animations;
	struct pseudo_carry;

	// A few ids: 8 bytes in the element, which hold one id themselves; more are in a block, its size first. The classes of
	// an element and the pseudo-classes it is in (:link, :hover, :root, :defined, custom states).
	class id_list
	{
			struct block
			{
					uint32_t size;
					uint32_t cap;
					string_id ids[1];
			};

			// mark is odd, as no block's address is
			struct single
			{
					uint32_t mark;
					string_id id;
			};

			union
			{
					block* m = nullptr;
					single m_one;
			};

			bool is_one() const { return (m_one.mark & 1) != 0; }

			void set_one(string_id id) { m_one = {1, id}; }

			void drop()
			{
				if(!is_one()) ::operator delete(m);
			}

			static block* make(uint32_t cap)
			{
				auto* b = static_cast<block*>(::operator new(offsetof(block, ids) + cap * sizeof(string_id)));
				b->size = 0;
				b->cap = cap;
				return b;
			}

		public:
			id_list() = default;

			id_list(const id_list& o)
			{
				if(o.is_one())
				{
					set_one(o.m_one.id);
					return;
				}

				if(o.empty()) return;

				m = make(o.m->size);
				m->size = o.m->size;
				std::copy_n(o.m->ids, o.m->size, m->ids);
			}

			id_list(id_list&& o) noexcept { swap(o); }

			id_list& operator=(id_list o) noexcept
			{
				swap(o);
				return *this;
			}

			~id_list() { drop(); }

			void swap(id_list& o) noexcept
			{
				char mine[sizeof(id_list)];
				memcpy(mine, &m_one, sizeof(mine));
				memcpy(&m_one, &o.m_one, sizeof(mine));
				memcpy(&o.m_one, mine, sizeof(mine));
			}

			void clear()
			{
				drop();
				m_one = {};
				m = nullptr;
			}

			const string_id* begin() const { return is_one() ? &m_one.id : m ? m->ids : nullptr; }

			const string_id* end() const { return begin() + size(); }

			size_t size() const { return is_one() ? 1 : m ? m->size : 0; }

			bool empty() const { return size() == 0; }

			void push_back(string_id id)
			{
				if(is_one())
				{
					block* b = make(4);
					b->size = 1;
					b->ids[0] = m_one.id;
					m = b;
				}
				else if(!m)
				{
					return set_one(id);
				}

				if(m->size == m->cap)
				{
					block* b = make(m->cap * 2);
					b->size = m->size;
					std::copy_n(m->ids, m->size, b->ids);
					::operator delete(m);
					m = b;
				}

				m->ids[m->size++] = id;
			}

			void erase(const string_id* it)
			{
				if(is_one()) return clear();

				const size_t i = it - m->ids;
				std::copy(m->ids + i + 1, m->ids + m->size, m->ids + i);
				m->size--;
			}
	};

	class html_tag : public element
	{
			friend class elements_iterator;
			friend class el_table;
			friend class table_grid;
			friend class line_box;
			friend class element_animations;
			friend class document;

		public:
			// -webkit-center etc., so block children are aligned too
			static std::string legacy_align(const char* value);
			using ptr = std::shared_ptr<html_tag>;

		protected:
			string_id m_id = empty_id;
			id_list m_classes;
			style m_style;
			string_map m_attrs;
			id_list m_pseudo_classes;
			element_animations_ptr m_animations;
			// var() prefers these over the style
			void add_animated_props();
			// the declarations under animated values an animation no longer writes
			void drop_animated_props();

			// the animated values of custom properties, which var() prefers over the style
			const lazy_map<string_id, css_token_vector>& animated_vars() const { return rare().m_animated_vars; }

			lazy_map<string_id, css_token_vector>& animated_vars_w() { return rare_w().m_animated_vars; }

			// added to the cascade above the author's normal declarations
			const lazy_map<string_id, std::string>& animated_props() const { return rare().m_animated_props; }

			lazy_map<string_id, std::string>& animated_props_w() { return rare_w().m_animated_props; }

		public:
			const property_value& cascaded_property(string_id name) const { return m_style.get_property(name); }

			const props_map& cascaded_properties() const { return m_style.properties(); }

			// without the animated value; nullptr if unknown
			const property_value* underlying_property(string_id name) const
			{
				const property_value* v = &m_style.get_property(name);
				if(v->m_cascade != cascade_animation) return v;

				const auto& under = rare().m_props_underlying;
				auto it = under.find(name);
				return it == under.end() ? nullptr : &it->second;
			}

		protected:
			bool m_styles_computed = false;
			// style attribute changed since m_style was built: compute_styles can't remove the old declarations, so
			// m_style is rebuilt first (refresh_styles)
			bool m_inline_changed = false;
			// the structure_flag bits below (here to fill the word with the flags around it)
			uint16_t m_structure_flags = 0;
			unsigned m_style_epoch = 0;
			// the custom properties before substitution, of the few elements whose rules declare some
			lazy_vector<std::pair<string_id, property_value>> m_var_decls;
			uint64_t m_layout_sig = 0;
			bool m_layout_sig_valid = false;
			// since the render items were last notified
			bool m_layout_style_changed = false;
			// since document::layout_changed last ran, for changes deeper than restyles compare
			bool m_display_changed = false;
			// text_boxes_key is another: the boxes of the texts in it have to be made anew
			bool m_spaces_changed = false;
			// display: none, with restyles of the elements inside put off until it is shown (document::defer_hidden)
			bool m_hidden_stale = false;
			// display: none, and its descendants kept the styles they had before (document::skip_hidden_children)
			bool m_children_skipped = false;
			// document::m_hidden_epoch when a read last restyled it inside such a subtree
			unsigned m_hidden_fresh = 0;
			// document::m_structure_clock when flush_inserted styled it as an inserted root
			unsigned m_inserted_at = 0;

		public:
			// tree-structure dependencies of the selectors matched on this element and its children
			enum structure_flag : uint16_t
			{
				sf_has_self = 1,               // :has() in the element's own compound; restyle the element
				sf_has_subtree = 2,            // :has() in an ancestor's or sibling's compound; restyle the subtree
				sf_children_adjacent = 4,      // children use + or :first-child; restyle the next child
				sf_children_forward = 8,       // ~, :nth-child(), :nth-of-type(), :first-of-type; restyle later children
				sf_children_last = 16,         // :last-child, :only-child; restyle the previous child
				sf_children_backward = 32,     // :nth-last-child(), :nth-last-of-type(), :last-of-type; restyle earlier
				sf_empty = 64,                 // :empty
				sf_children_has_sibling = 128, // a child has :has(+ x) or :has(~ x)
				sf_has_following = 256,        // :has() on a previous sibling (div:has(x) ~ p); restyle following siblings
			};

			uint16_t structure_flags() const { return m_structure_flags; }

			void add_structure_flags(uint16_t flags) { m_structure_flags |= flags; }

			// a structure change restyles only if a recorded :has() result changed
			void record_has(const css_selector::vector* list, bool result);
			// also resets the recorded results to the current ones
			bool has_results_changed();

			bool styles_computed() const { return m_styles_computed; }

			// dir="auto", or a <bdi> without a direction
			bool has_auto_dir() const;
			bool auto_dir_is_rtl() const;

			// styles that depend on the text inside: :empty, ::first-letter, ::first-line
			bool text_sensitive_styles() const
			{
				return (m_structure_flags & sf_empty) || !rare().m_first_letter_rules.empty() || !rare().m_first_line_rules.empty() ||
				       rare().m_is_first_letter_box || !rare().m_first_letter.expired() || !rare().m_first_letter_text.expired();
			}

			// What children's computed styles depend on, compared before and after a restyle: inherited values, plus the
			// element's own box when a child uses inherit/unset or the element is inline (relative offsets reach its text).
			// hand gets css().child_signature(), which is mostly hashed for it anyway
			uint64_t children_style_signature(uint64_t* hand = nullptr) const;
			// inherits a property of its parent's own box (background, border colours) or animates: the parent's box is
			// part of what it reads
			bool reads_parent_box() const;

		private:
			struct has_result
			{
					// list is only compared; keep holds its selectors so a result stays checkable after other sheets are removed
					const css_selector::vector* list = nullptr;
					css_selector::vector keep;
					bool result = false;
			};

		private:
			struct first_line_part
			{
					std::weak_ptr<element> box;
					std::weak_ptr<element> text;
					size_t bytes = 0;
			};

			void apply_first_line();

			// chain: the elements from this one's child down to the text's parent
			struct first_line_item
			{
					std::shared_ptr<element> text;
					std::vector<html_tag*> chain;
			};

			void first_line_texts(std::vector<first_line_item>& out, std::vector<html_tag*>& blocks);
			void first_line_style(const std::vector<html_tag*>& chain, style& out) const;
			// hints go between master and author styles; m_master_styles counts master selectors in m_used_styles
			std::shared_ptr<style> m_hints;
			uint32_t m_master_styles = 0;

			bool only_plain_rules() const;
			void find_tests(const html::css* const (&sheets)[3], rule_changes& c) const;
			std::shared_ptr<const matched_rules> make_rules(const rule_changes& c, const rule_changes::outcome& now,
			                                                style_pool& pool) const;
			// The tree of the rule against the element's own: the shadow tree (:host), the slot's tree (::slotted()) or the
			// tree around the shadow tree the element is in (::part())
			rule_context context_of_rule(const css_selector& sel) const;

		private:
			bool m_style_read = false;

		public:
			void select_all(const css_selector& selector, elements_list& res) override;
			void propagate_animated_values(web_color old_color, visibility old_visibility);
			void avoid_background_bleed(background_layer& layer, const std::shared_ptr<render_item>& ri) const;
			void draw_text_clipped_background(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
			                                  const std::shared_ptr<render_item>& ri, const background* bg,
			                                  const std::vector<std::pair<int, background_layer>>& layers);

		public:
			explicit html_tag(const std::shared_ptr<document>& doc);
			bool can_share_styles() const;

			// this element must be new and not yet styled
			void share_styles_from(const html_tag& src);

			// all that share_styles_from takes, without the element
			struct kept_styles
			{
					string_id tag = empty_id;
					style declared;
					lazy_vector<std::pair<string_id, property_value>> vars;
					used_list used;
					uint32_t master = 0;
					std::shared_ptr<css_properties> css;
					std::shared_ptr<css_properties> text_css;
					uint64_t layout_sig = 0;
					bool layout_sig_valid = false;
					uint16_t structure_flags = 0;
			};

			kept_styles keep_styles() const;
			void take_styles(const kept_styles& from, document& doc);
			void positioned_changed(document* doc);
			// apply styles the pseudo-elements' content children
			void share_pseudo_elements_from(const html_tag& src, const std::function<void(const element::ptr&)>& apply);
			// anonymous wrapper box
			explicit html_tag(const std::shared_ptr<element>& parent, const std::string& style = "display: block");

			bool appendChild(const element::ptr& el) override;
			bool insertBefore(const element::ptr& el, const element::ptr& before) override;
			bool removeChild(const element::ptr& el) override;
			void content_removed() override;
			void clearRecursive() override;

			const string_map& attributes() const override { return m_attrs; }

			void add_names(css_bloom& bloom) const override
			{
				bloom.add(m_tag);

				if(m_id != empty_id) bloom.add(m_id);

				for(string_id cls : m_classes)
					bloom.add(cls);
			}

			void remove_attr(const char* name) override;

			// a checkbox or a radio button that is on, a selected <option>
			virtual bool checked() const { return false; }

			void reset_styles() override;
			string_id id() const override;
			const char* get_tagName() const override;
			void set_tagName(const char* tag) override;
			void set_data(const char* data) override;

			const id_list& classes() const { return m_classes; }

			// after a change of m_classes
			void note_class_bits();

			// in source order; the names are lowercase, those with a namespace are keys of attr_key.h
			const string_map& attrs() const { return m_attrs; }

			// the same attribute under another key, in its place
			void rename_attr(std::string_view from, std::string to) { m_attrs.rename(from, std::move(to)); }

			void set_attr(const char* name, const char* val) override;
			// all of from's, for an element that has none
			virtual void copy_attributes(const html_tag& from);

			// a new element took all of them at once, not through set_attr
			virtual void attributes_taken() {}

			// the classes and the id from their attributes again: a quirks document has them in lower case
			void read_names();
			void read_names(document_mode mode);

			void set_tag_id(string_id tag) override { m_tag = tag; }

			void add_presentational_hint(string_id name, const std::string& value) { m_style.add_property(name, value); }

			// no rule overrode the hint
			bool from_presentational_hint(string_id name) const;
			// An attribute that parse_attributes() of this element makes a hint of. When a script changes one on an
			// element that has its styles, the hints are made again and the element is restyled: width set on an <img>
			// after the first layout, bgcolor on a table, frameborder on an <iframe> had no effect.
			bool presentational_attribute(const std::string& name) const;
			void remake_presentational_hints();

			// for an already styled element; refresh styles afterwards
			void update_presentational_hint(string_id name, const std::string& value)
			{
				if(!m_hints)
					m_hints = std::make_shared<style>();
				else if(m_hints.use_count() > 1)
					m_hints = std::make_shared<style>(*m_hints);

				m_hints->add_property(name, value);
			}

			// before the hints of a styled element are made again from its attributes
			// one object for the many elements with the same hints; add_presentational_hint copies it first
			void share_presentational_hints(const std::shared_ptr<style>& hints) { m_hints = hints; }

			void clear_presentational_hints() { m_hints.reset(); }

			const char* get_attr(const char* name, const char* def = nullptr) const override;
			void apply_stylesheet(const html::css& stylesheet) override;
			void apply_stylesheet_self(const html::css& stylesheet);
			void apply_matched_rule(const css_selector::ptr& sel, uint32_t apply);
			bool apply_before_after_rule(const css_selector& sel, uint32_t apply);
			// how many rules of the sheet match it now without being among those it was styled with (document::check_styles);
			// the first of them in first
			size_t missing_rules(const html::css& stylesheet, const css_selector** first);
			// the sheet's rules that can match it, from the sheet's index; inside a shadow_doc_guard
			void rule_candidates(const html::css& stylesheet, std::vector<int>& out) const;
			bool container_queries_match(const css_selector& sel) const;
			void reset_styles_self();
			// its rules from nothing, and those it gives to its parts
			void match_rules(const html::css& master, const html::css& page, const html::css& user);
			// The rules after the change of names, from those matched before it; null where all have to be matched again.
			// sheets: the browser's, the page's and the user's; kept: document::m_rule_changes
			std::shared_ptr<const matched_rules> changed_rules(const html::css* const (&sheets)[3], std::vector<rule_changes>& kept,
			                                                   style_pool& pool, const name_changes& names);
			// in place of reset_styles_self and matching
			void take_rules(const matched_rules& rules);
			// nothing but its rules and its parent's style makes its style, and a new one starts nothing (transitions, loads)
			bool style_is_plain() const;
			// in place of take_rules and compute_styles(false)
			void take_known(const known_restyle& known);
			void apply_presentational_hints_self();
			void refresh_styles(bool recursive = true) override;

			// ::before and ::after: the rules their declarations come from, null where they came another way
			virtual const std::vector<std::shared_ptr<style>>* pseudo_rules() const { return nullptr; }

			const element* shown_as() const override;

			// moves the hints aside so apply_presentational_hints() can re-add them after the master CSS
			void save_presentational_hints();
			bool is_range_input() const;
			element::ptr find_slider_part(string_id tag) const;
			bool is_file_input() const;
			// the ::file-selector-button of an <input type=file>
			element::ptr find_file_button() const;
			// <button>, an <input> drawn as one, ::file-selector-button
			bool is_push_button() const;
			// a push button, text field or <select>
			bool has_native_look() const;
			void draw_native_look(uint_ptr hdc, position box, bool fill) const;
			void apply_presentational_hints();

			bool is_white_space() const override;

			bool is_body() const override;
			bool is_break() const override;

			bool on_mouse_over() override;
			bool on_mouse_leave() override;
			bool on_lbutton_down() override;
			bool on_lbutton_up(bool is_click) override;
			void on_click() override;
			bool set_pseudo_class(string_id cls, bool add) override;

			bool has_pseudo_class(string_id cls) const override { return std::ranges::contains(m_pseudo_classes, cls); }

			bool set_class(const char* pclass, bool add) override;
			bool is_replaced() const override;
			void compute_styles(bool recursive = true) override;
			bool is_animated() const override;
			// false once all animations have finished
			bool update_animations(double now, const std::function<void(const position&)>& redraw_box, bool& layers_changed);
			void draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const std::shared_ptr<render_item>& ri) override;
			void draw_background(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, const std::shared_ptr<render_item>& ri) override;
			// of a cell in a table with collapsed borders
			void draw_cell_border(uint_ptr hdc, position box) const;

			template<class Type>
			const Type& get_property(string_id name, bool inherited, const Type& default_value,
			                         uint_ptr css_properties_member_offset) const;
			bool get_custom_property(string_id name, css_token_vector& result) const;
			// includes ancestors' and animated ones
			void custom_property_names(std::vector<string_id>& out) const;
			int select_scoped(const css_selector& selector, bool apply_pseudo);
			// the tree a scoped rule matches this element for (a scope group serves several), -1 if none
			int rule_tree(const css_selector& selector) const;

			const property_value& get_declared_property(string_id name) const { return declared(name); }

			const element_animations* animations() const { return m_animations.get(); }

			// transitions then start from the read style even before the first frame
			void note_style_read() { m_style_read = true; }

			element_animations* scripted_animations();

			// a physical property set through its logical counterpart: the later one in the cascade wins
			const property_value& declared(string_id name) const
			{
				return m_style.has_logical() ? declared_logical(name) : m_style.get_property(name);
			}

			const property_value& declared_logical(string_id name) const;

			child_list& children();

			int select(const css_selector::vector& selector_list, bool apply_pseudo = true) override;
			int select(const std::string& selector) override;
			int select(const css_selector& selector, bool apply_pseudo = true) override;
			int select_chain(css_compound_ref selector, bool apply_pseudo = true) override;
			int select(const css_element_selector& selector, bool apply_pseudo = true) override;
			int pseudo_element_flags(const css_attribute_selector& attr) const;
			int select_pseudoclass(const css_attribute_selector& sel);
			bool select_sibling_position(const css_attribute_selector& sel, const element::ptr& el_parent);
			int select_state_pseudoclass(string_id name) const;
			// Constraint validation: 1 the control is invalid, 0 valid, -1 not validated at all (disabled, read-only,
			// a button that submits nothing, any element that is no control). A form and a fieldset are invalid
			// while a control inside is. range gets 1 for a value within min and max, 0 outside, -1 with no limits.
			int validity(int* range = nullptr) const;
			// disabled by its own attribute, an <option> by its <optgroup>, anything by a disabled <fieldset> around it
			// (whose first <legend> stays enabled)
			bool control_disabled() const;
			bool match_has(const css_selector::vector& selector_list);
			int select_attribute(const css_attribute_selector& sel) const;

			unsigned style_epoch() const { return m_style_epoch; }

			// changes with what counter-reset and counter-increment declare, 0 without them
			uint64_t counter_declarations() const;

			bool has_selector_key(const key_set& keys) const;
			// call when custom properties change; descendants are resubstituted without rematching
			void restore_vars();

			elements_list select_all(const std::string& selector) override;
			elements_list select_all(const css_selector& selector) override;

			element::ptr select_one(const std::string& selector) override;
			element::ptr select_one(const css_selector& selector) override;

			element::ptr find_ancestor(const css_selector& selector, bool apply_pseudo = true, bool* is_pseudo = nullptr) override;
			element::ptr find_adjacent_sibling(const element::ptr& el, css_compound_ref selector, bool apply_pseudo = true,
			                                   bool* is_pseudo = nullptr) override;
			element::ptr find_sibling(const element::ptr& el, css_compound_ref selector, bool apply_pseudo = true,
			                          bool* is_pseudo = nullptr) override;
			void get_text(std::string& text) const override;
			void parse_attributes() override;

			void get_content_size(size& sz, pixel_t max_width) override;
			void add_style(const style& style) override;
			// a matched rule's declarations, combined only if compute_styles doesn't take a cached style (style::queue)
			void queue_style(const style::ptr& rule);

			using scrollbar_style = html::scrollbar_style;
			const scrollbar_style& scrollbars();
			// the ::selection rules that match this element: their background-color and color (the element's own
			// color where they set none); false when none matches
			bool selection_style(web_color& background, web_color& text);

			const std::shared_ptr<html_tag>& scrollbar_thumb_images() const { return rare().m_scrollbar_thumb; }

		public:
			bool is_nth_child(const element::ptr& el, int num, int off, bool of_type,
			                  const css_selector::vector& selector_list) const override;
			bool is_nth_last_child(const element::ptr& el, int num, int off, bool of_type,
			                       const css_selector::vector& selector_list) const override;
			bool is_only_child(const element::ptr& el, bool of_type) const override;
			const background* get_background(bool own_only = false) override;

			std::string dump_get_name() override;

			struct marker_look;

		protected:
			void draw_list_marker(uint_ptr hdc, const position& pos, const std::shared_ptr<render_item>& ri);
			std::string get_list_marker_text(int index);
			std::string list_marker_with_suffix(const marker_look& look);
			size list_image_size() const;

		public:
			// A pseudo-element without a box in the tree (selection, marker, first-line...): a box of its rules under this
			// element. with_rules: null when it has none.
			std::shared_ptr<html_tag> pseudo_style(string_id name, bool with_rules);
			element::ptr find_placeholder() const;

			struct marker_look
			{
					// ::marker, null without rules
					std::shared_ptr<html_tag> own;
					// its content, instead of what list-style gives
					std::optional<std::string> text;
					bool shown = true;
			};

			marker_look list_marker_look();

			// what a list marker takes of the first line with list-style-position: inside
			pixel_t inside_marker_width();

		protected:
			element::ptr get_element_before(const style& style, bool create);
			void prepare_box() override;
			void release_first_letter();
			// new ::first-letter or ::first-line rules: a drawn element gets its box anew, which runs prepare_box
			void remake_drawn_box();

		public:
			bool has_first_line_rules() const { return !rare().m_first_line_rules.empty(); }

			// 0 outside a turned vertical flow, for its first box and for absolute boxes
			int turned_flow_dir() const;
			void release_first_line();
			// after a layout: the line ends elsewhere than the ::first-line boxes assumed
			bool first_line_outdated();
			void first_line_blocks(std::vector<std::shared_ptr<element>>& out);

		protected:
			element::ptr get_element_after(const style& style, bool create);

			void map_to_pixel_length_property(string_id prop_name, const std::string& attr_value);
			void map_to_pixel_length_property_with_default_value(string_id prop_name, const std::string& attr_value, int default_value);
			void map_to_dimension_property(string_id prop_name, const std::string& attr_value);
			void map_to_dimension_property_ignoring_zero(string_id prop_name, const std::string& attr_value);

		private:
			struct background_painter;
			struct style_pass;
			std::shared_ptr<html_tag> scrollbar_part_style(const std::shared_ptr<document>& doc, string_id part, int state = 0);
			void custom_scrollbars(const std::shared_ptr<document>& doc, scrollbar_style& s);

		private:
			// What few elements use (:has() results, ::first-letter, ::first-line, scrollbar styles), allocated at the
			// first write. Reads of a missing part see the defaults.
			struct rare_part
			{
					std::vector<has_result> m_has_results;
					bool m_has_changed = false;

					std::vector<style::ptr> m_first_letter_rules;
					std::weak_ptr<element> m_first_letter;
					std::weak_ptr<element> m_first_letter_text;
					bool m_is_first_letter_box = false;

					std::vector<style::ptr> m_first_line_rules;
					std::vector<first_line_part> m_first_line_parts;
					// offset in the whole text
					std::weak_ptr<element> m_first_line_end;
					size_t m_first_line_end_offset = 0;
					// False: the boxes take all the text that may be on the first line, to find where it ends. True: they
					// take the text up to there; at a width other than m_first_line_width it's measured again.
					bool m_first_line_measured = false;
					size_t m_first_line_content = 0; // of the texts it was measured with
					pixel_t m_first_line_width = 0;
					int m_first_line_tries = 0;
					bool m_first_line_no_text = false;
					bool m_first_line_registered = false;
					// the ancestor whose ::first-line also covers this block, and the blocks it covers
					std::weak_ptr<element> m_first_line_cover;
					std::vector<std::weak_ptr<element>> m_first_line_covered;
					// the text this ::first-line or ::first-letter box is cut from
					std::weak_ptr<element> m_first_line_source;

					// scrollbars(), computed for a box that scrolls
					std::unique_ptr<scrollbar_style> m_scrollbars;
					// the ::-webkit-scrollbar-thumb style when its background has images, which no single color stands for
					std::shared_ptr<html_tag> m_scrollbar_thumb;
					// what m_scrollbars was computed for
					unsigned m_scrollbars_epoch = 0;
					size_t m_scrollbars_rules = 0;

					// Animation state of the few animated elements, here to keep every element 48 bytes smaller (an element
					// and its shared_ptr block fit mimalloc's 640-byte size class, not the 768 one):
					// ::before and ::after animations kept until new pseudo-elements take them
					std::shared_ptr<pseudo_carry> m_pseudo_carry[2];
					// animated_vars() and animated_props(): an element gets them from its animations
					lazy_map<string_id, css_token_vector> m_animated_vars;
					bool m_still_animated = false; // in document::m_animated with its m_animations gone
					lazy_map<string_id, std::string> m_animated_props;
					// the values m_animated_props replaced in m_style
					lazy_map<string_id, property_value> m_props_underlying;
					// The declarations at the last restyle with a transition, shared with m_style until it changes:
					// written_transitions_changed reads the values before from them. Snapshotting every declared value as
					// text instead cost each restyled Leaflet tile and marker more than its cascade.
					std::shared_ptr<props_map> m_written_props;
					// The maps the near path of the style cache made (the entry's map with this element's transform and
					// z-index), from the entry's map m_except_from. One no one else holds is reused: a map's markers copied
					// the whole map at every restyle for two values. Two: m_written_props may hold the last one.
					std::shared_ptr<props_map> m_except_from;
					std::shared_ptr<props_map> m_except_maps[2];
			};

			std::unique_ptr<rare_part> m_rare_part;
			static const rare_part& empty_rare_part();

			const rare_part& rare() const { return m_rare_part ? *m_rare_part : empty_rare_part(); }

			rare_part& rare_w()
			{
				if(!m_rare_part) m_rare_part = std::make_unique<rare_part>();
				return *m_rare_part;
			}
	};

	inline child_list& html_tag::children()
	{
		return m_children;
	}

	// a length inherited from the parent is already zoomed
	void set_inherited_length(bool inherited);

	template<class Type>
	const Type& html_tag::get_property(string_id name, bool inherited, const Type& default_value,
	                                   uint_ptr css_properties_member_offset) const
	{
		const property_value& value = declared(name);
		set_inherited_length(false);

		if(value.is<Type>())
		{
			return value.get<Type>();
		}

		if(value.is<initial>() || (value.is<unset>() && !inherited))
		{
			return default_value;
		}

		if(inherited || value.is<inherit>() || value.is<unset>())
		{
			if(auto _parent = parent())
			{
				if constexpr(std::is_same_v<Type, css_length>) set_inherited_length(true);
				// NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
				return *reinterpret_cast<const Type*>(_parent->css().field_at(css_properties_member_offset));
			}

			return default_value;
		}

		return default_value;
	}

	inline html_tag* element::as_html_tag()
	{
		return m_kind == node_kind::tag ? static_cast<html_tag*>(this) : nullptr;
	}

	inline const html_tag* element::as_html_tag() const
	{
		return m_kind == node_kind::tag ? static_cast<const html_tag*>(this) : nullptr;
	}
} // namespace yurba::html

#endif // YURBA_HTML_HTML_TAG_H
