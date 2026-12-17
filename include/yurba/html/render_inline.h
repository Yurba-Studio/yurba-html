#ifndef YURBA_HTML_RENDER_INLINE_H
#define YURBA_HTML_RENDER_INLINE_H

#include "render_item.h"
#include "types.h"

namespace yurba::html
{
    class render_item_inline : public render_item
    {
      public:
        explicit render_item_inline(std::shared_ptr<element> src_el) :
            render_item(std::move(src_el))
        {
        }

        bool for_inline_boxes([[maybe_unused]] const std::function<bool(const position& box, bool first, bool last)>&
                                  process) const override
        {
            const position::vector& boxes = bx().m_inline_boxes;
            for(auto box = boxes.begin(); box != boxes.end(); ++box)
            {
                if(!process(*box, box == boxes.begin(), box == boxes.end() - 1))
                {
                    break;
                }
            }
            return true;
        }

        void set_inline_boxes(position::vector& boxes) override
        {
            if(!boxes.empty() || !bx().m_inline_boxes.empty()) bxw().m_inline_boxes = boxes;
            invalidate_ink();
        }
        void add_inline_box(const position& box) override
        {
            bxw().m_inline_boxes.emplace_back(box);
            invalidate_ink();
        };
        int inline_box_count() const override
        {
            return static_cast<int>(bx().m_inline_boxes.size());
        }
        void shift_inline_box(int index, pixel_t shift) override
        {
            if(index >= 0 && index < inline_box_count()) bxw().m_inline_boxes[index].y += shift;
            invalidate_ink();
        }
        void clear_inline_boxes() override
        {
            if(!bx().m_inline_boxes.empty()) bxw().m_inline_boxes.clear();
            invalidate_ink();
        }
        pixel_t get_first_baseline() override
        {
            return src_el()->css().get_font_metrics().height - src_el()->css().get_font_metrics().base_line() + extra_above();
        }
        pixel_t get_last_baseline() override
        {
            return src_el()->css().get_font_metrics().height - src_el()->css().get_font_metrics().base_line() + extra_above();
        }
        // a text item's room above the primary font's ascent for fallback fonts (render_text)
        virtual pixel_t extra_above() const { return 0_px; }

        std::shared_ptr<render_item> clone() override
        {
            return new_render<render_item_inline>(src_el());
        }
        void y_shift(pixel_t shift) override
        {
            if(css().get_display() == display_inline_text)
            {
                render_item::y_shift(shift);
            }
            if(!bx().m_inline_boxes.empty())
            {
                for(auto& box : bxw().m_inline_boxes)
                {
                    box.y += shift;
                }
            }
        }
        bool is_point_inside(pixel_t x, pixel_t y) const override
        {
            for(auto& box : bx().m_inline_boxes)
            {
                if(box.is_point_inside(x, y))
                {
                    return true;
                }
            }
            return false;
        }
    };

    // A word or a space. A word with break opportunities inside is laid out as several fragments.
    // A word, a space or a part of a word that was a render_text of its own while its line was laid out; a line
    // holds one render_text for its run of them (render_item_inline_context::join_text).
    struct text_line_piece
    {
        // its bytes in the element's displayed text: the piece's or the word part's
        uint32_t begin = 0;
        uint32_t end   = 0;
        // its box: x as in m_pos, from the line item's m_pos.x when they were joined; the line item's y and height
        float    x     = 0;
        float    width = 0;
        // m_piece_width; < 0: not measured
        float    measured = -1;
        // a word part: its word starts this many bytes before begin and ends this many after end
        uint16_t word_back  = 0;
        uint16_t word_ahead = 0;
        uint8_t  kind = 0; // render_text::piece_kind
        bool     part = false;
        // a collapsed space
        bool     skip = false;
        // it had a line box entry: all shown pieces, and a collapsed space the line keeps at its end
        bool     lbi = false;
    };

