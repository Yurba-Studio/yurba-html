#ifndef YURBA_HTML_EL_SVG_H
#define YURBA_HTML_EL_SVG_H

#include "html_tag.h"
#include "document.h"
#include "render_image.h"
#include "svg_picture.h"
#include "types.h"
#include <memory>
#include <set>

namespace yurba::html
{
    // Where an SVG draws the HTML of a <foreignObject>
    struct svg_foreign_geometry
    {
        bool             shown  = false;
        pixel_t          width  = 0; // its box, in its own units
        pixel_t          height = 0;
        transform_matrix matrix;      // its coordinates to the SVG's content box
        float            opacity = 1; // of the SVG elements around it; its own is its CSS opacity
        float            blur    = 0; // standard deviation in px of the filters on it and around it
        // the clip-paths on it and around it: SVG path data, evenodd. Those inside the blur are in its coordinates,
        // those outside (on the element with the filter and around it) in those of the SVG's content box.
        std::vector<std::pair<std::string, bool>> clips;
        std::vector<std::pair<std::string, bool>> outer_clips;
    };

    // Inline <svg>. Its elements are kept for scripts and styles but never laid out: the SVG renderer (YurbaSVG) draws
    // them. Its document is built from the elements and their computed styles, with no markup in between, and the
    // container draws it (svg_picture). A container that can't draws a data:image/svg+xml image of the markup.
    // Elements referenced from other inline SVGs are copied into its <defs>.
    //
    // The content is drawn as pictures, bottom first. The HTML of a <foreignObject> is laid out as blocks by
    // render_item_svg and drawn between the picture of what comes before it and that of what comes after. A large
    // SVG that a script keeps changing (a background grid with dots that follow the mouse) is drawn as layers too:
    // the top-level children that change get a picture of their own, and the rest keeps its picture. See
    // layer_ranges() for when that is right.
    class el_svg : public html_tag
    {
        std::string           m_root_attrs; // minus those set from CSS
        std::string           m_content;
        std::set<std::string> m_ids;
        float                 m_viewbox_width  = 0;
        float                 m_viewbox_height = 0;

        // top-level children as serialized by update_source(): [begin, end) of m_content
        struct part
        {
            const element*        el = nullptr;
            size_t                begin = 0, end = 0;
            // its elements' indexes in the SVG's preorder, see number_svg() in el_svg.cpp
            size_t                first = 0, last = 0;
            bool                  definitions = false; // draws nothing itself: defs, gradients, style...
            std::set<std::string> ids;
            // how often the markup changed lately, and whether that makes it a child a script animates
            int                   score    = 0;
            bool                  changing = false;
        };
        std::vector<part> m_parts;
        // the foreignObjects by preorder index
        std::vector<std::pair<size_t, std::weak_ptr<element>>> m_foreign;
        size_t                                                 m_element_count = 0;

        // what is drawn, see the class comment; made when first asked for and again after a change
        struct slice;
        struct pictures;
        std::unique_ptr<pictures> m_pictures;
        bool                      m_pictures_stale = true;
        unsigned                  m_source_version = 0;
        pictures*                 get_pictures(pixel_t width, pixel_t height);
        std::shared_ptr<svg_picture> build_picture(size_t lo, size_t hi, pixel_t width, pixel_t height, const web_color& color,
                                                   const std::string& paint, slice& out);
        // the layers, bottom first: ranges of preorder indexes and what each is made of
        void layer_ranges(pixel_t width, pixel_t height, std::vector<std::pair<size_t, size_t>>& ranges,
                          std::vector<std::string>& keys) const;

        // the last built images, bottom layer first
        std::vector<std::string> m_urls;
        pixel_t     m_url_width  = 0;
        pixel_t     m_url_height = 0;
        web_color   m_url_color;
        std::string m_url_paint;
        uint64_t    m_url_definitions = 0;
        bool        m_url_stale       = true;
        bool        m_attributes_changed = false;

        // serializes the children again if their styles gave them another markup; true if it did
        bool refresh_source();

        const std::vector<std::string>& get_urls(pixel_t width, pixel_t height);
        // the document that is drawn: body_offset is where the body starts in it
        std::string build_xml(const std::string& body, pixel_t width, pixel_t height, const web_color& color,
                              const std::string& paint, size_t* body_offset = nullptr);
        std::string build_url(const std::string& body, pixel_t width, pixel_t height, const web_color& color,
                              const std::string& paint);
        void        layer_bodies(pixel_t width, pixel_t height, std::vector<std::string>& bodies) const;

