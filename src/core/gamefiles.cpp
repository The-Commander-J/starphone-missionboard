#include "core/gamefiles.h"

#include "core/util.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <fstream>

#include <zlib.h>

namespace MB
{
	namespace
	{
		std::uint32_t U32(const std::uint8_t* p)
		{
			std::uint32_t v;
			std::memcpy(&v, p, 4);
			return v;
		}
		std::uint16_t U16(const std::uint8_t* p)
		{
			std::uint16_t v;
			std::memcpy(&v, p, 2);
			return v;
		}
		std::uint64_t U64(const std::uint8_t* p)
		{
			std::uint64_t v;
			std::memcpy(&v, p, 8);
			return v;
		}
		bool Is(const std::uint8_t* p, const char* a_tag) { return std::memcmp(p, a_tag, 4) == 0; }

		bool Inflate(const std::uint8_t* a_in, std::size_t a_n, std::size_t a_outSize, std::vector<std::uint8_t>& a_out)
		{
			a_out.resize(a_outSize);
			uLongf len = static_cast<uLongf>(a_outSize);
			if (::uncompress(a_out.data(), &len, a_in, static_cast<uLong>(a_n)) != Z_OK) return false;
			a_out.resize(len);
			return true;
		}

		bool ReadAt(std::ifstream& f, std::uint64_t a_pos, std::size_t a_n, std::vector<std::uint8_t>& a_out)
		{
			a_out.resize(a_n);
			f.clear();
			f.seekg(static_cast<std::streamoff>(a_pos));
			f.read(reinterpret_cast<char*>(a_out.data()), static_cast<std::streamsize>(a_n));
			return f.gcount() == static_cast<std::streamsize>(a_n);
		}

		// the subrecords of one record's data
		void QuestRecord(const std::uint8_t* d, std::size_t n, QuestTextIds& q)
		{
			int           stage = -1;
			std::uint8_t  stageFlags = 0;
			std::size_t   big = 0;
			std::size_t   pos = 0;
			while (pos + 6 <= n) {
				const std::uint8_t* tag = d + pos;
				std::size_t         size = U16(d + pos + 4);
				pos += 6;
				if (Is(tag, "XXXX")) {
					if (pos + 4 <= n) big = U32(d + pos);
					pos += size;
					continue;
				}
				if (big) size = big, big = 0;
				if (pos + size > n) break;
				const std::uint8_t* v = d + pos;
				if (Is(tag, "INDX") && size >= 3) stage = U16(v), stageFlags = v[2];
				else if (Is(tag, "CNAM") && size == 4 && stage >= 0 && (stageFlags & 0x40) && !q.readyLog) q.readyLog = U32(v), q.readyStage = stage;
				else if (Is(tag, "QMSU") && size == 4) q.summary = U32(v);
				else if (Is(tag, "QMDT") && size == 4) q.details.push_back({ U32(v), 0, 0 });
				else if (Is(tag, "QMDP") && size == 4 && !q.details.empty()) q.details.back()[1] = U32(v);
				else if (Is(tag, "QMDS") && size == 4 && !q.details.empty()) q.details.back()[2] = U32(v);
				pos += size;
			}
		}

		// one STDT record's fields
		void StarRecord(const std::uint8_t* d, std::size_t n, StarPos& s)
		{
			std::size_t pos = 0, big = 0;
			while (pos + 6 <= n) {
				const std::uint8_t* tag = d + pos;
				std::size_t         size = U16(d + pos + 4);
				pos += 6;
				if (Is(tag, "XXXX")) {
					if (pos + 4 <= n) big = U32(d + pos);
					pos += size;
					continue;
				}
				if (big) size = big, big = 0;
				if (pos + size > n) break;
				const std::uint8_t* v = d + pos;
				if (s.tags.size() < 120) s.tags += std::string(reinterpret_cast<const char*>(tag), 4) + std::format(":{} ", size);
				if (Is(tag, "EDID") && size > 0) s.edid.assign(reinterpret_cast<const char*>(v), strnlen(reinterpret_cast<const char*>(v), size));
				else if (Is(tag, "ANAM") && size > 0) s.name.assign(reinterpret_cast<const char*>(v), strnlen(reinterpret_cast<const char*>(v), size));
				else if (Is(tag, "BNAM") && size >= 12) std::memcpy(&s.x, v, 4), std::memcpy(&s.y, v + 4, 4), std::memcpy(&s.z, v + 8, 4);
				pos += size;
			}
		}

