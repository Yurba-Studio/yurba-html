#ifndef YURBA_HTML_DISPLAY_LIST_H
#define YURBA_HTML_DISPLAY_LIST_H

#include "document_container.h"
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace yurba::html
{
    class document;

    // Drawing calls for replay on any container or thread. Font handles belong to the document's container, so the
    // document must outlive any replay. A list with a canvas, a video or a frame can only be written (write()): replayable()
    // is false then.
    class display_list
    {
      public:
        void   replay(document_container* container, uint_ptr hdc) const;
        bool   replayable() const { return m_replayable; }
        bool   empty() const { return m_commands.empty(); }
        size_t size() const { return m_commands.size(); }

        // Bytes of a list for another process or thread (display_list_wire.cpp). What isn't plain data goes through
        // the writer: font handles become the writer's ids, image URLs may be rewritten into URLs the reader's
        // container resolves, inline SVG pictures become ids.
        struct wire_writer
        {
            virtual ~wire_writer() = default;
            virtual uint64_t font_id(uint_ptr font) = 0;
            // the text's glyphs in a form of the writer's own; false: the text goes with its font's id
            virtual bool     text(uint_ptr /*font*/, const std::string& /*text*/, std::string& /*glyphs*/) { return false; }
            // width, height: the CSS px the whole image is drawn at, 0 if not known;
            // repeated: as a pattern, else drawn once
            virtual void     image(std::string& /*url*/, std::string& /*base_url*/, double /*width*/, double /*height*/, bool /*repeated*/) {}
            // a border image's part: src is in the px of the image that is sent
            virtual void     slice(std::string& url, std::string& base_url, position& /*src*/, const position& /*dst*/)
            {
                image(url, base_url, 0, 0, false);
            }
            // 0: the picture can't be sent, nor the list
            virtual uint64_t svg(const std::shared_ptr<svg_picture>& picture, const background_layer& layer) = 0;
            // a canvas the drawing side knows (its pixels went there); 0: left out
            virtual uint64_t canvas_id(uint_ptr /*canvas*/) { return 0; }
            // the same for a video, whose frames went there; pos is where it is drawn
            virtual uint64_t media_id(media_player* /*player*/, const position& /*pos*/) { return 0; }
            // the commands up to the matching leave_frame() are a frame document's, drawn by this container
            virtual void     enter_frame(document_container* /*frame*/) {}
            virtual void     leave_frame() {}
        };
        struct wire_reader
        {
            virtual ~wire_reader() = default;
            // 0: unknown, the list is refused
            virtual uint_ptr font_handle(uint64_t id) = 0;
            // a font handle for the reader's container that draws these glyphs whatever text it gets; keep holds it
            // for the list's life. 0: malformed, the list is refused
            virtual uint_ptr text(const std::string& /*glyphs*/, std::shared_ptr<void>& /*keep*/) { return 0; }
            // a picture, or an image URL the container resolves instead; false: unknown, the list is refused
            virtual bool     svg(uint64_t id, std::shared_ptr<svg_picture>& picture, std::string& url) = 0;
            // the reader's container's canvas for a writer's id; 0: unknown, the command is left out
            virtual uint_ptr canvas_handle(uint64_t /*id*/) { return 0; }
            // the same for a video; keep holds the player for the list's life
            virtual media_player* media(uint64_t /*id*/, std::shared_ptr<void>& /*keep*/) { return nullptr; }
        };
        // false if the list isn't replayable (unless partial: frames, canvases and media are then left out) or the
        // writer refused part of it; out is then unchanged
        bool        write(std::string& out, wire_writer& writer, bool partial = false) const;
        // false if the bytes are malformed (they are checked, never trusted)
        static bool read(const char* data, size_t size, display_list& out, wire_reader& reader);

        struct text_cmd
        {
            std::string text;
            uint_ptr    font = 0;
            web_color   color;
            position    pos;
            // 0: the glyphs are filled; else the width of the line along their outlines (draw_text_stroke)
            pixel_t     stroke = 0;
        };
        struct marker_cmd
        {
            list_marker marker;
            std::string baseurl;
        };
        struct image_cmd
        {
            background_layer layer;
            std::string      url, base_url;
        };
        struct svg_cmd
        {
            background_layer             layer;
            std::shared_ptr<svg_picture> picture;
        };
        struct slice_cmd
        {
            std::string url, base_url;
            position    src, dst, clip;
            int         image_rendering = 0;
        };
        struct solid_cmd
        {
            background_layer layer;
            web_color        color;
        };
        struct linear_cmd
        {
            background_layer                  layer;
            background_layer::linear_gradient gradient;
        };
        struct radial_cmd
        {
            background_layer                  layer;
            background_layer::radial_gradient gradient;
        };
        struct conic_cmd
        {
            background_layer                 layer;
            background_layer::conic_gradient gradient;
        };
        struct borders_cmd
        {
            html::borders borders;
            position          pos;
            bool              root = false;
        };
        struct shadow_cmd
        {
            box_shadow      shadow;
            position        box;
            border_radiuses radius;
        };
        struct clip_cmd
        {
            position        pos;
            border_radiuses radius;
        };
        struct clip_shape_cmd
        {
            clip_shape shape;
        };
        struct del_clip_cmd
        {
        };
        struct push_layer_cmd
        {
            float            opacity = 1;
            bool             has_transform = false;
            transform_matrix transform;
            bool             masked = false;
            bool             has_bounds = false;
            position         bounds;
            int              blend_mode = 0;
        };
        struct begin_mask_cmd
        {
        };
        struct mask_composite_cmd
        {
            int op = 0;
        };
        struct pop_layer_cmd
        {
        };
        struct push_filter_cmd
        {
            css_filter  filter;
            position    bounds;
            const void* key     = nullptr;
            uint64_t    version = 0;
        };
        struct pop_filter_cmd
        {
        };
        struct backdrop_cmd
        {
            css_filter       filter;
            background_layer layer;
        };
        // content runs up to the matching end_cached_layer_cmd; the replaying container may cache it
        struct cached_layer_cmd
        {
            const void*      key     = nullptr;
            uint64_t         version = 0;
            position         bounds;
            float            opacity       = 1;
            bool             has_transform = false;
            transform_matrix transform;
        };
        struct end_cached_layer_cmd
        {
        };
        // A <canvas>. The list stays unreplayable (the canvas's bitmap is on the page thread's device), but write() takes
        // it to a drawing side that has the canvas (wire_writer::canvas_id).
        struct canvas_cmd
        {
            uint_ptr canvas = 0;
            position pos;
        };
        // a <video>'s frame; the list is unreplayable as with a canvas (nothing holds the player)
        struct media_cmd
        {
            media_player* player = nullptr;
            position      pos;
        };
        // a frame document's drawing, clipped to the frame's box; write() puts its commands in line
        struct frame_cmd
        {
            std::shared_ptr<display_list> list;
            position                      box;
            document_container*           frame = nullptr;
        };
        using command = std::variant<text_cmd, marker_cmd, image_cmd, svg_cmd, slice_cmd, solid_cmd, linear_cmd, radial_cmd,
                                     conic_cmd, borders_cmd, shadow_cmd, clip_cmd, clip_shape_cmd, del_clip_cmd,
                                     push_layer_cmd, begin_mask_cmd, mask_composite_cmd, pop_layer_cmd,
                                     push_filter_cmd, pop_filter_cmd, backdrop_cmd, cached_layer_cmd,
                                     end_cached_layer_cmd, canvas_cmd, media_cmd, frame_cmd>;
        const std::vector<command>& commands() const { return m_commands; }

      private:
        friend class display_list_recorder;
        size_t      written_size() const;
        bool        write_commands(std::string& out, wire_writer& writer) const;
        std::vector<command> m_commands;
        bool                 m_replayable = true;
        std::vector<std::shared_ptr<void>> m_keep; // what read() made for the commands (wire_reader::text)
    };
} // namespace yurba::html

#endif // YURBA_HTML_DISPLAY_LIST_H
