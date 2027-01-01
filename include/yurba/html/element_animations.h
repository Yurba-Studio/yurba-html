#ifndef YURBA_HTML_ELEMENT_ANIMATIONS_H
#define YURBA_HTML_ELEMENT_ANIMATIONS_H

#include <limits>
#include <vector>
#include "css_animation.h"
#include "css_properties.h"
#include "css_property_registry.h"
#include <map>

namespace yurba::html
{
	class html_tag;
	class props_map;

	// from ap_width on, the properties affect layout
	enum anim_property
	{
		ap_opacity,
		ap_transform, // transform, translate, rotate and scale combined
		ap_color,
		ap_background_color,
		ap_border_top_color,
		ap_border_right_color,
		ap_border_bottom_color,
		ap_border_left_color,
		ap_box_shadow,
		ap_visibility,
		ap_width,
		ap_height,
		ap_min_width,
		ap_min_height,
		ap_max_width,
		ap_max_height,
		ap_left,
		ap_right,
		ap_top,
		ap_bottom,
		ap_margin_left,
		ap_margin_right,
		ap_margin_top,
		ap_margin_bottom,
		ap_padding_left,
		ap_padding_right,
		ap_padding_top,
		ap_padding_bottom,
		ap_row_gap,
		ap_column_gap,
		ap_flex_basis, // the last length
		ap_flex_grow,
		ap_flex_shrink,
		ap_count
	};

	static_assert(ap_count <= 64, "element_animations::apply reports the properties as a bit mask");
	constexpr uint64_t ap_layout_mask = ~((uint64_t(1) << ap_width) - 1);

	constexpr bool ap_is_length(int prop)
	{
		return prop >= ap_width && prop <= ap_flex_basis;
	}

	struct anim_value
	{
			float number = 0; // opacity, visibility, flex-grow, flex-shrink
			web_color color;
			css_transform transform;
			std::vector<css_box_shadow> shadows;
			css_length length; // from ap_width on
	};

	class element_animations
	{
			struct transition_state
			{
					int property = 0;
					anim_value from;
					anim_value to;
					double start = std::numeric_limits<double>::quiet_NaN(); // ms, NaN until the first update
					double duration = 0;
					double delay = 0;
					easing_function easing;
					double pause_time = -1; // ms, when a script paused it
					// for a transition reversed midway
					anim_value reversing_adjusted_start;
					double reversing_factor = 1;
					bool finished = false;
					bool run_sent = false;   // transitionrun was fired
					bool start_sent = false; // transitionstart was fired
			};

			struct track_point
			{
					float offset = 0;
					anim_value value;
					easing_function easing;
					int composite = 0; // 0 replace, 1 add to the underlying value, 2 the underlying value itself
			};

			// typed if registered with @property, else raw tokens animated discretely
			struct custom_point
			{
					float offset = 0;
					typed_value value;
					css_token_vector tokens;
					easing_function easing;
			};

			struct written_point
			{
					float offset = 0;
					std::string value; // empty: the underlying value
					easing_function easing;
					int composite = 0; // 1: added to the underlying value
			};

			struct written_transition
			{
					string_id name;
					std::string from;
					std::string to;
					double start = std::numeric_limits<double>::quiet_NaN();
					double duration = 0;
					double delay = 0;
					easing_function easing;
					double pause_time = -1;
					bool finished = false;
					bool run_sent = false;
					bool start_sent = false;
			};

			struct custom_transition
			{
					string_id name;
					typed_value from;
					typed_value to;
					double start = std::numeric_limits<double>::quiet_NaN();
					double duration = 0;
					double delay = 0;
					easing_function easing;
					double pause_time = -1;
					bool finished = false;
					bool run_sent = false;
					bool start_sent = false;
			};

			struct animation_state
			{
					css_animation def;
					keyframes_rule::ptr rule;
					// ms, NaN until the first update; finish() can put it before the document's own start
					double start = std::numeric_limits<double>::quiet_NaN();
					double pause_time = -1; // ms, when the animation was paused
					std::vector<track_point> tracks[ap_count];
					std::map<string_id, std::vector<custom_point>> custom_tracks;
					// properties element_animations doesn't animate itself, as written
					std::map<string_id, std::vector<written_point>> written_tracks;
					// 0 none, 1 animationstart, 2 animationend fired
					int event_phase = 0;
					double iterations_sent = 0;
					// Element.animate(): the script gives the progress; NaN when not in effect
					int script_id = 0;
					double script_progress = std::numeric_limits<double>::quiet_NaN();
					// out of effect while the style still names it
					bool cancelled = false;
					// Animation.pause() and play() count over animation-play-state
					std::optional<bool> script_paused;
			};

			anim_value m_base[ap_count]; // un-animated values
			bool m_has_base = false;
			bool m_overridden[ap_count] = {};
			std::vector<transition_state> m_transitions;
			std::vector<animation_state> m_animations;
			std::vector<custom_transition> m_custom_transitions;
			std::vector<written_transition> m_written_transitions;
			std::map<string_id, typed_value> m_custom_base;
			bool m_script_dirty = false;