		void StarRecords(const std::uint8_t* d, std::size_t n, std::map<std::uint32_t, StarPos>& a_out)
		{
			std::size_t pos = 0;
			while (pos + 24 <= n) {
				const std::uint8_t* h = d + pos;
				const std::size_t   size = U32(h + 4);
				if (Is(h, "GRUP")) {
					if (size < 24 || pos + size > n) break;
					StarRecords(h + 24, size - 24, a_out);
					pos += size;
					continue;
				}
				const std::uint32_t flags = U32(h + 8), id = U32(h + 12);
				if (pos + 24 + size > n) break;
				if (Is(h, "STDT")) {
					const std::uint8_t*       data = h + 24;
					std::size_t               len = size;
					std::vector<std::uint8_t> plain;
					bool                      ok = true;
					if (flags & 0x00040000) {
						ok = size >= 4 && Inflate(data + 4, size - 4, U32(data), plain);
						data = plain.data(), len = plain.size();
					}
					if (ok) StarRecord(data, len, a_out[id & 0x00FFFFFF]);
				}
				pos += 24 + size;
			}
		}

		// records (and groups) in a block of a group
		void Records(const std::uint8_t* d, std::size_t n, const std::set<std::uint32_t>& a_ids, std::map<std::uint32_t, QuestTextIds>& a_out, int& a_bad)
		{
			std::size_t pos = 0;
			while (pos + 24 <= n) {
				const std::uint8_t* h = d + pos;
				if (Is(h, "GRUP")) {
					const std::size_t size = U32(h + 4);
					if (size < 24 || pos + size > n) break;
					Records(h + 24, size - 24, a_ids, a_out, a_bad);
					pos += size;
					continue;
				}
				const std::size_t   size = U32(h + 4);
				const std::uint32_t flags = U32(h + 8), id = U32(h + 12);
				if (pos + 24 + size > n) break;
				if (Is(h, "QUST") && a_ids.count(id & 0x00FFFFFF)) {
					const std::uint8_t*       data = h + 24;
					std::size_t               len = size;
					std::vector<std::uint8_t> plain;
					if (flags & 0x00040000) {
						if (size < 4 || !Inflate(data + 4, size - 4, U32(data), plain)) {
							++a_bad;
							pos += 24 + size;
							continue;
						}
						data = plain.data(), len = plain.size();
					}
					QuestRecord(data, len, a_out[id & 0x00FFFFFF]);
				}
				pos += 24 + size;
			}
		}

		// a string table: count, data size, (id, offset) * count, data; .strings: C strings, the others: length first
		void ParseTable(const std::vector<std::uint8_t>& b, bool a_lengths, std::map<std::uint32_t, std::string>& a_out)
		{
			if (b.size() < 8) return;
			const std::uint32_t count = U32(b.data()), dataSize = U32(b.data() + 4);
			const std::size_t   dir = 8, data = 8 + std::size_t(count) * 8;
			if (data + dataSize > b.size()) return;
			for (std::uint32_t i = 0; i < count; ++i) {
				const std::uint32_t id = U32(&b[dir + i * 8]), off = U32(&b[dir + i * 8 + 4]);
				std::size_t         p = data + off;
				if (p >= b.size()) continue;
				if (a_lengths) {
					if (p + 4 > b.size()) continue;
					const std::uint32_t len = U32(&b[p]);
					p += 4;
					if (p + len > b.size() || len == 0) continue;
					a_out[id] = std::string(reinterpret_cast<const char*>(&b[p]), len - 1);
				} else {
					const auto* s = reinterpret_cast<const char*>(&b[p]);
					a_out[id] = std::string(s, strnlen(s, b.size() - p));
				}
			}
		}
	}

