#include "sfnt_internal.h"
#include <set>
#include <algorithm>
#include <tuple>

namespace yurba::html::sfnt
{
	namespace
	{
		uint32_t checksum(const std::string& data)
		{
			uint32_t sum = 0;
			size_t i = 0;
			for(; i + 4 <= data.size(); i += 4)
				sum += u32(data, i);

			if(i < data.size())
			{
				std::string tail = data.substr(i);
				tail.resize(4, '\0');
				sum += u32(tail, 0);
			}

			return sum;
		}

		std::string utf16be(const std::wstring& str)
		{
			std::string ret;
			for(wchar_t ch : str)
				put16(ret, uint16_t(ch));
			return ret;
		}

		const uint32_t tag_head = make_tag("head");
		const uint32_t tag_name = make_tag("name");

		bool read_table(const std::string& font, uint32_t wanted, std::string& out)
		{
			if(font.size() < 12) return false;

			uint16_t num_tables = u16(font, 4);
			if(font.size() < 12 + num_tables * 16u) return false;

			for(uint16_t i = 0; i < num_tables; i++)
			{
				size_t rec = 12 + i * 16u;
				if(u32(font, rec) != wanted) continue;

				uint32_t offset = u32(font, rec + 8);
				uint32_t length = u32(font, rec + 12);
				if(offset > font.size() || length > font.size() - offset) return false;

				out.assign(font, offset, length);
				return true;
			}

			return false;
		}
	} // namespace

	bool read_tables(const std::string& font, uint32_t& version, tables_map& tables)
	{
		if(font.size() < 12) return false;

		version = u32(font, 0);
		if(version != 0x00010000 && version != 0x4F54544F && version != 0x74727565) return false;

		uint16_t num_tables = u16(font, 4);
		if(font.size() < 12 + num_tables * 16u) return false;

		// many tables over the same bytes would make gigabytes of copies from a small file
		size_t left = font.size() * 2;

		for(uint16_t i = 0; i < num_tables; i++)
		{
			size_t rec = 12 + i * 16u;
			uint32_t tag = u32(font, rec);
			uint32_t offset = u32(font, rec + 8);
			uint32_t length = u32(font, rec + 12);

			if(offset > font.size() || length > font.size() - offset) return false;
			if(tag == make_tag("DSIG")) continue; // the signature is invalid after any change

			if(length > left) return false;
			left -= length;

			tables[tag] = font.substr(offset, length);
		}

		return true;
	}

	std::string write_tables(uint32_t version, tables_map& tables)
	{
		// checkSumAdjustment is calculated over the whole font with this field set to 0
		auto head = tables.find(tag_head);
		if(head != tables.end() && head->second.size() >= 12) head->second.replace(8, 4, 4, '\0');

		uint16_t count = uint16_t(tables.size());
		uint16_t search_range = 1;
		uint16_t entry_selector = 0;
		while(search_range * 2 <= count)
		{
			search_range *= 2;
			entry_selector++;
		}
		search_range *= 16;

		std::string out;
		put32(out, version);
		put16(out, count);
		put16(out, search_range);
		put16(out, entry_selector);
		put16(out, uint16_t(count * 16 - search_range));

		size_t offset = 12 + count * 16u;
		for(const auto& t : tables)
		{
			put32(out, t.first);
			put32(out, checksum(t.second));
			put32(out, uint32_t(offset));
			put32(out, uint32_t(t.second.size()));
			offset += (t.second.size() + 3) & ~size_t(3);
		}

		out.reserve(offset);

		size_t head_offset = 0;
		for(const auto& t : tables)
		{
			if(t.first == tag_head) head_offset = out.size();

			out += t.second;
			out.append((4 - out.size() % 4) % 4, '\0');
		}

		if(head != tables.end() && head->second.size() >= 12)
		{
			std::string adj;
			put32(adj, 0xB1B0AFBA - checksum(out));
			out.replace(head_offset + 8, 4, adj);
		}

		return out;
	}
} // namespace yurba::html::sfnt

