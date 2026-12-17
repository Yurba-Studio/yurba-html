#ifndef YURBA_HTML_SVG_PICTURE_H
#define YURBA_HTML_SVG_PICTURE_H

#include <memory>
#include <mutex>

namespace yurba::svg
{
    class Document;
}

namespace yurba::html
{
    // An inline <svg>, or one layer of it (see el_svg), as the SVG renderer's document, built from the page's
    // elements. It never changes once made: other elements or styles make another picture. Whoever uses the document
    // takes the lock, as the renderer lays out when first asked and pictures are drawn on other threads.
    struct svg_picture
    {
        std::shared_ptr<yurba::svg::Document> doc;
        // the document's size: that of the box, CSS px
        float                              width  = 0;
        float                              height = 0;
        // shared with what the container made from the document
        std::shared_ptr<std::mutex>        lock = std::make_shared<std::mutex>();
        // what the container made to draw it (an image of its own), under the lock
        std::shared_ptr<void>              drawing;
        // the same as pixels for another process to draw (device px at pixels_scale), under the lock
        std::shared_ptr<void>              pixels_drawing;
        double                             pixels_scale = 0;
    };
} // namespace yurba::html

#endif // YURBA_HTML_SVG_PICTURE_H
