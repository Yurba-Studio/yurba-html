#pragma once
// Small helpers shared by the render_item*.cpp files.
#include "render_item.h"
#include "html_tag.h"
#include <algorithm>

inline void unite(yurba::html::position& a, const yurba::html::position& b)
{
    const yurba::html::pixel_t right  = std::max(a.right(), b.right());
    const yurba::html::pixel_t bottom = std::max(a.bottom(), b.bottom());
    a.x      = std::min(a.x, b.x);
    a.y      = std::min(a.y, b.y);
    a.width  = right - a.x;
    a.height = bottom - a.y;
}

// <body>'s overflow goes to the viewport when the root's is visible
inline bool is_sticky_scroller(const yurba::html::render_item& a)
{
    using namespace yurba::html;
    if(a.is_root() || a.css().get_overflow() <= overflow_visible) return false;
    if(a.src_el()->tag() == _body_)
    {
        auto root = a.parent();
        if(root && root->is_root() && root->css().get_overflow() <= overflow_visible) return false;
    }
    return true;
}