bool yurba::html::sfnt::set_family_name(std::string& font, const std::wstring& family)
{
	uint32_t version;
	tables_map tables;
	if(!read_tables(font, version, tables)) return false;

	// family, full and PostScript name records are replaced, the others kept
	struct name_record
	{
			uint16_t platform;
			uint16_t encoding;
			uint16_t language;
			uint16_t name_id;
			std::string str;
	};

	std::vector<name_record> records;
	std::set<uint16_t> encodings;

	auto old_name = tables.find(tag_name);
	if(old_name != tables.end() && old_name->second.size() >= 6)
	{
		const std::string& t = old_name->second;
		uint16_t count = u16(t, 2);
		uint16_t storage = u16(t, 4);

		for(uint16_t i = 0; i < count && 6 + (i + 1) * 12u <= t.size(); i++)
		{
			size_t r = 6 + i * 12u;
			name_record rec{u16(t, r), u16(t, r + 2), u16(t, r + 4), u16(t, r + 6), {}};

			size_t len = u16(t, r + 8);
			size_t off = size_t(storage) + u16(t, r + 10);

			if(rec.platform == 3) encodings.insert(rec.encoding);

			static const uint16_t replaced[] = {1, 2, 3, 4, 6, 16, 17, 21, 22};
			if(std::ranges::contains(replaced, rec.name_id)) continue;
			if(off + len > t.size()) continue;

			rec.str = t.substr(off, len);
			records.push_back(rec);
		}
	}

	if(encodings.empty()) encodings.insert(1);

	for(uint16_t enc : encodings)
	{
		for(uint16_t id : {1, 2, 3, 4, 6})
		{
			records.push_back({3, enc, 0x409, id, utf16be(id == 2 ? L"Regular" : family)});
		}
	}

	std::sort(
		records.begin(), records.end(), [](const name_record& a, const name_record& b)
		{ return std::tie(a.platform, a.encoding, a.language, a.name_id) < std::tie(b.platform, b.encoding, b.language, b.name_id); });

	std::string name;
	std::string strings;
	put16(name, 0);
	put16(name, uint16_t(records.size()));
	put16(name, uint16_t(6 + records.size() * 12));

	for(const auto& rec : records)
	{
		put16(name, rec.platform);
		put16(name, rec.encoding);
		put16(name, rec.language);
		put16(name, rec.name_id);
		put16(name, uint16_t(rec.str.size()));
		put16(name, uint16_t(strings.size()));
		strings += rec.str;
	}

	if(strings.size() > 0xFFFF) return false;

	tables[tag_name] = name + strings;

	font = write_tables(version, tables);
	return true;
}

std::vector<yurba::html::sfnt::axis> yurba::html::sfnt::get_axes(const std::string& font)
{
	std::vector<axis> axes;
	std::string t;
	if(!read_table(font, make_tag("fvar"), t)) return axes;

	size_t pos = u16(t, 4);
	uint16_t count = u16(t, 8);
	uint16_t axis_size = u16(t, 10);
	if(axis_size < 16) return axes;

	for(uint16_t i = 0; i < count && i < 64 && pos + 16 <= t.size(); i++, pos += axis_size)
	{
		axes.push_back({u32(t, pos), fixed(t, pos + 4), fixed(t, pos + 8), fixed(t, pos + 12)});
	}

	return axes;
}

bool yurba::html::sfnt::get_vertical_metrics(const std::string& font, vertical_metrics& metrics)
{
	tables_map tables;
	for(uint32_t tag : {tag_head, make_tag("hhea"), make_tag("OS/2")})
	{
		std::string t;
		if(read_table(font, tag, t)) tables[tag] = std::move(t);
	}

	auto head = tables.find(tag_head);
	auto hhea = tables.find(make_tag("hhea"));
	auto os2 = tables.find(make_tag("OS/2"));
	if(head == tables.end() || hhea == tables.end()) return false;

	float units = u16(head->second, 18);
	if(units <= 0) return false;

	if(os2 != tables.end() && os2->second.size() >= 74 && (u16(os2->second, 62) & 0x80))
	{
		metrics.ascent = i16(os2->second, 68) / units;
		metrics.descent = -i16(os2->second, 70) / units;
		metrics.line_gap = i16(os2->second, 72) / units;
	}
	else
	{
		metrics.ascent = i16(hhea->second, 4) / units;
		metrics.descent = -i16(hhea->second, 6) / units;
		metrics.line_gap = i16(hhea->second, 8) / units;
	}

	return metrics.ascent > 0;
}
