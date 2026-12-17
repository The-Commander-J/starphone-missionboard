// The game's own mission texts, read from its files (no game headers, so the test runs on Linux):
//   - Starfield.esm, QUST records: "Mission Board Info" (QMSU mission summary, QMDT / QMDP / QMDS detail rows) and the
//     log entry (CNAM) of the stage marked "Ready To Display On UI" (record layout: xEdit wbDefinitionsSF1.pas)
//   - the string tables (Strings\Starfield_<lang>.strings / .dlstrings / .ilstrings) from
//     "Starfield - Localization.ba2" (BA2 GNRL, zlib) or loose files: localized plugins keep a string ID there
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace MB
{
	// string IDs of one mission quest (0 = none)
	struct QuestTextIds
	{
		std::uint32_t                             summary = 0;      // QMSU
		std::vector<std::array<std::uint32_t, 3>> details;          // QMDT, QMDP, QMDS
		std::uint32_t                             readyLog = 0;     // CNAM of the first "ready to display" stage
		int                                       readyStage = -1;  // its index
	};

	// reads the QUST records with the given form IDs (lower 24 bits) from a plugin; a_log gets what happened
	bool ReadQuestTexts(const std::string& a_esm, const std::set<std::uint32_t>& a_ids, std::map<std::uint32_t, QuestTextIds>& a_out, std::string& a_log);

	// the stars (STDT records): form ID (lower 24 bits) -> name (ANAM) and position in parsecs (BNAM)
	struct StarPos
	{
		std::string name, edid;  // ANAM, EDID
		float       x = 0, y = 0, z = 0;
		std::string tags;        // the record's fields (for the log)
	};
	bool ReadStars(const std::string& a_esm, std::map<std::uint32_t, StarPos>& a_out, std::string& a_log);

	// the editor IDs of all records of one type (e.g. "FACT"): form ID (lower 24 bits) -> editor ID
	bool ReadEditorIds(const std::string& a_esm, const char a_type[4], std::map<std::uint32_t, std::string>& a_out, std::string& a_log);

	class StringTables
	{
	public:
		// a_base: e.g. "starfield_en" (lower case); looks in the archive first, then in a_looseDir
		bool Load(const std::string& a_ba2, const std::string& a_looseDir, const std::string& a_base, std::string& a_log);
		bool        Loaded() const { return !m_tables.empty(); }
		std::string Get(std::uint32_t a_id) const;  // empty if unknown

	private:
		std::vector<std::map<std::uint32_t, std::string>> m_tables;
	};
}
