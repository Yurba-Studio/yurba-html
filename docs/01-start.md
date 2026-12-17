# Getting started

## A whole program

A container with a fixed-width font that draws nothing but prints each text run with its place. The page is laid
out at 400 CSS px, so the paragraph wraps.

```cpp
#include <yurba/html.h>
#include <cstdio>
#include <cstring>
using namespace yurba-html;

class print_container : public document_container
{
public:
    // fonts: one 16 px font, every character 8 px wide
    uint_ptr create_font(const font_description&, const document*, font_metrics* fm) override
    {
        if(fm)
        {
            *fm = {};
            fm->font_size = 16; fm->height = 20; fm->ascent = 16; fm->descent = 4;
            fm->x_height = 8; fm->ch_width = 8;
        }
        return 1;
    }
    void delete_font(uint_ptr) override {}
    pixel_t text_width(const char* text, uint_ptr) override { return 8.0f * std::strlen(text); }
    pixel_t pt_to_px(float pt) const override { return pt * 96 / 72; }
    pixel_t get_default_font_size() const override { return 16; }
    const char* get_default_font_name() const override { return "monospace"; }
    void transform_text(std::string&, text_transform) override {}

    // drawing: only text is printed
    void draw_text(uint_ptr, const char* text, uint_ptr, web_color, const position& pos) override
    {
        std::printf("%6.1f %6.1f  %s\n", float(pos.x), float(pos.y), text);
    }
    void draw_solid_fill(uint_ptr, const background_layer&, const web_color&) override {}
    void draw_linear_gradient(uint_ptr, const background_layer&, const background_layer::linear_gradient&) override {}
    void draw_radial_gradient(uint_ptr, const background_layer&, const background_layer::radial_gradient&) override {}
    void draw_conic_gradient(uint_ptr, const background_layer&, const background_layer::conic_gradient&) override {}
    void draw_borders(uint_ptr, const borders&, const position&, bool) override {}
    void draw_list_marker(uint_ptr, const list_marker&) override {}
    void draw_image(uint_ptr, const background_layer&, const std::string&, const std::string&) override {}
    void set_clip(const position&, const border_radiuses&) override {}
    void del_clip() override {}

    // images and style sheets: none loaded
    void load_image(const char*, const char*, bool) override {}
    void get_image_size(const char*, const char*, size& sz) override { sz = {}; }
    void import_css(std::string&, const std::string&, std::string&) override {}

    // the view
    void get_viewport(position& viewport) const override { viewport = position(0, 0, 400, 300); }
    void get_media_features(media_features& m) const override
    {
        m = {};
        m.type = media_type_screen;
        m.width = m.device_width = 400;
        m.height = m.device_height = 300;
        m.color = 8;
        m.resolution = 96;
    }
    void get_language(std::string& language, std::string& culture) const override
    {
        language = "en";
        culture = "US";
    }

    // the document and the user
    element::ptr create_element(const char*, const string_map&, const std::shared_ptr<document>&) override
    {
        return nullptr;   // the engine's own element for every tag
    }
    void set_caption(const char*) override {}
    void set_base_url(const char*) override {}
    void link(const std::shared_ptr<document>&, const element::ptr&) override {}
    void on_anchor_click(const char*, const element::ptr&) override {}
    void on_mouse_event(const element::ptr&, mouse_event) override {}
    void set_cursor(const char*) override {}
};

int main()
{
    print_container container;
    auto doc = document::createFromString(
        "<h1>Hello</h1><p>A paragraph long enough to wrap at four hundred pixels.</p>", &container);
    doc->render(400);
    position clip(0, 0, 400, 300);
    doc->draw(0, 0, 0, &clip);
}
```

## What it does

- `document::createFromString(html, container)` parses the HTML with the user-agent style sheet and applies the
  styles. `document::parse` and `finalize()` do the same in two steps, so a script layer can run in between.
- `render(400)` lays the page out at 400 CSS px.
- `draw(hdc, x, y, clip)` walks the boxes in painting order and calls the container for every fill, border, gradient,
  image and text run. `hdc` is a handle the container gives meaning to; here it is 0.
- The container answers everything the engine asks of the platform. The methods above are the ones every container
  must have; layers, filters, canvas, media, clipboard, forms and focus callbacks have defaults.

Next: [Building](02-building.md), then the [API](03-api.md).
