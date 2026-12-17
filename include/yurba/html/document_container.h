#ifndef YURBA_HTML_DOCUMENT_CONTAINER_H
#define YURBA_HTML_DOCUMENT_CONTAINER_H

#include "types.h"
#include "web_color.h"
#include "background.h"
#include "borders.h"
#include "element.h"
#include "font_description.h"
#include "css_filter.h"
#include "css_clip_path.h"
#include "media.h"
#include "svg_picture.h"
#include <memory>
#include <vector>
#include <functional>

namespace yurba::html
{
    struct list_marker
    {
        std::string     image;
        const char*     baseurl;
        list_style_type marker_type;
        web_color       color;
        position        pos;
        int             index;
        uint_ptr        font;
    };

    struct box_shadow
    {
        pixel_t   x      = 0;
        pixel_t   y      = 0;
        pixel_t   blur   = 0; // Gaussian blur with sigma = blur / 2
        pixel_t   spread = 0;
        web_color color;
        bool      inset = false;
    };

    enum mouse_event
    {
        mouse_event_enter,
        mouse_event_leave,
    };

    // Comments list each op's numbers in order; colors are CSS color strings in canvas_call::text.
    enum canvas_op_code
    {
        canvas_op_save,
        canvas_op_restore,
        canvas_op_set_transform,   // a b c d e f
        canvas_op_transform,       // a b c d e f
        canvas_op_begin_path,
        canvas_op_close_path,
        canvas_op_move_to,         // x y
        canvas_op_line_to,         // x y
        canvas_op_bezier_to,       // x1 y1 x2 y2 x y
        canvas_op_quadratic_to,    // x1 y1 x y
        canvas_op_arc,             // x y radius start end counterclockwise (0 or 1)
        canvas_op_rect,            // x y width height
        canvas_op_fill,            // [fill rule (1 = evenodd) [path (1 = second path, see canvas_op_path_data)]]
        canvas_op_stroke,          // [0 [path]]
        canvas_op_clip,            // [fill rule [path]]
        canvas_op_fill_rect,       // x y width height
        canvas_op_stroke_rect,     // x y width height
        canvas_op_clear_rect,      // x y width height
        canvas_op_fill_text,       // x y [max width]; text
        canvas_op_stroke_text,     // x y [max width]; text
        canvas_op_draw_image,      // dx dy | dx dy dw dh | sx sy sw sh dx dy dw dh; image URL in text
        canvas_op_draw_canvas,     // source canvas handle, then draw_image's numbers (count 3, 5 or 9)
        canvas_op_set_fill_color,  // color in text
        canvas_op_set_stroke_color,// color in text
        canvas_op_set_fill_gradient,   // gradient or pattern handle
        canvas_op_set_stroke_gradient, // gradient handle
        canvas_op_create_linear,   // handle x0 y0 x1 y1
        canvas_op_create_radial,   // handle x0 y0 r0 x1 y1 r1
        canvas_op_add_stop,        // handle offset; color in text
        canvas_op_release_gradient,// gradient or pattern handle
        canvas_op_set_line_width,  // width
        canvas_op_set_line_cap,    // 0 butt, 1 round, 2 square
        canvas_op_set_line_join,   // 0 miter, 1 round, 2 bevel
        canvas_op_set_miter_limit, // limit
        canvas_op_set_line_dash,   // dash lengths, in num or all of them in canvas_call::data
        canvas_op_set_global_alpha,// alpha
        canvas_op_set_composite,   // a canvas_composite value
        canvas_op_set_font,        // size (px) weight italic (0 or 1) [stretch caps, as in set_text_style]; family in text
        canvas_op_set_text_align,  // 0 start, 1 end, 2 left, 3 right, 4 center
        canvas_op_set_text_baseline, // 0 alphabetic, 1 top, 2 middle, 3 bottom, 4 hanging, 5 ideographic
        canvas_op_clear,           // reset(): clears the bitmap and resets state, clips and paths
        canvas_op_draw_media,      // <video> frame from canvas_call::media: its id, then draw_image's numbers
        canvas_op_set_shadow,      // blur offset_x offset_y; color in text
        canvas_op_set_filter,      // CSS filter list in text; "none" or empty disables it
        canvas_op_set_smoothing,   // for drawImage and patterns: enabled (0 or 1), quality (0 low, 1 medium, 2 high)
        canvas_op_set_line_dash_offset, // offset
        canvas_op_ellipse,         // x y rx ry rotation start end counterclockwise (0 or 1)
        // letter_spacing word_spacing (px), kerning, stretch (1..9), caps, rendering, direction (0 ltr, 1 rtl);
        // enum values in CSS keyword order; language in text
        canvas_op_set_text_style,
        canvas_op_create_conic,    // handle start_angle x y
        // handle repetition (0 repeat .. 3 no-repeat) [source canvas handle]; or the image URL in text
        canvas_op_create_pattern,
        canvas_op_set_pattern_transform, // handle a b c d e f
        // target (0 current path, 1 the Path2D for the next fill/stroke/clip/query); segments in canvas_call::data
        // as op code + numbers; set_transform there applies to the segments after it
        canvas_op_path_data,
        canvas_op_set_opaque,      // 1 = no alpha channel, cleared to black; getContext('2d', {alpha: false})
    };

