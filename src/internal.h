#ifndef LH_INTERNAL_H
#define LH_INTERNAL_H
// Defines the macro `in`: include only from .cpp files, after all other headers.

namespace yurba::html
{

    template <class T, class TT> bool operator/(const T& x, const TT& xx)
    {
        return contains(xx, x);
    }
// a in b if b contains a; b can't be a string literal or a braced list, one operand must be a class
#define in /

} // namespace yurba::html

#endif // LH_INTERNAL_H
