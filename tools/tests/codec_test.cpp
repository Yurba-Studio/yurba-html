// codec_test: checks yurba/html/codec.h against RFC 4648 vectors and the edge cases its callers rely on.
// Prints each failure and exits with the number of failures.
#include <yurba/html/codec.h>
#include <cstdio>

using namespace yurba::html::codec;

static int failures = 0;

static void check(bool ok, const char* what)
{
    if(!ok)
    {
        printf("FAIL %s\n", what);
        failures++;
    }
}

int main()
{
    {
        std::string u;
        for(char32_t c : {U'A', U'\u00e9', U'\u20ac', U'\U0001F600', (char32_t) 0xD800, (char32_t) 0x110000}) append_utf8(u, c);
        check(u == "A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80\xef\xbf\xbd\xef\xbf\xbd", "append_utf8");
    }
    // RFC 4648 section 10
    const char* plain[]  = {"", "f", "fo", "foo", "foob", "fooba", "foobar"};
    const char* base64[] = {"", "Zg==", "Zm8=", "Zm9v", "Zm9vYg==", "Zm9vYmE=", "Zm9vYmFy"};
    const char* hex[]    = {"", "66", "666f", "666f6f", "666f6f62", "666f6f6261", "666f6f626172"};
    for(int i = 0; i < 7; i++)
    {
        check(base64_encode(plain[i]) == base64[i], "base64_encode RFC 4648");
        check(base64_decode(base64[i]) == plain[i], "base64_decode RFC 4648");
        check(to_hex(plain[i]) == hex[i], "to_hex RFC 4648");
    }
    check(base64_encode("\xfb\xff", true, false) == "-_8", "base64url without padding");
    check(base64_decode("-_8") == "\xfb\xff", "base64url decode");
    check(base64_decode("Zm9v\r\nYmFy") == "foobar", "base64 with line breaks");
    std::string out;
    check(!base64_decode("Zm9v!", out), "base64 bad character");
    check(!base64_decode("Zg=a", out), "base64 data after padding");
    check(!base64_decode("Zm9vY", out), "base64 one char left over");
    check(base64_decode(std::string("\0\1\2", 3)).empty(), "base64 binary input is invalid");
    check(base64_decode(base64_encode(std::string("\0a\0", 3))) == std::string("\0a\0", 3), "base64 keeps NULs");

    check(percent_decode("a%20b+c") == "a b+c", "percent_decode keeps +");
    check(percent_decode("a%20b+c", true) == "a b c", "percent_decode form");
    check(percent_decode("50%") == "50%" && percent_decode("%zz") == "%zz" && percent_decode("%4") == "%4", "percent_decode bad escapes");
    check(percent_decode("%41") == "A", "percent_decode at the end");
    check(percent_encode("a b/\xc3\xa9") == "a%20b%2F%C3%A9", "percent_encode");
    check(percent_encode("a b/c", "/") == "a%20b/c", "percent_encode keep");

    check(html_escape("<a href=\"x\">'&'</a>") == "&lt;a href=&quot;x&quot;&gt;&#39;&amp;&#39;&lt;/a&gt;", "html_escape");
    check(json_quote("a\"b\\c\n\x01") == "\"a\\\"b\\\\c\\n\\u0001\"", "json_quote");
    check(json_quote("</script>", true) == "\"\\u003c/script\\u003e\"", "json_quote script_safe");
    check(json_quote("\xe2\x80\xa8\xe2\x80\xa9") == "\"\\u2028\\u2029\"", "json_quote line separators");
    check(json_quote("\xc3\xa9") == "\"\xc3\xa9\"", "json_quote keeps UTF-8");

    check(utf8_to_utf16("a\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80") == u"a\u00e9\u20ac\U0001F600", "utf8_to_utf16");
    check(utf16_to_utf8(u"a\u00e9\u20ac\U0001F600") == "a\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80", "utf16_to_utf8");
    check(utf8_to_utf16(std::string("a\0b", 3)).size() == 3, "utf8_to_utf16 keeps NULs");
    check(utf8_to_utf16("\xff\xc3") == u"\uFFFD\uFFFD", "utf8_to_utf16 invalid bytes");
    check(utf8_to_utf16("\xed\xa0\x80") == u"\uFFFD", "utf8_to_utf16 encoded surrogate");
    check(utf8_to_utf16("\xc0\xaf") == u"\uFFFD\uFFFD", "utf8_to_utf16 overlong");
    check(utf16_to_utf8(std::u16string(1, (char16_t) 0xD800)) == "\xef\xbf\xbd", "utf16_to_utf8 lone surrogate");
    check(wide_to_utf8(utf8_to_wide("\xd0\xbf\xd1\x80\xd0\xb8")) == "\xd0\xbf\xd1\x80\xd0\xb8", "wide round trip");

    check(ascii_lower("AbC-\xc3\x89") == "abc-\xc3\x89", "ascii_lower");
    check(iequals("Content-Type", "content-type") && !iequals("a", "ab"), "iequals");
    check(istarts_with("HTTP/1.1", "http/") && !istarts_with("ht", "http"), "istarts_with");
    check(trim(" \t a b \r\n") == "a b" && trim("  ").empty(), "trim");

    check(random_hex(16).size() == 32 && random_hex(16) != random_hex(16), "random_hex");
    check(filetime_to_unix_ms(116444736000000000ULL) == 0 && unix_ms_to_filetime(1000) == 116444736010000000ULL, "filetime");

    check(std::string_view(mime_of_extension("Page.HTML")) == "text/html" && std::string_view(mime_of_extension(".woff2")) == "font/woff2", "mime_of_extension");
    check(!mime_of_extension("noext") && !mime_of_extension("a.unknown"), "mime_of_extension unknown");
    check(std::string_view(extension_of_mime("Image/JPEG; q=1")) == "jpg" && std::string_view(extension_of_mime("application/x-zip-compressed")) == "zip", "extension_of_mime");
    check(!extension_of_mime("application/octet-stream"), "extension_of_mime unknown");

    check(accept_patterns("image/png, .PDF") == "*.png;*.pdf" && accept_patterns("audio/*").starts_with("*.mp3;") && accept_patterns("x/unknown,.a").empty() && accept_patterns("").empty(), "accept_patterns");

    printf("%s\n", failures ? "codec_test: failed" : "codec_test: all passed");
    return failures;
}