    struct canvas_call
    {
        canvas_op_code      op    = canvas_op_save;
        double              num[9] = {}; // 9 for drawImage of a canvas: handle plus 8 numbers
        int                 count = 0;
        std::string         text;
        media_player*       media = nullptr; // canvas_op_draw_media
        std::vector<double> data;            // canvas_op_path_data
        const document*     doc = nullptr;   // for its @font-face fonts
    };

    // operands are passed as in canvas_call
    enum canvas_query_code
    {
        canvas_query_point_in_path,   // x y fill_rule path, see canvas_op_fill; answers 1 or 0
        canvas_query_point_in_stroke, // x y 0 path; answers 1 or 0
        // text -> TextMetrics fields in declaration order
        canvas_query_measure_text,
        // CSS color in text -> r g b a (0..255), or nothing if it isn't a color
        canvas_query_color,
    };

    enum canvas_composite
    {
        canvas_composite_source_over,
        canvas_composite_copy,
        canvas_composite_source_in,
        canvas_composite_source_out,
        canvas_composite_source_atop,
        canvas_composite_destination_over,
        canvas_composite_destination_in,
        canvas_composite_destination_out,
        canvas_composite_destination_atop,
        canvas_composite_xor,
        canvas_composite_lighter,
        canvas_composite_multiply,
        canvas_composite_screen,
        canvas_composite_overlay,
        canvas_composite_darken,
        canvas_composite_lighten,
        canvas_composite_color_dodge,
        canvas_composite_color_burn,
        canvas_composite_hard_light,
        canvas_composite_soft_light,
        canvas_composite_difference,
        canvas_composite_exclusion,
        canvas_composite_hue,
        canvas_composite_saturation,
        canvas_composite_color,
        canvas_composite_luminosity,
    };

