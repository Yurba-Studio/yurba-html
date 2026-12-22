#include "font_decoder.h"
#include <woff2/decode.h>
#include <woff2/output.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <algorithm>
#include <zlib.h>

namespace yurba::html
{
	namespace
	{
		uint32_t read_u32(const std::string& s, size_t pos)
		{
			const auto* p = reinterpret_cast<const unsigned char*>(s.data()) + pos;
			return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
		}

		uint16_t read_u16(const std::string& s, size_t pos)
		{
			const auto* p = reinterpret_cast<const unsigned char*>(s.data()) + pos;
			return uint16_t((p[0] << 8) | p[1]);
		}

		void write_u32(std::string& s, size_t pos, uint32_t v)
		{
			s[pos] = char(v >> 24);
			s[pos + 1] = char(v >> 16);
			s[pos + 2] = char(v >> 8);
			s[pos + 3] = char(v);
		}

		void write_u16(std::string& s, size_t pos, uint16_t v)
		{
			s[pos] = char(v >> 8);
			s[pos + 1] = char(v);
		}

		bool is_sfnt(uint32_t tag)
		{
			return tag == 0x00010000 || tag == 0x4F54544F /* OTTO */ || tag == 0x74727565 /* true */;
		}

		bool decode_woff(const std::string& data, std::string& sfnt)
		{
			const size_t header_size = 44;
			if(data.size() < header_size) return false;

			uint32_t flavor = read_u32(data, 4);
			uint16_t num_tables = read_u16(data, 12);
			if(num_tables == 0 || data.size() < header_size + num_tables * 20u) return false;

			uint16_t search_range = 1;
			uint16_t entry_selector = 0;
			while(search_range * 2 <= num_tables)
			{
				search_range *= 2;
				entry_selector++;
			}
			search_range *= 16;

			size_t offset = 12 + num_tables * 16u;
			sfnt.assign(offset, '\0');

			write_u32(sfnt, 0, flavor);
			write_u16(sfnt, 4, num_tables);
			write_u16(sfnt, 6, search_range);
			write_u16(sfnt, 8, entry_selector);
			write_u16(sfnt, 10, uint16_t(num_tables * 16 - search_range));

			// overlapping ranges would let one small compressed block expand many times
			const size_t max_total = 64 * 1024 * 1024;
			size_t total = 0;
			std::vector<std::pair<size_t, size_t>> ranges;

			for(uint16_t i = 0; i < num_tables; i++)
			{
				size_t entry = header_size + i * 20u;
				uint32_t src_offset = read_u32(data, entry + 4);
				uint32_t comp_length = read_u32(data, entry + 8);
				uint32_t orig_length = read_u32(data, entry + 12);

				// no sums: they wrap on 32-bit builds
				if(src_offset > data.size() || comp_length > data.size() - src_offset) return false;

				if(orig_length > max_total - total) return false;
				total += orig_length;

				if(comp_length) ranges.emplace_back(src_offset, size_t(src_offset) + comp_length);
			}

			std::sort(ranges.begin(), ranges.end());

			for(size_t i = 1; i < ranges.size(); i++)
			{
				if(ranges[i].first < ranges[i - 1].second) return false;
			}

			sfnt.reserve(offset + total + num_tables * 3u);

			for(uint16_t i = 0; i < num_tables; i++)
			{
				size_t entry = header_size + i * 20u;
				uint32_t tag = read_u32(data, entry);
				uint32_t src_offset = read_u32(data, entry + 4);
				uint32_t comp_length = read_u32(data, entry + 8);
				uint32_t orig_length = read_u32(data, entry + 12);
				uint32_t orig_checksum = read_u32(data, entry + 16);

				std::string table;
				if(comp_length < orig_length)
				{
					table.resize(orig_length);
					uLongf len = orig_length;

					if(uncompress((Bytef*) table.data(), &len, (const Bytef*) data.data() + src_offset, comp_length) != Z_OK ||
					   len != orig_length)
						return false;
				}
				else if(comp_length == orig_length)
				{
					table = data.substr(src_offset, orig_length);
				}
				else
				{
					return false;
				}

				size_t record = 12 + i * 16u;
				write_u32(sfnt, record, tag);
				write_u32(sfnt, record + 4, orig_checksum);
				write_u32(sfnt, record + 8, uint32_t(sfnt.size()));
				write_u32(sfnt, record + 12, orig_length);

				sfnt += table;
				sfnt.append((4 - sfnt.size() % 4) % 4, '\0');
			}

			return true;
		}

		bool decode_woff2(const std::string& data, std::string& sfnt)
		{
			auto* ptr = reinterpret_cast<const uint8_t*>(data.data());
			size_t size = woff2::ComputeWOFF2FinalSize(ptr, data.size());
			if(size == 0) return false;

			// totalSfntSize is only a hint; the buffer grows
			sfnt.assign(std::min(size, woff2::kDefaultMaxSize), '\0');

			woff2::WOFF2StringOut out(&sfnt);
			if(!woff2::ConvertWOFF2ToTTF(ptr, data.size(), &out)) return false;

			sfnt.resize(out.Size());
			return true;
		}
	} // namespace

	bool decode_web_font(const std::string& data, std::string& sfnt)
	{
		if(data.size() < 12) return false;

		uint32_t tag = read_u32(data, 0);

		// huge tables in a hostile font throw bad_alloc
		try
		{
			if(tag == 0x774F4632) // wOF2
			{
				return decode_woff2(data, sfnt);
			}
			if(tag == 0x774F4646) // wOFF
			{
				return decode_woff(data, sfnt);
			}
		}
		catch(...)
		{
			sfnt.clear();
			return false;
		}

		if(is_sfnt(tag))
		{
			sfnt = data;
			return true;
		}

		return false;
	}
} // namespace yurba::html
