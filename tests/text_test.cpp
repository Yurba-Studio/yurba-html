#include <yurba/html/html.h>
#include <yurba/html/encodings.h>
#include <yurba/html/sfnt.h>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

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

static std::string be(uint32_t value, int bytes)
{
	std::string s;
	for(int i = bytes - 1; i >= 0; i--)
		s += static_cast<char>((value >> (i * 8)) & 0xFF);

	return s;
}

static std::string be16(uint32_t value)
{
	return be(value, 2);
}

static std::string be32(uint32_t value)
{
	return be(value, 4);
}

using font_table = std::pair<const char*, std::string>;

static std::string font_file(const std::vector<font_table>& tables)
{
	std::string head = be32(0x00010000) + be16(static_cast<uint32_t>(tables.size())) + be16(0) + be16(0) + be16(0);
	std::string data;
	const size_t start = head.size() + tables.size() * 16;

	for(const auto& [tag, bytes] : tables)
	{
		head +=
			std::string(tag, 4) + be32(0) + be32(static_cast<uint32_t>(start + data.size())) + be32(static_cast<uint32_t>(bytes.size()));
		data += bytes;
	}

	return head + data;
}

static std::string table_of(const std::string& font, const std::string& tag)
{
	auto number = [&](size_t at, int bytes)
	{
		uint32_t v = 0;
		for(int i = 0; i < bytes; i++)
			v = v << 8 | static_cast<unsigned char>(font[at + i]);

		return v;
	};

	const uint32_t count = number(4, 2);
	for(uint32_t i = 0; i < count; i++)
	{
		const size_t rec = 12 + i * 16;
		if(font.compare(rec, 4, tag) == 0) return font.substr(number(rec + 8, 4), number(rec + 12, 4));
	}

	return "";
}

// one glyph and one axis, wght from 0 to 1; variations: the glyph's data in gvar
static std::string variable_font(const std::string& glyph, const std::string& variations)
{
	const std::string axis = "wght" + be32(0) + be32(0) + be32(0x00010000) + be32(0);
	const std::string fvar = be32(0x00010000) + be16(16) + be16(2) + be16(1) + be16(20) + be32(0) + axis;

	// the shared tuple, the peak at 1, comes after the two offsets
	const std::string gvar = be32(0x00010000) + be16(1) + be16(1) + be32(28) + be16(1) + be16(1) + be32(30) + be32(0) +
	                         be32(static_cast<uint32_t>(variations.size())) + be16(0x4000) + variations;

	return font_file({{"head", std::string(50, '\0') + be16(1) + be16(0)},
	                  {"hhea", std::string(34, '\0') + be16(1)},
	                  {"hmtx", be16(100) + be16(0)},
	                  {"maxp", be32(0x00010000) + be16(1)},
	                  {"loca", be32(0) + be32(static_cast<uint32_t>(glyph.size()))},
	                  {"glyf", glyph},
	                  {"fvar", fvar},
	                  {"gvar", gvar}});
}

static bool make_bold(std::string& font)
{
	return sfnt::instantiate(font, {{sfnt::make_tag("wght"), 1.0f}});
}

static void test_strtod()
{
	const std::string zeros(400, '0');
	const std::string nines(400, '9');

	check(t_strtod("1.5e2") == 150 && t_strtod("-.5") == -0.5, "strtod: ordinary numbers");
	check(t_strtod(("0." + zeros + "1").c_str()) == 0, "strtod: a tiny number without an exponent");
	check(t_strtod((nines + "e-5").c_str()) == HUGE_VAL, "strtod: a huge number with a negative exponent");
	check(t_strtod("1e999") == HUGE_VAL && t_strtod("-1e999") == -HUGE_VAL, "strtod: too large");
	check(t_strtod("1e-999") == 0, "strtod: too small");
	check(t_strtod(("0." + zeros + "1e401").c_str()) == 1, "strtod: the exponent makes up for the zeros");
}

static void test_meta_charset()
{
	auto sniffed = [](const char* page)
	{
		estring str(page);
		encoding_sniffing_algorithm(str);
		return str.encoding;
	};

	check(sniffed("<meta charset=windows-1251><p>") == encoding::windows_1251, "charset without quotes");
	check(sniffed("<meta charset=\"windows-1251\"><p>") == encoding::windows_1251, "charset in quotes");
}

static void test_sfnt()
{
	// a triangle whose third point moves right by 20: the second one lies halfway and moves by 10
	const std::string triangle = be16(1) + be16(0) + be16(0) + be16(100) + be16(100) + be16(2) + be16(0) + std::string("\x01\x01\x01", 3) +
	                             be16(0) + be16(50) + be16(50) + be16(0) + be16(100) + be16(static_cast<uint32_t>(-100));
	const std::string moves = be16(1) + be16(8) + be16(8) + be16(0x2000) + std::string("\x02\x01\x00\x02\x01\x00\x14\x81", 8);

	std::string font = variable_font(triangle, moves);
	check(make_bold(font), "sfnt: an instance");
	check(table_of(font, "glyf").substr(17, 6) == be16(0) + be16(60) + be16(60), "sfnt: the points between moved ones");

	// 60000 points in 500 bytes, moved by 4095 tuples that share their deltas
	std::string many = be16(1) + std::string(8, '\0') + be16(59999) + be16(0);
	for(int i = 0; i < 235; i++)
		many += "\x39\xFF";

	std::string tuples = be16(4095) + be16(4 + 4095 * 4);
	for(int i = 0; i < 4095; i++)
		tuples += be32(0);

	tuples += std::string(2000, '\xBF');

	font = variable_font(many, tuples);

	check(!make_bold(font), "sfnt: too much work");

	// tables over the same bytes
	const int count = 1000;
	std::string shared = be32(0x00010000) + be16(count) + be16(0) + be16(0) + be16(0);
	for(int i = 0; i < count; i++)
		shared += be32(0x41410000 + i) + be32(0) + be32(0) + be32(12 + count * 16);

	check(!sfnt::set_family_name(shared, L"x"), "sfnt: many tables over the same bytes");
}

int main()
{
	test_strtod();
	test_meta_charset();
	test_sfnt();

	printf("%s\n", failures ? "text_test: failed" : "text_test: all passed");
	return failures;
}