    class display_list;
    class document_container
    {
      public:
        virtual html::uint_ptr create_font(const font_description& descr, const document* doc,
                                               html::font_metrics* fm)                                          = 0;
        virtual void               delete_font(html::uint_ptr hFont)                                            = 0;
        // 0 not requested, 1 downloading, 2 loaded, 3 failed, -1 unknown
        virtual int                web_font_state(const std::string& /*url*/) { return -1; }
        // a script fetched a web font file (FontFace.load): use these bytes instead of waiting for the own download
        virtual void               web_font_data(const std::string& /*url*/, const std::string& /*data*/) {}
        // 1 installed, 0 not, -1 unknown
        virtual int                font_installed(const std::string& /*family*/) { return -1; }
        virtual pixel_t            text_width(const char* text, html::uint_ptr hFont)                           = 0;
        // With line-height: normal a line makes room for every font the text uses (Blink): the largest ascent and
        // descent, each with its half of the font's line gap, over the fonts drawing the text, the primary one
        // included. False when that is the primary font's own (or the container can't tell).
        virtual bool               text_used_extent(const char* /*text*/, html::uint_ptr /*hFont*/, pixel_t& /*ascent*/,
                                                    pixel_t& /*descent*/) { return false; }
        virtual void               draw_text(html::uint_ptr hdc, const char* text, html::uint_ptr hFont,
                                             html::web_color color, const html::position& pos)              = 0;
        // -webkit-text-stroke: a line of the given width along the outlines of the glyphs draw_text() fills at pos.
        // A container that cannot draw outlines leaves the text filled only.
        // A style sheet of the document had lost its rules and was applied again (document::repair_sheets); what
        // says which, and what the document did with its sheets before. The next render shows the page styled.
        virtual void               on_sheets_repaired(const std::string& /*what*/) {}
        virtual void               draw_text_stroke(html::uint_ptr /*hdc*/, const char* /*text*/, html::uint_ptr /*hFont*/,
                                                    html::web_color /*color*/, pixel_t /*width*/,
                                                    const html::position& /*pos*/) {}
        virtual pixel_t            pt_to_px(float pt) const                                                         = 0;
        virtual pixel_t            get_default_font_size() const                                                    = 0;
        virtual const char*        get_default_font_name() const                                                    = 0;
        virtual void               draw_list_marker(html::uint_ptr hdc, const html::list_marker& marker)    = 0;
        virtual void               load_image(const char* src, const char* baseurl, bool redraw_on_ready)           = 0;
        // an inline <svg> no longer uses this data: URL it passed to load_image
        virtual void               release_image(const std::string& /*url*/) {}
        virtual void               get_image_size(const char* src, const char* baseurl, html::size& sz)         = 0;
        // The image has a ratio and no size of its own (an SVG with only a viewBox): get_image_size gives a size
        // of that ratio, and a background of automatic size is fitted into its area instead.
        virtual bool               image_has_ratio_only(const char* /*src*/, const char* /*baseurl*/) { return false; }
        virtual void draw_image(html::uint_ptr hdc, const background_layer& layer, const std::string& url,
                                const std::string& base_url)                                                        = 0;
        // src in image pixels
        // An inline <svg> drawn as a no-repeat image into layer.origin_box. A container that can't says so, and the
        // element is drawn as a data: URL image instead.
        virtual bool can_draw_svg() const { return false; }
        virtual void draw_svg(html::uint_ptr /*hdc*/, const std::shared_ptr<svg_picture>& /*picture*/,
                              const background_layer& /*layer*/)
        {
        }
        virtual void draw_image_slice(html::uint_ptr hdc, const std::string& url, const std::string& base_url,
                                      const position& src, const position& dst, const position& clip,
                                      int image_rendering)
        {
            size sz;
            get_image_size(url.c_str(), base_url.c_str(), sz);
            if(sz.width <= 0_px || sz.height <= 0_px || src.width <= 0_px || src.height <= 0_px) return;
            float            kx = (float) dst.width / (float) src.width, ky = (float) dst.height / (float) src.height;
            background_layer layer;
            layer.image_rendering = image_rendering;
            layer.repeat          = background_repeat_no_repeat;
            layer.origin_box      = position(dst.x - src.x * kx, dst.y - src.y * ky, sz.width * kx, sz.height * ky);
            layer.clip_box        = clip.intersect(dst);
            layer.border_box      = layer.clip_box;
            draw_image(hdc, layer, url, base_url);
        }
        virtual void draw_solid_fill(html::uint_ptr hdc, const background_layer& layer, const web_color& color) = 0;
        // false while the view showing the document is not focused: the selection is painted grey then
        virtual bool view_active() const { return true; }
        virtual void draw_linear_gradient(html::uint_ptr hdc, const background_layer& layer,
                                          const background_layer::linear_gradient& gradient)                        = 0;
        virtual void draw_radial_gradient(html::uint_ptr hdc, const background_layer& layer,
                                          const background_layer::radial_gradient& gradient)                        = 0;
        virtual void draw_conic_gradient(html::uint_ptr hdc, const background_layer& layer,
                                         const background_layer::conic_gradient& gradient)                          = 0;
        virtual void draw_borders(html::uint_ptr hdc, const html::borders& borders,
                                  const html::position& draw_pos, bool root)                                    = 0;