	bool ReadQuestTexts(const std::string& a_esm, const std::set<std::uint32_t>& a_ids, std::map<std::uint32_t, QuestTextIds>& a_out, std::string& a_log)
	{
		std::ifstream f(PathFromUtf8(a_esm), std::ios::binary);
		if (!f) {
			a_log += std::format("{}: cannot open\n", a_esm);
			return false;
		}
		f.seekg(0, std::ios::end);
		const std::uint64_t       end = static_cast<std::uint64_t>(f.tellg());
		std::vector<std::uint8_t> h;
		if (!ReadAt(f, 0, 24, h) || !Is(h.data(), "TES4")) {
			a_log += std::format("{}: no TES4 header\n", a_esm);
			return false;
		}
		const bool    localized = (U32(h.data() + 8) & 0x80) != 0;
		std::uint64_t pos = 24 + U32(h.data() + 4);
		int           groups = 0, bad = 0;
		while (pos + 24 <= end) {
			if (!ReadAt(f, pos, 24, h)) break;
			if (!Is(h.data(), "GRUP")) {
				a_log += std::format("{}: no group at {:X}\n", a_esm, pos);
				break;
			}
			const std::uint64_t size = U32(h.data() + 4);
			if (size < 24) break;
			++groups;
			if (Is(h.data() + 8, "QUST")) {
				std::vector<std::uint8_t> g;
				if (!ReadAt(f, pos + 24, std::size_t(size - 24), g)) break;
				Records(g.data(), g.size(), a_ids, a_out, bad);
				a_log += std::format("{}: localized {}, QUST group {} KB, {} of {} quests found, {} not unpacked\n", a_esm, int(localized), size / 1024,
					a_out.size(), a_ids.size(), bad);
				return true;
			}
			pos += size;
		}
		a_log += std::format("{}: no QUST group in {} groups\n", a_esm, groups);
		return false;
	}

	bool StringTables::Load(const std::string& a_ba2, const std::string& a_looseDir, const std::string& a_base, std::string& a_log)
	{
		m_tables.clear();
		static const char* kExt[3] = { ".strings", ".dlstrings", ".ilstrings" };
		std::vector<std::vector<std::uint8_t>> raw(3);
		std::vector<bool>                      have(3, false);
		// the archive
		if (std::ifstream f{ PathFromUtf8(a_ba2), std::ios::binary }) {
			std::vector<std::uint8_t> h;
			if (ReadAt(f, 0, 24, h) && Is(h.data(), "BTDX") && Is(h.data() + 8, "GNRL")) {
				const std::uint32_t version = U32(h.data() + 4), count = U32(h.data() + 12);
				const std::uint64_t names = U64(h.data() + 16);
				const std::uint64_t records = version == 2 ? 32 : version == 3 ? 36 : 24;
				std::vector<std::uint8_t> rec, nameTable;
				f.seekg(0, std::ios::end);
				const std::uint64_t end = static_cast<std::uint64_t>(f.tellg());
				if (ReadAt(f, records, std::size_t(count) * 36, rec) && names < end && ReadAt(f, names, std::size_t(end - names), nameTable)) {
					std::size_t np = 0;
					for (std::uint32_t i = 0; i < count && np + 2 <= nameTable.size(); ++i) {
						const std::size_t len = U16(&nameTable[np]);
						std::string       name(reinterpret_cast<const char*>(&nameTable[np + 2]), std::min(len, nameTable.size() - np - 2));
						np += 2 + len;
						name = Lower(name);
						for (int k = 0; k < 3; ++k) {
							if (!EndsWith(name, a_base + kExt[k])) continue;
							const std::uint8_t* r = &rec[std::size_t(i) * 36];
							const std::uint64_t off = U64(r + 16);
							const std::uint32_t packed = U32(r + 24), size = U32(r + 28);
							std::vector<std::uint8_t> bytes;
							if (!ReadAt(f, off, packed ? packed : size, bytes)) continue;
							if (packed) {
								std::vector<std::uint8_t> plain;
								if (!Inflate(bytes.data(), bytes.size(), size, plain)) {
									a_log += std::format("{}: {} not unpacked\n", a_ba2, name);
									continue;
								}
								bytes.swap(plain);
							}
							raw[k] = std::move(bytes), have[k] = true;
							a_log += std::format("{}: {} ({} KB)\n", a_ba2, name, raw[k].size() / 1024);
						}
					}
				}
			} else a_log += std::format("{}: no BA2 GNRL archive\n", a_ba2);
		} else a_log += std::format("{}: cannot open\n", a_ba2);
		// loose files (they win: a mod or an unpacked archive)
		for (int k = 0; k < 3; ++k)
			if (auto bytes = ReadFile(PathFromUtf8(a_looseDir + "/" + a_base + kExt[k]), 256u << 20)) {
				raw[k].assign(bytes->begin(), bytes->end()), have[k] = true;
				a_log += std::format("loose {}{}\n", a_base, kExt[k]);
			}
		for (int k = 0; k < 3; ++k) {
			if (!have[k]) continue;
			std::map<std::uint32_t, std::string> t;
			ParseTable(raw[k], k != 0, t);
			a_log += std::format("{}{}: {} strings\n", a_base, kExt[k], t.size());
			m_tables.push_back(std::move(t));
		}
		return !m_tables.empty();
	}