		public:
			bool m_registered = false; // in the document's list of animated elements
			// the element and its descendants then get restyled
			bool m_custom_changed = false;
			bool m_props_changed = false;
			bool m_props_removed = false;
			html_tag* m_owner = nullptr;
			bool has_scroll_timelines() const;
			// 0..1 in the range; false if the timeline is inactive
			static bool scroll_progress(const html_tag* el, const css_animation& def, double& t);

			static void snapshot(const css_properties& css, anim_value* values);
			// The values displayed before the change: old_values holds all of them, or old_css is read for the properties
			// with a transition. Both null on the first computation.
			void style_changed(html_tag* el, double now, const css_properties* old_css = nullptr);
			// Whether both this and written_transitions_changed would start nothing on an element without animations;
			// written: as old there.
			static bool starts_nothing(const html_tag* el, const css_properties& old_css, const props_map* written);
			// changed gets a (1 << anim_property) bit per changed property
			bool apply(html_tag* el, double now, uint64_t* changed = nullptr);
			void start_pending(double now);
			// The value an inherited property gets from the parent's running animation: the base, and the target of a
			// transition of its own. False if the element shows an animated value instead.
			bool inherit_base(int prop, const anim_value& value);
			bool is_running(double now) const;
			// Element.animate() keyframes apply after the CSS animations, in the order they were made
			void script_set(html_tag* el, int id, const keyframes_rule::ptr& rule);
			void script_progress(int id, double progress);
			void script_remove(int id);

			enum class script_action
			{
				cancel,
				finish,
				seek, // to value, in ms
				pause,
				play,
			};
			void script_control(const std::string& name, bool transition, script_action action, double value, double now);

			bool script_dirty() const { return m_script_dirty; }

			// for getAnimations()
			struct info
			{
					bool transition = false;
					std::string name; // animation-name, or the transition's property
					// ms of document::animation_time(), NaN until the first update
					double start = std::numeric_limits<double>::quiet_NaN();
					double duration = 0; // ms
					double delay = 0;    // ms
					double iterations = 1;
					int direction = 0; // css_animation::direction_t
					int fill = 0;      // css_animation::fill_mode_t
					bool paused = false;
					bool finished = false;
			};

			void describe(std::vector<info>& out, double now) const;
			// the values a running transition goes between; false if they can't be given as text
			bool transition_ends(const std::string& name, std::string& from, std::string& to) const;

			bool empty() const
			{
				return m_transitions.empty() && m_animations.empty() && m_custom_transitions.empty() && m_custom_base.empty() &&
				       m_written_transitions.empty();
			}

		private:
			static css_length* length_field(css_properties& css, int prop);
			static const css_length* length_field(const css_properties& css, int prop);
			static int size_slot(int prop);
			static void get_value(const css_properties& css, int prop, anim_value& out);
			static bool set_value(css_properties& css, int prop, const anim_value& value);
			// value is another one than it has, with no currentcolor left to look up
			static bool set_known_value(css_properties& css, int prop, const anim_value& value);
			static size border_box_size(const html_tag* el);
			static bool keyframe_length(const html_tag* el, const style& st, int prop, anim_value& out);
			bool keyframe_value(const html_tag* el, const style& st, int prop, anim_value& out) const;
			void add_keyframe(const html_tag* el, animation_state& anim, const keyframe& frame, document* doc) const;
			void compute_tracks(html_tag* el, animation_state& anim) const;
			void transitions_changed(const css_properties& css, const anim_value* new_base, const css_properties* old_css, double now);
			void animations_changed(html_tag* el, bool displayed, double now);
			static bool custom_base(const html_tag* el, string_id name, css_token_vector& out);
			void custom_transitions_changed(html_tag* el, double now);
			void apply_custom(html_tag* el, double now);
			template<class Call>
			void each_transition(const Call& call);
			void written_animations(html_tag* el, double now, document_container* container, std::map<string_id, std::string>& props) const;
			void run_written_transitions(html_tag* el, double now, document_container* container, std::map<string_id, std::string>& props);
			void apply_written(html_tag* el, double now);

		public:
			// Transitionable properties css_properties doesn't hold, as written. old: the element's declarations at its
			// previous restyle (null: it had no transition then), whose values are the "from" of the names a transition
			// covers now.
			void written_transitions_changed(html_tag* el, const props_map* old, double now);

		private:
			bool animation_progress(const animation_state& anim, double now, double& progress) const;
			// current: the color shown now, for keyframes with currentcolor
			bool animation_value(const animation_state& anim, int prop, double now, size box, const anim_value& underlying,
			                     const web_color& current, anim_value& out) const;
			// the element's color with its animations and transitions
			web_color shown_color(double now, size box) const;
	};

	// lets a pseudo-element recreated by a restyle continue its animations and start transitions
	struct pseudo_carry
	{
			element_animations_ptr animations;   // null if none ran
			std::shared_ptr<css_properties> css; // as displayed; transitions start from it
			std::shared_ptr<props_map> written;  // m_written_props
			bool style_read = false;
	};
} // namespace yurba::html

#endif // YURBA_HTML_ELEMENT_ANIMATIONS_H