        virtual void set_caption(const char* caption)                                                       = 0;
        virtual void set_base_url(const char* base_url)                                                     = 0;
        virtual void link(const std::shared_ptr<html::document>& doc, const html::element::ptr& el) = 0;
        virtual void on_anchor_click(const char* url, const html::element::ptr& el)                     = 0;
        virtual bool on_element_click(const html::element::ptr& /*el*/)
        {
            return false;
        }
        virtual void on_mouse_event(const html::element::ptr& el, html::mouse_event event)        = 0;
        // type: "input", "change" or "selectionchange" (the field's caret or selection moved)
        virtual void on_control_event(const html::element::ptr& /*el*/, const char* /*type*/) {}
        // before the user edits a text field: true cancels (beforeinput, and textInput for typed text). data is the
        // text an insertion adds, null for a deletion or a line break
        virtual bool on_control_before_input(const html::element::ptr& /*el*/, const char* /*input_type*/,
                                             const std::string* /*data*/)
        {
            return false;
        }
        // the user starts a text selection at node (selectstart): true cancels, and no selection starts
        virtual bool on_select_start(const html::element::ptr& /*node*/) { return false; }
        // The focus leaves old_el for next (may be null): nothing has it at this point, and a script may give it to
        // something else from here, which next then does not get. on_focus_changed() follows if none did.
        virtual void on_focus_leaving(const html::element::ptr& /*old_el*/, const html::element::ptr& /*next*/) {}
        // The focus goes to a frame: owner's (an <iframe> of this document), or this document's own frame (null). The
        // element that has it in the frame that had it loses it first. Called as an element is about to get the focus,
        // and for an <iframe> again between losing and getting it.
        virtual void on_focus_frame(const html::element::ptr& /*owner*/) {}
        // either may be null
        virtual void on_focus_changed(const html::element::ptr& /*old_el*/, const html::element::ptr& /*new_el*/) {}
        // the focused element can no longer have the focus (disabled, hidden, made inert): run a task soon that calls
        // document::take_focus_check() and drops the focus if the element still cannot have it (focus fixup). Called
        // while styles are applied, maybe inside a script's layout query: only schedule here.
        virtual void on_focus_unfocusable() {}
        // true cancels
        virtual bool on_form_submit(const html::element::ptr& /*form*/, const html::element::ptr& /*submitter*/)
        {
            return false;
        }
        // action is relative to the document; submitter may be null, its formtarget wins over the form's target
        virtual void navigate_form(const char* /*action*/, const char* /*method*/, const char* /*content_type*/,
                                   const std::string& /*body*/, const html::element::ptr& /*form*/,
                                   const html::element::ptr& /*submitter*/) {}
        // report the choice with document::select_option()
        virtual void show_select_popup(const html::element::ptr& /*select*/) {}
        virtual std::string get_clipboard_text() { return {}; }
        virtual void        set_clipboard_text(const std::string& /*text*/) {}
        virtual std::string get_clipboard_html() { return {}; }
        virtual void        set_clipboard_data(const std::string& text, const std::string& /*html*/) { set_clipboard_text(text); }
        virtual void set_cursor(const char* cursor)                                                       = 0;
        virtual void transform_text(std::string& text, html::text_transform tt)                       = 0;
        virtual void import_css(std::string& text, const std::string& url, std::string& baseurl)          = 0;
        // Non-blocking load of a <link> sheet in a live document (script-inserted or new href). Return true to load
        // url (resolved like import_css) yourself, then call done on the document's thread with the text ("" on
        // failure) and final URL and fire the link's load or error event. false falls back to import_css.
        virtual bool import_css_async(const element::ptr& /*link*/, const std::string& /*url*/,
                                      std::function<void(std::string text, std::string baseurl)> /*done*/)
        {
            return false;
        }
        // CSP check; nonce may be null. false ignores the sheet.
        virtual bool        allow_inline_style(const char* /*nonce*/, const std::string& /*text*/) { return true; }
        virtual void set_clip(const html::position& pos, const html::border_radiuses& bdr_radius) = 0;
        // set inside the element's layer, so the layer's transform applies; ends with del_clip()
        virtual void set_clip_shape(const clip_shape& shape)
        {
            set_clip(shape.kind == clip_shape::k_rect ? shape.rect : position(-1e6f, -1e6f, 2e6f, 2e6f),
                     shape.kind == clip_shape::k_rect ? shape.radius : border_radiuses());
        }
        virtual void del_clip()                                                                           = 0;
        virtual void get_viewport(html::position& viewport) const                                     = 0;
        virtual html::element::ptr create_element(const char* tag_name, const html::string_map& attributes,
                                                      const std::shared_ptr<html::document>& doc)     = 0;

