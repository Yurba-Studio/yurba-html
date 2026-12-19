// Reading and writing font tables, shared by the sfnt files.
#pragma once

#include "sfnt.h"
#include <map>

namespace yurba::html::sfnt
{
	using tables_map = std::map<uint32_t, std::string>;

	// out-of-range reads give 0; no pos + n sums, they wrap on 32-bit builds
	inline uint32_t u32(const std::string& s, size_t pos)
	{
		if(pos > s.size() || s.size() - pos < 4) return 0;
		const auto* p = reinterpret_cast<const unsigned char*>(s.data()) + pos;
		return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
	}

	inline uint16_t u16(const std::string& s, size_t pos)
	{
		if(pos > s.size() || s.size() - pos < 2) return 0;
		const auto* p = reinterpret_cast<const unsigned char*>(s.data()) + pos;
		return uint16_t((p[0] << 8) | p[1]);
	}

	inline int16_t i16(const std::string& s, size_t pos)
	{
		return int16_t(u16(s, pos));
	}

	inline uint8_t u8(const std::string& s, size_t pos)
	{
		return pos < s.size() ? uint8_t(s[pos]) : 0;
	}

	inline float f2dot14(const std::string& s, size_t pos)
	{
		return i16(s, pos) / 16384.0f;
	}

	inline float fixed(const std::string& s, size_t pos)
	{
		return int32_t(u32(s, pos)) / 65536.0f;
	}

	inline void put32(std::string& s, uint32_t v)
	{
		s += char(v >> 24);
		s += char(v >> 16);
		s += char(v >> 8);
		s += char(v);
	}

	inline void put16(std::string& s, uint16_t v)
	{
		s += char(v >> 8);
		s += char(v);
	}

	inline void set16(std::string& s, size_t pos, uint16_t v)
	{
		if(pos > s.size() || s.size() - pos < 2) return;
		s[pos] = char(v >> 8);
		s[pos + 1] = char(v);
	}

	bool read_tables(const std::string& font, uint32_t& version, tables_map& tables);
	std::string write_tables(uint32_t version, tables_map& tables);
} // namespace yurba::html::sfnt