	std::string StringTables::Get(std::uint32_t a_id) const
	{
		for (const auto& t : m_tables)
			if (auto it = t.find(a_id); it != t.end()) return it->second;
		return {};
	}
}

namespace MB
{
	bool ReadStars(const std::string& a_esm, std::map<std::uint32_t, StarPos>& a_out, std::string& a_log)
	{
		std::ifstream f(PathFromUtf8(a_esm), std::ios::binary);
		if (!f) {
			a_log += std::format("{}: cannot open\n", a_esm);
			return false;
		}
		f.seekg(0, std::ios::end);
		const std::uint64_t       end = static_cast<std::uint64_t>(f.tellg());
		std::vector<std::uint8_t> h;
		if (!ReadAt(f, 0, 24, h) || !Is(h.data(), "TES4")) return false;
		std::uint64_t pos = 24 + U32(h.data() + 4);
		while (pos + 24 <= end) {
			if (!ReadAt(f, pos, 24, h) || !Is(h.data(), "GRUP")) break;
			const std::uint64_t size = U32(h.data() + 4);
			if (size < 24) break;
			if (Is(h.data() + 8, "STDT")) {
				std::vector<std::uint8_t> g;
				if (!ReadAt(f, pos + 24, std::size_t(size - 24), g)) break;
				StarRecords(g.data(), g.size(), a_out);
				a_log += std::format("{}: {} stars\n", a_esm, a_out.size());
				return true;
			}
			pos += size;
		}
		a_log += std::format("{}: no STDT group\n", a_esm);
		return false;
	}
}

namespace MB
{
	namespace
	{
		void EdidRecords(const std::uint8_t* d, std::size_t n, const char a_type[4], std::map<std::uint32_t, std::string>& a_out)
		{
			std::size_t pos = 0;
			while (pos + 24 <= n) {
				const std::uint8_t* h = d + pos;
				const std::size_t   size = U32(h + 4);
				if (Is(h, "GRUP")) {
					if (size < 24 || pos + size > n) break;
					EdidRecords(h + 24, size - 24, a_type, a_out);
					pos += size;
					continue;
				}
				const std::uint32_t flags = U32(h + 8), id = U32(h + 12);
				if (pos + 24 + size > n) break;
				if (std::memcmp(h, a_type, 4) == 0) {
					const std::uint8_t*       data = h + 24;
					std::size_t               len = size;
					std::vector<std::uint8_t> plain;
					bool                      ok = true;
					if (flags & 0x00040000) {
						ok = size >= 4 && Inflate(data + 4, size - 4, U32(data), plain);
						data = plain.data(), len = plain.size();
					}
					if (ok && len >= 6 && Is(data, "EDID")) {
						const std::size_t es = std::min<std::size_t>(U16(data + 4), len - 6);
						a_out[id & 0x00FFFFFF] = std::string(reinterpret_cast<const char*>(data + 6), strnlen(reinterpret_cast<const char*>(data + 6), es));
					}
				}
				pos += 24 + size;
			}
		}
	}

	bool ReadEditorIds(const std::string& a_esm, const char a_type[4], std::map<std::uint32_t, std::string>& a_out, std::string& a_log)
	{
		std::ifstream f(PathFromUtf8(a_esm), std::ios::binary);
		if (!f) {
			a_log += std::format("{}: cannot open\n", a_esm);
			return false;
		}
		f.seekg(0, std::ios::end);
		const std::uint64_t       end = static_cast<std::uint64_t>(f.tellg());
		std::vector<std::uint8_t> h;
		if (!ReadAt(f, 0, 24, h) || !Is(h.data(), "TES4")) return false;
		std::uint64_t pos = 24 + U32(h.data() + 4);
		while (pos + 24 <= end) {
			if (!ReadAt(f, pos, 24, h) || !Is(h.data(), "GRUP")) break;
			const std::uint64_t size = U32(h.data() + 4);
			if (size < 24) break;
			if (std::memcmp(h.data() + 8, a_type, 4) == 0) {
				std::vector<std::uint8_t> g;
				if (!ReadAt(f, pos + 24, std::size_t(size - 24), g)) break;
				EdidRecords(g.data(), g.size(), a_type, a_out);
				a_log += std::format("{}: {} {} records\n", a_esm, a_out.size(), std::string(a_type, 4));
				return true;
			}
			pos += size;
		}
		a_log += std::format("{}: no {} group\n", a_esm, std::string(a_type, 4));
		return false;
	}
}
