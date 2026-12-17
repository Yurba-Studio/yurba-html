// json_test: yurba/html/json.h: parsing, escapes, numbers as JavaScript writes them (also under a comma-decimal
// C locale), and the writer. Prints each failure and exits with the number of failures.
#include <yurba/html/json.h>
#include <clocale>
#include <cstdio>

using namespace yurba::html;

static int failures = 0;

static void check(bool ok, const char* what)
{
    if(!ok)
    {
        printf("FAIL %s\n", what);
        failures++;
    }
}

static std::string num(double d)
{
    json::writer w;
    w.value(d);
    return w.take();
}

int main()
{
    for(const char* locale : {"C", "de-DE"})
    {
        setlocale(LC_ALL, locale);
        check(num(0.5) == "0.5" && num(-0.25) == "-0.25", "plain decimals");
        check(num(0.1 + 0.2) == "0.30000000000000004", "shortest round trip");
        check(num(100) == "100" && num(1e16) == "10000000000000000" && num(-3) == "-3", "integers");
        check(num(1e21) == "1e+21" && num(1.5e300) == "1.5e+300", "large exponents");
        check(num(1e-7) == "1e-7" && num(1.25e-10) == "1.25e-10" && num(0.000001) == "0.000001", "small numbers");
        check(num(NAN) == "null" && num(INFINITY) == "null", "non-finite");
        check(json::parse("2.5").num() == 2.5 && json::parse("-1e3").num() == -1000, "parse numbers");
    }
    setlocale(LC_ALL, "C");

    json::value v = json::parse(R"({"a":[1,"x",true,null],"s":"\u00e9\ud83d\ude00\n","o":{"k":2}})");
    check(v.is_object() && v["a"].items.size() == 4, "parse object and array");
    check(v["a"][1].str() == "x" && v["a"][2].flag() && v["a"][3].is_null(), "array items");
    check(v["s"].str() == "\xc3\xa9\xf0\x9f\x98\x80\n", "escapes and surrogate pairs");
    check(v["o"]["k"].integer() == 2 && v["missing"].is_null() && !v.has("missing") && v.has("o"), "lookups");
    check(v["a"].str("def") == "def" && v["o"].num(7) == 7, "defaults for other types");
    check(json::parse(R"("\ud800x")").str() == "\xef\xbf\xbdx", "lone surrogate");
    check(json::parse(R"("\ud800\u0041")").str() == "\xef\xbf\xbd" "A", "high surrogate before a plain escape");
    check(json::parse("[1,").is_null() && json::parse("{\"a\" 1}").is_null() && json::parse("\"\\u12\"").is_null(), "errors give null");
    check(json::stringify(v) == R"({"a":[1,"x",true,null],"s":"é😀\n","o":{"k":2}})", "stringify round trip");

    check(json::quote("a\x01\"\\") == "\"a\\u0001\\\"\\\\\"", "quote escapes");
    check(json::quote("\xff") == "\"\xef\xbf\xbd\"", "quote invalid UTF-8");

    std::string out = "x=";
    {
        json::writer w(out);
        w.begin_object().prop("id", 1).kv("name", "n").key("list").begin_array().value("a").num(2.5).boolean(false).end_array();
        w.obj("ice").kv("big", (unsigned long long) 1 << 60).key("none").null().end_object().end_object();
    }
    check(out == R"(x={"id":1,"name":"n","list":["a",2.5,false],"ice":{"big":1152921504606846976,"none":null}})", "writer");
    printf("%s\n", failures ? "json_test: failed" : "json_test: all passed");
    return failures;
}