        virtual void        get_media_features(html::media_features& media) const       = 0;
        virtual double device_pixel_ratio()
        {
            return 1;
        }
        virtual void        get_language(std::string& language, std::string& culture) const = 0;
        virtual std::string resolve_color(const std::string& /*color*/) const
        {
            return {};
        }
        virtual void split_text(const char* text, const std::function<void(const char*)>& on_word,
                                const std::function<void(const char*)>& on_space);
        // the same split as split_text, as byte offsets
        static void text_pieces(const std::string& text, const std::function<void(size_t, size_t, bool)>& on_piece);

        // Calls nest. A clip set before push_layer() keeps its coordinates. If masked, begin_mask() follows the
        // content and pop_layer() composites it by the mask's alpha. bounds: drawing coordinates, may be null.
        virtual void push_layer(html::uint_ptr /*hdc*/, float /*opacity*/, const transform_matrix* /*transform*/,
                                bool /*masked*/, const position* /*bounds*/ = nullptr, int /*blend_mode*/ = 0)
        {
        }
        virtual void begin_mask(html::uint_ptr /*hdc*/) {}
        // for the next mask layer; layers are drawn bottom first
        virtual void set_mask_composite(html::uint_ptr /*hdc*/, int /*op*/) {}
        virtual void pop_layer(html::uint_ptr /*hdc*/) {}
        // Replaces push_layer/pop_layer for an animated transform or opacity. version changes when the content would
        // paint differently; bounds exclude the transform. layer_cache_record ends with end_cached_layer().
        virtual layer_cache begin_cached_layer(html::uint_ptr /*hdc*/, const void* /*key*/, uint64_t /*version*/,
                                               const position& /*bounds*/, float /*opacity*/,
                                               const transform_matrix* /*transform*/)
        {
            return layer_cache_none;
        }
        virtual void end_cached_layer(html::uint_ptr /*hdc*/) {}
        // the container owns frame documents
        virtual void draw_frame(html::uint_ptr /*hdc*/, const std::shared_ptr<element>& /*el*/,
                                const position& /*content_box*/, const position* /*clip*/)
        {
        }
        // What draw_frame would draw, recorded, and the frame document's own container (whose images and canvases the
        // list names). The list isn't clipped to the box.
        virtual std::shared_ptr<display_list> record_frame(const std::shared_ptr<element>& /*el*/, const position& /*content_box*/,
                                                           const position* /*clip*/, document_container*& /*frame*/)
        {
            return nullptr;
        }
        // Returns the context to draw the content into; pop_filter() gets both. Filter lengths are px. draw says what
        // comes before pop_filter(): the clip area plus blur margin, all content, or nothing (cached result).
        virtual html::uint_ptr push_filter(html::uint_ptr hdc, const css_filter& /*filter*/,
                                               const position& /*bounds*/, const void* /*key*/,
                                               uint64_t /*version*/, filter_draw& draw)
        {
            draw = filter_draw_clip;
            return hdc;
        }
        virtual void pop_filter(html::uint_ptr /*hdc*/, html::uint_ptr /*filter_hdc*/) {}
        // filters what's already painted under the border box, honoring its radius
        virtual void draw_backdrop_filter(html::uint_ptr /*hdc*/, const css_filter& /*filter*/,
                                          const background_layer& /*layer*/)
        {
        }

