#ifndef YURBA_HTML_CSS_BORDER_IMAGE_H
#define YURBA_HTML_CSS_BORDER_IMAGE_H

#include "css_length.h"
#include "css_tokenizer.h"
#include "gradient.h"
#include "types.h"
#include <string>

namespace yurba::html
{
    class document_container;

    struct css_border_image
    {
        enum repeat_t
        {
            r_stretch,
            r_repeat,
            r_round,
            r_space,
        };

        image       source;
        std::string baseurl;
        // top right bottom left; a plain number is in image pixels
        css_length  slice[4];
        bool        fill = false;
        // width and outset: a plain number multiplies the border width; auto width means the slice size
        css_length  width[4];
        css_length  outset[4];
        int         repeat[2] = {r_stretch, r_stretch}; // horizontal, vertical

        css_border_image();
        bool is_set() const { return !source.is_empty(); }
    };

    // empty tokens mean the initial value
    bool parse_border_image_source(const css_token_vector& tokens, image& out, document_container* container);
    bool parse_border_image_slice(const css_token_vector& tokens, css_length out[4], bool& fill);
    bool parse_border_image_width(const css_token_vector& tokens, css_length out[4]);
    bool parse_border_image_outset(const css_token_vector& tokens, css_length out[4]);
    bool parse_border_image_repeat(const css_token_vector& tokens, int out[2]);
    // parts: source, slice, width, outset, repeat
    bool split_border_image(const css_token_vector& tokens, css_token_vector parts[5], document_container* container);

    // false if nothing was drawn (image not loaded yet); the caller then draws normal borders
    bool draw_border_image(uint_ptr hdc, const css_border_image& bi, const position& border_box, const margins& borders,
                           int image_rendering, document_container* container);
    position border_image_area(const css_border_image& bi, const position& border_box, const margins& borders);
} // namespace yurba::html

#endif // YURBA_HTML_CSS_BORDER_IMAGE_H
