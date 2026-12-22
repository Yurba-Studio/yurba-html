#include "html.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>

// The power of ten the first digit that is not 0 stands at, about: only its sign matters, for numbers out of range.
static long long decimal_exponent(const char* p, const char* end)
{
	long long place = 0;
	bool fraction = false;
	bool found = false;

	for(; p != end && *p != 'e' && *p != 'E'; p++)
	{
		if(*p == '.')
		{
			fraction = true;
			continue;
		}

		found = found || *p != '0';
		if(found && !fraction) place++;
		if(!found && fraction) place--;
	}

	if(p == end) return place;

	p++;
	const bool negative = *p == '-';
	if(*p == '-' || *p == '+') p++;

	long long exponent = 0;
	for(; p != end; p++)
		exponent = std::min(exponent * 10 + (*p - '0'), 1000000000000LL);

	return negative ? place - exponent : place + exponent;
}

// strtod for CSS and HTML numbers: leading whitespace, a sign, digits with an optional fraction and exponent. No
// "inf", "nan" or hex, which those numbers never have. std::from_chars does the conversion: correctly rounded, and
// the same whatever C locale the host has set.
double yurba::html::t_strtod(const char* string, char** endPtr)
{
	const char* p = string;
	while(isspace((unsigned char) *p))
		p++;

	bool negative = *p == '-';
	if(*p == '-' || *p == '+') p++;

	const char* q = p;
	while(isdigit((unsigned char) *q))
		q++;

	size_t whole = q - p;

	if(*q == '.') q++;

	const char* frac = q;
	while(isdigit((unsigned char) *q))
		q++;

	if(whole == 0 && q == frac)
	{
		// no digits: nothing read
		if(endPtr) *endPtr = (char*) string;
		return 0;
	}

	if(*q == 'e' || *q == 'E')
	{
		const char* e = q + 1;
		if(*e == '+' || *e == '-') e++;

		if(isdigit((unsigned char) *e))
		{
			while(isdigit((unsigned char) *e))
				e++;
			q = e;
		}
	}

	double value = 0;
	auto res = std::from_chars(p, q, value, std::chars_format::general);

	// from_chars leaves the value alone when it is out of range
	if(res.ec == std::errc::result_out_of_range) value = decimal_exponent(p, q) < 0 ? 0.0 : HUGE_VAL;

	if(endPtr) *endPtr = (char*) q;
	return negative ? -value : value;
}