      public:
        explicit el_svg(const document::ptr& doc);
        ~el_svg() override;

        void set_source(std::string root_attrs, std::string content, std::set<std::string> ids);
        // changes with each new source: what is drawn changed (render_item::filter_content_version)
        unsigned source_version() const { return m_source_version; }
        // the SVG children are kept for scripts but never laid out; this re-serializes them
        void update_source();
        // the foreignObjects by preorder index, bottom first
        const std::vector<std::pair<size_t, std::weak_ptr<element>>>& foreign_objects() const { return m_foreign; }
        // where the foreignObject with that index is drawn in a box of that size
        svg_foreign_geometry foreign_geometry(size_t index, pixel_t width, pixel_t height);
        void compute_styles(bool recursive = true) override;
        void descendant_styles_changed(const std::function<void(const position&)>& redraw_box) override;
        // restores the case the HTML parser lowercased (linearGradient, viewBox)
        static const char* svg_name(const std::string& lowercase_name);

        bool is_replaced() const override;
        void parse_attributes() override;
        // after a script changed attributes of the element in a document; refresh its styles afterwards
        void attributes_changed()
        {
            m_attributes_changed = true;
            parse_attributes();
            m_attributes_changed = false;
        }
        void draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                  const std::shared_ptr<render_item>& ri) override;
        void get_content_size(size& sz, pixel_t max_width) override;
        bool has_natural_ratio() override;
        // the shape under the point, or the SVG itself
        element::ptr content_at(pixel_t x, pixel_t y, pixel_t width, pixel_t height) override;

        // Where a descendant is drawn. paint_box is the box of what it draws and fill_box the same without the
        // stroke and the markers, both x, y, width, height in the element's own coordinates; matrix (a b c d e f)
        // takes those coordinates to CSS pixels from the corner of this SVG's content box. False if the SVG has no
        // box or the renderer does not know the element (it is in a foreignObject, or the markup is being changed).
        bool shape_geometry(const element::ptr& el, float paint_box[4], float fill_box[4], float matrix[6]);

        // What an element has for a painting property (fill, stroke, stop-color...), as the picture is drawn with:
        // a declaration of a style rule or of its style attribute, else its presentation attribute, else what
        // the elements above give it. Empty when nothing sets it.
        static std::string paint_value(const element::ptr& el, const char* name);

        std::string dump_get_name() override;

        std::shared_ptr<render_item> create_render_item(const std::shared_ptr<render_item>& parent_ri) override;

        // href="#id" and url(#id)
        static void collect_references(const std::string& xml, std::vector<std::string>& refs);
    };

    // The box of an inline <svg>. The HTML of its foreignObjects is laid out here as blocks, one for each, in their
    // own coordinates; el_svg::draw() draws them between its pictures with the SVG's transforms, clips and filters,
    // and el_svg::content_at() finds what is under the pointer in them. They are not children of this box.
    class render_item_svg : public render_item_image
    {
      public:
        struct foreign
        {
            size_t                       index = 0; // preorder in the SVG
            std::weak_ptr<element>       el;
            std::shared_ptr<render_item> ri;
            svg_foreign_geometry         geometry;
        };

        explicit render_item_svg(std::shared_ptr<element> src_el) :
            render_item_image(std::move(src_el))
        {
        }
        std::shared_ptr<render_item> clone() override { return new_render<render_item_svg>(src_el()); }

        const std::vector<foreign>& foreigns() const { return m_foreign; }
        // x, y: the content box's corner
        void         draw_foreign(uint_ptr hdc, size_t i, pixel_t x, pixel_t y);
        // x, y: from the content box's corner
        element::ptr foreign_at(size_t i, pixel_t x, pixel_t y);
        // fo's coordinates to the document's, without the CSS transforms around the SVG; false: not one of its shown ones
        bool         foreign_matrix(const element* fo, transform_matrix& out) const;

      protected:
        rendered_width _render(pixel_t x, pixel_t y, const containing_block_context& containing_block_size,
                               formatting_context* fmt_ctx, bool second_pass) override;

      private:
        std::vector<foreign> m_foreign;
        unsigned             m_foreign_pass = ~0u; // the layout pass the blocks were made in
        void                 layout_foreign();
    };
} // namespace yurba::html

#endif // YURBA_HTML_EL_SVG_H