        // canvas_create returns 0 if the container can't draw. Pixels are premultiplied BGRA in memory order.
        virtual uint_ptr canvas_create(int /*width*/, int /*height*/) { return 0; }
        virtual void     canvas_destroy(uint_ptr /*canvas*/) {}
        virtual void     canvas_op(uint_ptr /*canvas*/, const canvas_call& /*call*/) {}
        virtual bool     canvas_read(uint_ptr /*canvas*/, int /*x*/, int /*y*/, int /*width*/, int /*height*/,
                                     std::vector<unsigned char>& /*pixels*/)
        {
            return false;
        }
        virtual bool canvas_write(uint_ptr /*canvas*/, int /*x*/, int /*y*/, int /*width*/, int /*height*/,
                                  const unsigned char* /*pixels*/)
        {
            return false;
        }
        virtual double canvas_text_width(uint_ptr /*canvas*/, const std::string& /*text*/) { return 0; }
        // false if unsupported
        virtual bool canvas_query(uint_ptr /*canvas*/, canvas_query_code /*query*/, const canvas_call& /*call*/,
                                  std::vector<double>& /*out*/)
        {
            return false;
        }
        // type: "image/png" or "image/jpeg" (quality 0..1)
        virtual bool canvas_encode(uint_ptr /*canvas*/, const std::string& /*type*/, double /*quality*/, std::string& /*out*/) { return false; }
        // a new canvas holding the picture in data (any format the container decodes; type is the MIME type, may be
        // empty): 0 if it is not one, else its size in width and height
        virtual uint_ptr canvas_decode(const std::string& /*data*/, const std::string& /*type*/, int& /*width*/, int& /*height*/) { return 0; }
        virtual void draw_canvas(uint_ptr /*hdc*/, uint_ptr /*canvas*/, const position& /*pos*/) {}
        // the canvas again, blank, under the same id: whatever drew it lost its bitmap (a GPU process that died)
        // 0: all of them.
        virtual void canvas_renew(uint_ptr /*canvas*/) {}
        // A copy of the canvas as it is now, for canvas_take of a container on another thread, where the two are drawn in
        // one place (a GPU process). Null: not here, the caller passes the pixels.
        virtual std::shared_ptr<void> canvas_share(uint_ptr /*canvas*/, int /*width*/, int /*height*/) { return nullptr; }
        // the copy replaces the canvas's picture
        virtual bool canvas_take(uint_ptr /*canvas*/, const std::shared_ptr<void>& /*copy*/) { return false; }

        // nullptr if the container plays nothing
        virtual std::shared_ptr<media_player> media_create(std::shared_ptr<media_client> /*client*/, bool /*video*/)
        {
            return nullptr;
        }
        // canPlayType answer: "", "maybe" or "probably"
        virtual std::string media_can_play(const std::string& /*type*/, bool /*mse*/) { return ""; }
        virtual void draw_media(uint_ptr /*hdc*/, media_player* /*player*/, const position& /*pos*/) {}
        virtual std::vector<capture_device> capture_devices() { return {}; }
        // any thread, may be slow; error is a DOMException name
        virtual std::shared_ptr<capture_source> capture_open(const capture_request& /*request*/, std::string& error)
        {
            error = "NotFoundError";
            return nullptr;
        }
        virtual std::shared_ptr<media_player> media_create_stream(std::shared_ptr<media_client> /*client*/,
                                                                  std::shared_ptr<capture_source> /*video*/,
                                                                  std::shared_ptr<capture_source> /*audio*/)
        {
            return nullptr;
        }
        virtual std::shared_ptr<media_recorder> recorder_create(std::shared_ptr<capture_source> /*video*/,
                                                                std::shared_ptr<capture_source> /*audio*/,
                                                                const recorder_options& /*options*/,
                                                                std::shared_ptr<recorder_client> /*client*/)
        {
            return nullptr;
        }
        virtual bool recorder_supports(const std::string& /*mime_type*/) { return false; }
        virtual std::shared_ptr<speech_synth> speech_create(std::shared_ptr<speech_client> /*client*/) { return nullptr; }
        virtual std::unique_ptr<audio_device> audio_open() { return nullptr; }
        // any thread; channels at the file's sample rate
        virtual bool audio_decode(const std::string& /*bytes*/, double& /*rate*/, std::vector<std::vector<float>>& /*channels*/,
                                  std::string& error)
        {
            error = "not supported";
            return false;
        }

        // outer shadows get the border box and paint outside it; inset ones the padding box, inside
        virtual void draw_box_shadow(html::uint_ptr /*hdc*/, const box_shadow& /*shadow*/,
                                     const html::position& /*box*/, const border_radiuses& /*radius*/)
        {
        }

      protected:
        virtual ~document_container() = default;
    };
} // namespace yurba::html

#endif // YURBA_HTML_DOCUMENT_CONTAINER_H