    class render_text : public render_item_inline
    {
      public:
        enum fragment_flags
        {
            frag_none       = 0,
            frag_glue       = 1, // no break before it unless the word doesn't fit on a line
            frag_hyphen     = 2, // a hyphen is drawn if the line ends after it
            frag_show_hyphen = 4,
            frag_hyphen_outside = 8, // shown past the text's box (the block's last line)
        };
        // what a piece is
        enum piece_kind : uint8_t
        {
            piece_word,
            piece_space,
            piece_tab,
            piece_newline,
        };
        // The fields are ordered by size: with the make_shared block the item fits a 256-byte heap block (a long
        // article has one per word and per space; el_text.cpp checks the size).
        // [begin, end) in the element's transformed text
        size_t  m_frag_begin = 0;
        size_t  m_frag_end   = std::string::npos;
        // The part of the displayed text this item covers; npos: the whole element. Fragments are parts of a piece.
        size_t     m_piece_begin = 0;
        size_t     m_piece_end   = std::string::npos;
        uint_ptr   m_piece_font  = 0;
        // another line width cuts the word again
        pixel_t m_split_width = 0;
        size    m_frag_size;
        pixel_t m_hyphen_width = 0;
        // with the fragments glued to it; 0 if no glue follows
        pixel_t m_glued_width = 0;
        // the piece's width; 0: not measured yet
        pixel_t m_piece_width = 0_px;
        // line-height: normal with fallback fonts in the text: room above the primary ascent (el_text::used_extent)
        pixel_t m_extra_above = 0_px;
        uint8_t m_frag_flags = frag_none; // fragment_flags
        bool    m_overflow_split = false;
        piece_kind m_piece = piece_word;
        // allocated in the scratch heap (render_text::new_piece)
        bool    m_scratch = false;

        // A piece of a text with more than one: joining its line frees it (render_item_inline_context::join_text).
        // In the scratch heap its pages empty and go back to the system; among the items that stay they stayed taken.
        static std::shared_ptr<render_text> new_piece(std::shared_ptr<element> src_el);

        explicit render_text(std::shared_ptr<element> src_el) :
            render_item_inline(std::move(src_el))
        {
            m_text_leaf = true;
        }

        bool         has_piece() const { return m_piece_end != std::string::npos; }
        render_text* as_text() override { return this; }
        pixel_t      extra_above() const override { return m_extra_above; }

        // the fragments glued after this one; few items have any
        using glue_list = std::vector<std::weak_ptr<render_text>>;
        const glue_list& glue_next() const
        {
            static const glue_list none;
            return m_extra ? m_extra->glue : none;
        }
        void add_glue(const std::shared_ptr<render_text>& frag)
        {
            if(!m_extra) m_extra = std::make_unique<extra_part>();
            m_extra->glue.push_back(frag);
        }
        void clear_glue()
        {
            if(m_extra && m_extra->pieces.empty()) m_extra.reset();
            else if(m_extra) m_extra->glue.clear();
        }

        // a line's run of pieces joined into this item, in order; nullptr for a piece
        const std::vector<text_line_piece>* line_pieces() const
        {
            return m_extra && !m_extra->pieces.empty() ? &m_extra->pieces : nullptr;
        }
        // where a line piece is now, in the coordinates of m_pos
        position line_piece_pos(const text_line_piece& p) const
        {
            return position(pixel_t(p.x) + (m_pos.x - m_extra->base_x), m_pos.y, pixel_t(p.width), m_pos.height);
        }
        // m_pos.x when the pieces were joined
        pixel_t line_base_x() const { return m_extra ? m_extra->base_x : m_pos.x; }
        void set_line_pieces(std::vector<text_line_piece>&& pieces)
        {
            if(!m_extra) m_extra = std::make_unique<extra_part>();
            m_extra->pieces = std::move(pieces);
            m_extra->base_x = m_pos.x;
        }

      private:
        struct extra_part
        {
            glue_list                    glue;
            std::vector<text_line_piece> pieces;
            // m_pos.x when the pieces were joined: an item moved since moves them along
            pixel_t                      base_x = 0_px;
        };
        std::unique_ptr<extra_part> m_extra;

      public:

        bool         is_fragment() const { return m_frag_end != std::string::npos; }
        render_text* text_fragment() override { return is_fragment() ? this : nullptr; }
        std::shared_ptr<render_item> clone() override
        {
            auto ret            = new_render<render_text>(src_el());
            ret->m_piece_begin  = m_piece_begin;
            ret->m_piece_end    = m_piece_end;
            ret->m_piece        = m_piece;
            ret->m_frag_begin   = m_frag_begin;
            ret->m_frag_end     = m_frag_end;
            ret->m_frag_flags   = m_frag_flags;
            ret->m_frag_size    = m_frag_size;
            ret->m_hyphen_width = m_hyphen_width;
            ret->m_glued_width  = m_glued_width;
            if(auto* pieces = line_pieces())
            {
                ret->m_piece_font = m_piece_font;
                ret->m_pos        = m_pos;
                ret->set_line_pieces(std::vector<text_line_piece>(*pieces));
                ret->m_extra->base_x = m_extra->base_x;
            }
            return ret;
        }

        bool for_inline_boxes([[maybe_unused]] const std::function<bool(const position& box, bool first, bool last)>&
                                  process) const override
        {
            return false;
        }
    };
} // namespace yurba::html

#endif // YURBA_HTML_RENDER_INLINE_H
