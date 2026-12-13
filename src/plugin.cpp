// StarPhone Mission Board 0.0.10 (prototype): finds the mission board quests of the game and shows them on the
// StarPhone Pro Max as a plain list page, so they can be compared in the game with the real mission board.
//
// What it reads (to be checked in the game; the log says what was found):
//   - every quest in the game's table of all forms (as Fleet Link walks it), with editor ID and name.
//   - mission quests: editor ID contains a word of [scan] words (MB_..., MissionBoard...) and none of [scan] skip
//     (helpers such as MB_CargoDestinationFinder..., MB_Parent).
//   - the player's quests from the phone (Fetch "quests"): a mission there counts as accepted.
//   - the state of a quest from its raw bytes (found with the dump of 0.0.2; [scan] in the INI can move them):
//     current stage = uint16 at 0x328, running = bit 0 of the byte at 0x32A. The QUEST_DATA of CommonLibSF (0x108) is a
//     pointer in this game version, and TESQuest::IsStageDone has no address.
//   - on the board: running at the ready stage (MissionQuestScript.ReadyStage = 5), not yet at the accept stage (10),
//     and filled: the pointer at 0x330 is set. In the tests of 0.0.4 / 0.0.5 about 60 mission quests ran at stage 5,
//     but only those with that pointer took setstage 10 (0.0.5 read 0x32C, whose low bytes are set on others too).
//
// Pickup: missions that bring cargo or passengers aboard are offered only while the player is at a place where the
// game itself would take them from: the player's location or one of its parents has the game's own source keyword
// ([scan] pickup: cargo -> Mission_CargoSource, passenger -> Mission_PassengerSource, smuggle -> Mission_SmuggleSource;
// the log of 0.0.9 showed them on New Atlantis). At a terminal the cargo is aboard at once, wherever it is.
//
// Accept (test): the console line [commands] accept from StarPhoneMissionBoard.ini, as the board does it
// (MissionQuestScript.MissionAccepted(true)), run through Debug.ExecuteConsole as in Squad Link and Fleet Link.

#include "RE/Starfield.h"
#include "SFSE/SFSE.h"

#include "StarPhoneAPI.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	constexpr const char* kVersion = "0.0.10";
	constexpr const char* kAppId = "missionboard";
	constexpr const char* kIniPath = "Data\\SFSE\\Plugins\\StarPhoneMissionBoard.ini";

	constexpr REL::ID kExecuteConsole{ 117306 };  // Debug.ExecuteConsole (as StarPhone Pro Max, Squad Link, Fleet Link)
	constexpr REL::ID kAllForms{ 883341 };        // the game's table of all forms (as Fleet Link)

	using json = nlohmann::json;

	const StarPhoneAPI* g_api = nullptr;
	int32_t             g_app = -1;
	std::mutex          g_lock;

	bool Has(std::size_t a_offset) { return g_api && g_api->size >= a_offset + sizeof(void*); }
#define HAS(fn) Has(offsetof(StarPhoneAPI, fn))

	// ---- settings: StarPhoneMissionBoard.ini ----

	struct Config
	{
		std::string              accept = "cqf {quest} \"MissionQuestScript.MissionAccepted\" 1";
		std::vector<std::string> words = { "missionboard", "mb_" };  // lower case, part of the editor ID
		std::vector<std::string> skip = { "destinationfinder", "getallplanets", "mb_parent" };  // helpers, not missions
		// missions with something to pick up: word of the editor ID -> location keyword of a pickup place (lower case)
		std::vector<std::pair<std::string, std::string>> pickup = { { "cargo", "mission_cargosource" },
			{ "passenger", "mission_passengersource" }, { "smuggle", "mission_smugglesource" } };
		std::string              acceptStage = "setstage {quest} {stage}";  // second way to accept, for the test
		std::uint32_t            stageOffset = 0x328;  // uint16: current stage
		std::uint32_t            runningOffset = 0x32A;  // byte, bit 0: running
		std::uint32_t            dataOffset = 0x330;     // pointer, set once the mission is filled (ready for the board)
		int                      readyStage = 5;    // MissionQuestScript.ReadyStage
		int                      acceptStage_ = 10;  // MissionQuestScript.AcceptStage
	} g_config;

	std::string Lower(std::string a_s)
	{
		for (auto& c : a_s) c = char(std::tolower(static_cast<unsigned char>(c)));
		return a_s;
	}

	std::string Trim(std::string_view a_s)
	{
		while (!a_s.empty() && std::isspace(static_cast<unsigned char>(a_s.front()))) a_s.remove_prefix(1);
		while (!a_s.empty() && std::isspace(static_cast<unsigned char>(a_s.back()))) a_s.remove_suffix(1);
		return std::string(a_s);
	}

	void WriteDefaultIni()
	{
		std::ofstream f(kIniPath, std::ios::binary);
		f << "; StarPhone Mission Board " << kVersion << " (prototype)\n"
		  << "[commands]\n"
		  << "; console line to accept a mission; {quest} = form ID of the mission quest (hex)\n"
		  << "; several lines with ' | '\n"
		  << "accept=" << g_config.accept << "\n"
		  << "; second way to accept (test): {stage} = accept_stage\n"
		  << "accept_setstage=" << g_config.acceptStage << "\n\n"
		  << "[scan]\n"
		  << "; parts of editor IDs that mark mission quests (comma separated, any case)\n"
		  << "words=missionboard, mb_\n"
		  << "; parts of editor IDs that are helpers, not missions\n"
		  << "skip=destinationfinder, getallplanets, mb_parent\n"
		  << "; missions with cargo or passengers to pick up: word of the editor ID : location keyword of the pickup place\n"
		  << "; (the player's location or a parent location has it; the game's own keywords for mission sources)\n"
		  << "pickup=cargo:Mission_CargoSource, passenger:Mission_PassengerSource, smuggle:Mission_SmuggleSource\n"
		  << "; where a quest keeps its current stage (uint16) and its running bit (byte, bit 0)\n"
		  << "stage_offset=0x328\n"
		  << "running_offset=0x32A\n"
		  << "; a pointer that is set once a mission is filled and can be taken (0 = do not check)\n"
		  << "filled_offset=0x330\n"
		  << "; MissionQuestScript: ReadyStage (on the board) and AcceptStage (accepted)\n"
		  << "ready_stage=5\n"
		  << "accept_stage=10\n";
	}

	void ReadIni()
	{
		std::ifstream f(kIniPath, std::ios::binary);
		if (!f) {
			WriteDefaultIni();
			REX::INFO("ini: written with defaults");
			return;
		}
		std::string line;
		while (std::getline(f, line)) {
			line = Trim(line);
			if (line.empty() || line[0] == ';' || line[0] == '[') continue;
			const auto eq = line.find('=');
			if (eq == std::string::npos) continue;
			const auto key = Lower(Trim(line.substr(0, eq)));
			const auto val = Trim(line.substr(eq + 1));
			auto list = [&](std::vector<std::string>& a_out) {
				a_out.clear();
				std::stringstream ss(val);
				std::string       w;
				while (std::getline(ss, w, ','))
					if (auto t = Lower(Trim(w)); !t.empty()) a_out.push_back(t);
			};
			if (key == "accept" && !val.empty()) g_config.accept = val;
			else if (key == "words") list(g_config.words);
			else if (key == "skip") list(g_config.skip);
			else if (key == "pickup") {
				std::vector<std::string> items;
				list(items);
				g_config.pickup.clear();
				for (const auto& it : items)
					if (const auto c = it.find(':'); c != std::string::npos) g_config.pickup.emplace_back(Trim(it.substr(0, c)), Trim(it.substr(c + 1)));
			}
			else if (key == "accept_setstage" && !val.empty()) g_config.acceptStage = val;
			else if (key == "stage_offset") g_config.stageOffset = std::uint32_t(std::strtoul(val.c_str(), nullptr, 0));
			else if (key == "running_offset") g_config.runningOffset = std::uint32_t(std::strtoul(val.c_str(), nullptr, 0));
			else if (key == "filled_offset") g_config.dataOffset = std::uint32_t(std::strtoul(val.c_str(), nullptr, 0));
			else if (key == "ready_stage") g_config.readyStage = std::atoi(val.c_str());
			else if (key == "accept_stage") g_config.acceptStage_ = std::atoi(val.c_str());
		}
		g_config.stageOffset = std::min<std::uint32_t>(g_config.stageOffset, 0x400);
		g_config.runningOffset = std::min<std::uint32_t>(g_config.runningOffset, 0x400);
		g_config.dataOffset = std::min<std::uint32_t>(g_config.dataOffset, 0x400);
		REX::INFO("ini: accept '{}' / '{}', {} words, stage at {:X}, running at {:X}, ready {} accept {}", g_config.accept, g_config.acceptStage,
			g_config.words.size(), g_config.stageOffset, g_config.runningOffset, g_config.readyStage, g_config.acceptStage_);
	}

	void RunConsole(const std::string& a_line)
	{
		REX::INFO("console: {}", a_line);
		RE::BSFixedString text{ a_line.c_str() };
		using fn_t = void (*)(void*, std::uint32_t, void*, const RE::BSFixedString*);
		reinterpret_cast<fn_t>(kExecuteConsole.address())(nullptr, 0, nullptr, &text);
	}

	// ---- quests ----

	struct Quest
	{
		std::uint32_t id = 0;
		std::string   edid, name;
		std::uint16_t stage = 0;
		std::uint8_t  runByte = 0;
		bool          filled = false;  // pointer at dataOffset set
		bool          byName = false;  // editor ID names a mission
		bool          running() const { return (runByte & 1) != 0; }
	};

	std::vector<Quest>      g_quests;      // every quest (last scan)
	std::vector<Quest>      g_candidates;  // mission quests (last scan)
	std::set<std::uint32_t> g_playerQuests;  // form IDs in the phone's "quests"
	std::string             g_playerRaw;     // the phone's answer, for the log
	std::string             g_fault;

	void LogFault(const char* a_step)
	{
		static int n = 0;
		if (n < 20) ++n, REX::ERROR("{}: fault while reading, skipped", a_step);
		g_fault = a_step;
	}

	template <class F>
	bool Guard(const char* a_step, F& a_f)
	{
		__try {
			a_f();
			return true;
		} __except (1) {
			LogFault(a_step);
			return false;
		}
	}

	bool IsHelper(const std::string& a_edid)
	{
		const auto l = Lower(a_edid);
		for (const auto& w : g_config.skip)
			if (l.find(w) != std::string::npos) return true;
		return false;
	}

	bool IsMissionName(const std::string& a_edid)
	{
		const auto l = Lower(a_edid);
		for (const auto& w : g_config.words)
			if (l.find(w) != std::string::npos) return true;
		return false;
	}

	// what kind of mission, from words in the editor ID (to be checked against the board)
	std::string Kind(const std::string& a_edid)
	{
		const auto l = Lower(a_edid);
		static const std::pair<const char*, const char*> kinds[] = {
			{ "passenger", "Passagiere" }, { "cargo", "Fracht" }, { "supply", "Versorgung" }, { "survey", "Vermessung" },
			{ "bountyspace", "Schiffsjagd" }, { "piracy", "Piraterie" }, { "bounty", "Kopfgeld" }, { "hunt", "Säubern" },
			{ "rescue", "Rettung" }, { "hack", "Hacken" }, { "sabotage", "Sabotage" }, { "plantevidence", "Beweise" },
			{ "smuggle", "Schmuggel" }, { "steal", "Diebstahl" },
		};
		for (const auto& [w, k] : kinds)
			if (l.find(w) != std::string::npos) return k;
		return "?";
	}

	bool g_dumpNext = true;  // raw bytes of the mission quests into the log at the next scan (once per game start, or asked)

	constexpr std::size_t kRawStart = 0x38, kRawEnd = 0x340;  // TESQuest after the form header, up to startEventData

	void LogRaw(const std::vector<std::pair<std::string, std::vector<std::uint8_t>>>& a_raw)
	{
		REX::INFO("raw: {} mission quests, bytes {:X}..{:X}", a_raw.size(), kRawStart, kRawEnd);
		// offsets whose bytes differ between the quests (pointers and IDs differ too; small values hint at state)
		const std::size_t n = kRawEnd - kRawStart;
		std::string       diff;
		for (std::size_t i = 0; i < n; ++i) {
			std::set<std::uint8_t> values;
			for (const auto& [name, b] : a_raw) values.insert(b[i]);
			if (values.size() > 1 && values.size() <= 8) {
				diff += std::format(" {:X}:", kRawStart + i);
				for (auto v : values) diff += std::format("{:02X},", v);
			}
		}
		REX::INFO("raw: offsets with 2..8 different values:{}", diff);
		for (const auto& [name, b] : a_raw) {
			REX::INFO("raw {}", name);
			for (std::size_t row = 0; row < n; row += 32) {
				std::string line;
				for (std::size_t i = row; i < std::min(n, row + 32); ++i) line += std::format("{:02X}{}", b[i], (i % 8 == 7) ? " " : "");
				REX::INFO("  {:03X} {}", kRawStart + row, line);
			}
		}
	}

	void ScanQuests()
	{
		g_quests.clear();
		g_fault.clear();
		auto* map = *reinterpret_cast<std::uint8_t**>(kAllForms.address());
		if (!map) {
			REX::WARN("scan: no form table");
			return;
		}
		auto* lock = reinterpret_cast<RE::BSReadWriteLock*>(map + 0x30);
		lock->LockRead();
		const auto* entries = *reinterpret_cast<const std::uint8_t* const*>(map + 0x10);
		const auto  capacity = std::min<std::uint64_t>(*reinterpret_cast<const std::uint64_t*>(map + 0x18), 1ull << 26);
		std::vector<RE::TESQuest*> found;
		auto                       walk = [&]() {
            for (std::uint64_t i = 0; entries && i < capacity; ++i) {
                const auto* e = entries + i * 0x18;
                if (*reinterpret_cast<const std::int32_t*>(e + 0x10) == -1) continue;
                const auto* form = *reinterpret_cast<const RE::TESForm* const*>(e + 8);
                if (!form || *reinterpret_cast<const std::uint32_t*>(e) != form->GetFormID()) continue;
                if (form->GetFormType() == RE::FormType::kQUST) found.push_back(const_cast<RE::TESQuest*>(static_cast<const RE::TESQuest*>(form)));
            }
		};
		Guard("form table", walk);
		lock->UnlockRead();

		// 0.0.1 showed the same QUEST_DATA flags (0199) and type (0) for every quest: the offset does not fit this game
		// version. Once per game start, the raw bytes of the mission quests go to the log to find where the state is.
		const bool dump = g_dumpNext;
		std::vector<std::pair<std::string, std::vector<std::uint8_t>>> raw;
		for (auto* q : found) {
			Quest out;
			auto  read = [&]() {
                out.id = q->GetFormID();
                const char* e = q->GetFormEditorID();
                out.edid = e ? e : "";
                auto*       full = starfield_cast<RE::TESFullName*>(q);
                const char* n = full ? full->GetFullName() : nullptr;
                out.name = n ? n : "";
                const auto* b = reinterpret_cast<const std::uint8_t*>(q);
                out.stage = *reinterpret_cast<const std::uint16_t*>(b + g_config.stageOffset);
                out.runByte = b[g_config.runningOffset];
                out.filled = !g_config.dataOffset || *reinterpret_cast<const std::uint64_t*>(b + g_config.dataOffset) != 0;
			};
			if (!Guard("quest", read)) continue;
			out.byName = IsMissionName(out.edid) && !IsHelper(out.edid);
			if (dump && IsMissionName(out.edid)) {
				std::vector<std::uint8_t> bytes(kRawEnd - kRawStart);
				auto copy = [&]() { std::memcpy(bytes.data(), reinterpret_cast<const std::uint8_t*>(q) + kRawStart, bytes.size()); };
				if (Guard("raw", copy)) raw.emplace_back(std::format("{:08X} {}", out.id, out.edid), std::move(bytes));
			}
			g_quests.push_back(std::move(out));
		}

		if (dump && !raw.empty()) {
			g_dumpNext = false;
			LogRaw(raw);
		}

		g_candidates.clear();
		for (const auto& q : g_quests)
			if (q.byName) g_candidates.push_back(q);
		std::sort(g_candidates.begin(), g_candidates.end(), [](const Quest& a, const Quest& b) {
			return a.edid < b.edid;
		});

		REX::INFO("scan: {} quests, {} mission quests by editor ID", g_quests.size(), g_candidates.size());
	}

	// the phone's quest list: every form ID in it (the format is logged once, to learn it)
	void ReadPlayerQuests(const std::string& a_json)
	{
		g_playerRaw = a_json;
		g_playerQuests.clear();
		static bool logged = false;
		if (!logged) logged = true, REX::INFO("phone quests (raw, first 3000): {}", a_json.substr(0, 3000));
		auto toId = [](const json& v) -> std::uint32_t {
			if (v.is_number_unsigned() || v.is_number_integer()) return v.get<std::uint32_t>();
			if (v.is_string()) return std::uint32_t(std::strtoul(v.get<std::string>().c_str(), nullptr, 16));
			return 0;
		};
		std::function<void(const json&)> walk = [&](const json& j) {
			if (j.is_object()) {
				for (auto it = j.begin(); it != j.end(); ++it) {
					const auto k = Lower(it.key());
					if (k == "id" || k == "form" || k == "formid") {
						if (auto id = toId(it.value())) g_playerQuests.insert(id);
					} else walk(it.value());
				}
			} else if (j.is_array())
				for (const auto& e : j) walk(e);
		};
		try {
			walk(json::parse(a_json));
		} catch (const std::exception& ex) {
			REX::WARN("phone quests: {}", ex.what());
		}
		REX::INFO("phone quests: {} form IDs", g_playerQuests.size());
	}

	bool InLog(const Quest& q) { return g_playerQuests.count(q.id) != 0; }

	// the location keyword a mission needs at the player's place ("" = none)
	std::string PickupKeyword(const Quest& q)
	{
		const auto l = Lower(q.edid);
		for (const auto& [w, kw] : g_config.pickup)
			if (l.find(w) != std::string::npos) return kw;
		return "";
	}

	// is the player at a pickup place? (read at each refresh; the location chain goes to the log when it changes)
	bool                  g_atPickup = false;  // any pickup keyword here
	std::set<std::string> g_placeKeywords;     // keywords of the player's location and its parents (lower case)
	std::string g_placeName;

	void ReadPlace()
	{
		g_atPickup = false;
		g_placeName.clear();
		g_placeKeywords.clear();
		std::string chain;
		auto        walk = [&]() {
            auto* player = RE::PlayerCharacter::GetSingleton();
            RE::BGSLocation* loc = player ? player->GetCurrentLocation() : nullptr;
            for (int depth = 0; loc && depth < 8; ++depth) {
                const char* n = loc->GetFullName();
                if (depth == 0) g_placeName = n ? n : "";
                chain += std::format(" > {:08X} '{}' [", loc->GetFormID(), n ? n : "");
                for (auto* kw : loc->keywords) {
                    const char* e = kw ? kw->GetFormEditorID() : nullptr;
                    if (!e) continue;
                    chain += std::string(e) + " ";
                    g_placeKeywords.insert(Lower(e));
                }
                chain += "]";
                loc = loc->parentLocation.get();
            }
		};
		Guard("location", walk);
		for (const auto& [w, kw] : g_config.pickup)
			if (g_placeKeywords.count(kw)) g_atPickup = true;
		static std::string lastChain;
		if (chain != lastChain) {
			lastChain = chain;
			REX::INFO("player location{} -> pickup place {}", chain.empty() ? " (none)" : chain, int(g_atPickup));
		}
	}

	// 0 on the board, 1 accepted, 2 neither (not running, waiting for a start, or done), 3 on the board with something
	// to pick up, but the player is not at a pickup place
	int State(const Quest& q)
	{
		if (InLog(q)) return 1;
		if (!q.running()) return 2;
		if (q.stage >= g_config.readyStage && q.stage < g_config.acceptStage_) {
			if (!q.filled) return 2;
			const auto kw = PickupKeyword(q);
			return !kw.empty() && !g_placeKeywords.count(kw) ? 3 : 0;  // 3: on the board, but only to be taken at a pickup place
		}
		if (q.stage >= g_config.acceptStage_ && q.stage < 100) return 1;
		return 2;
	}

	void LogCandidates()
	{
		REX::INFO("mission candidates ({}):", g_candidates.size());
		for (const auto& q : g_candidates)
			REX::INFO("  {:08X} {:<40} stage {:3} {} {} {} {} {} name '{}'", q.id, q.edid, q.stage, q.running() ? "RUN" : "---", q.filled ? "FILLED" : "      ",
				InLog(q) ? "LOG" : "   ", State(q) == 0 ? "BOARD" : State(q) == 1 ? "ACCEPTED" : State(q) == 3 ? "PICKUP" : "", Kind(q.edid), q.name);
	}

	// ---- pages ----

	std::string   g_page = "home";  // "home" or "q:<id>"
	std::uint32_t g_lastAccept = 0;
	std::uint16_t g_lastAcceptStage = 0;          // its stage before
	bool          g_lastAcceptWasFunction = false;  // then setstage follows if the stage did not move  // the quest of the last accept test

	constexpr int kMaxLinks = 60;  // 0.0.1 sent 3487 links in one page and the game stopped

	void SetPage(const json& a_page, const char* a_what)
	{
		const std::string text = a_page.dump();
		REX::INFO("page {}: {} bytes", a_what, text.size());
		int  rc = 0;
		auto call = [&]() { rc = g_api->SetPage(g_app, text.c_str()); };
		if (!Guard("SetPage", call)) return;
		if (rc != 0) REX::WARN("SetPage {} refused", a_what);
	}

	std::string Hex(std::uint32_t a_id) { return std::format("{:08X}", a_id); }

	const Quest* FindCandidate(std::uint32_t a_id)
	{
		for (const auto& q : g_candidates)
			if (q.id == a_id) return &q;
		return nullptr;
	}

	std::string Title(const Quest& q) { return q.name.empty() ? q.edid : q.name; }

	// categories of the board (Entwurf v2): words of the editor ID
	constexpr int kCategories = 5;
	const char*   kCategoryName[kCategories] = { "Kampf", "Transport", "Erkundung", "Verdeckt", "Sonstige" };
	const char*   kCategorySub[kCategories] = { "Kopfgeld · Schiffe · Säubern · Rettung", "Fracht · Passagiere · Versorgung", "Vermessung",
		  "Hacken · Sabotage · Schmuggel · Diebstahl", "" };

	int Category(const Quest& q)
	{
		const auto l = Lower(q.edid);
		auto has = [&](std::initializer_list<const char*> a_words) {
			for (const char* w : a_words)
				if (l.find(w) != std::string::npos) return true;
			return false;
		};
		if (has({ "cargo", "passenger", "supply" })) return 1;
		if (has({ "survey" })) return 2;
		if (has({ "hack", "sabotage", "plantevidence", "smuggle", "steal" })) return 3;
		if (has({ "bounty", "hunt", "piracy", "rescue", "kill" })) return 0;
		return 4;
	}

	std::string QueryText(const char* a_key)
	{
		if (!HAS(Query)) return "";
		char buf[256] = {};
		if (g_api->Query(a_key, buf, sizeof(buf)) < 0) return "";
		return buf;
	}

	std::string Header()
	{
		std::string place = QueryText("place"), system = QueryText("system");
		if (place.empty()) place = g_placeName;
		std::string out = place.empty() ? "?" : place;
		if (!system.empty() && system != place) out += " | " + system;
		return out;
	}

	void QuestLink(json& a_blocks, const Quest& q)
	{
		const bool later = State(q) == 3;
		a_blocks.push_back({ { "link", Title(q) }, { "to", "q:" + Hex(q.id) },
			{ "sub", std::format("{}{} · {}", Kind(q.edid), later ? " · nur am Abholort" : "", q.edid) } });
	}

	int g_lastCat = 8;  // the category a mission page goes back to

	// a category page: a_cat 0..4, 8 = all, 9 = accepted
	void ShowCategory(int a_cat)
	{
		json        blocks = json::array();
		const char* name = a_cat == 8 ? "Alle" : a_cat == 9 ? "Angenommen" : kCategoryName[std::clamp(a_cat, 0, kCategories - 1)];
		blocks.push_back({ { "kv", { "Ort", Header() } } });
		int shown = 0, later = 0;
		for (int pass = 0; pass < 2; ++pass)
			for (const auto& q : g_candidates) {
				const int st = State(q);
				const bool mine = a_cat == 9 ? st == 1 : (a_cat == 8 || Category(q) == a_cat);
				if (!mine) continue;
				if (a_cat != 9 && pass == 0 && st != 0) continue;
				if (a_cat != 9 && pass == 1 && st != 3) continue;
				if (a_cat == 9 && pass == 1) continue;
				if (shown >= kMaxLinks) continue;
				if (pass == 1 && !later++) blocks.push_back({ { "h", "Nur am Abholort" } });
				QuestLink(blocks, q);
				++shown;
			}
		if (!shown) blocks.push_back({ { "note", "Keine Missionen." } });
		blocks.push_back({ { "link", "Zurück" }, { "to", "home" } });
		json page = { { "id", "cat" + std::to_string(a_cat) }, { "title", std::string("Mission Board: ") + name }, { "back", "home" }, { "anim", "push" }, { "blocks", blocks } };
		SetPage(page, "category");
		g_page = "cat:" + std::to_string(a_cat);
		g_lastCat = a_cat;
	}

	void ShowHome(bool)
	{
		json blocks = json::array();
		int count[4] = { 0, 0, 0, 0 };
		for (const auto& q : g_candidates) ++count[State(q)];
		blocks.push_back({ { "kv", { "Ort", Header() } } });
		{
			std::string here;
			for (const auto& [w, kw] : g_config.pickup)
				if (g_placeKeywords.count(kw)) here += std::string(here.empty() ? "" : ", ") + (w == "cargo" ? "Fracht" : w == "passenger" ? "Passagiere" : w == "smuggle" ? "Schmuggelware" : w);
			blocks.push_back({ { "note", here.empty() ? "Kein Abholort: Fracht und Passagiere gibt es nur dort, wo das Spiel sie verlädt (z. B. New Atlantis)."
			                                           : "Abholort für: " + here } });
		}
		int cat[kCategories] = {}, catLater[kCategories] = {};
		for (const auto& q : g_candidates) {
			if (State(q) == 0) ++cat[Category(q)];
			if (State(q) == 3) ++catLater[Category(q)];
		}
		auto tile = [&](const std::string& a_name, int a_n, int a_later, const char* a_sub, const std::string& a_to) {
			std::string sub = a_sub;
			if (a_later) sub = std::format("{} nur am Abholort{}{}", a_later, sub.empty() ? "" : " · ", sub);
			blocks.push_back({ { "link", std::format("{}  {}{}", a_name, a_n, a_later ? std::format(" +{}", a_later) : "") }, { "to", a_to }, { "sub", sub } });
		};
		tile("Alle", count[0], count[3], "", "cat:8");
		for (int c = 0; c < kCategories; ++c)
			if (c < kCategories - 1 || cat[c] || catLater[c]) tile(kCategoryName[c], cat[c], catLater[c], kCategorySub[c], "cat:" + std::to_string(c));
		tile("Angenommen", count[1], 0, "", "cat:9");
		blocks.push_back({ { "note", std::format("{} weitere Missions-Quests sind nicht befüllt, laufen nicht oder sind fertig (im Log).", count[2]) } });
		if (!g_fault.empty()) blocks.push_back({ { "note", "Lesefehler: " + g_fault + " (siehe Log)" } });

		auto section = [&](const char* a_head, int a_mode) {
			int shown = 0, more = 0;
			for (const auto& q : g_candidates) {
				if (State(q) != a_mode) continue;
				if (shown >= kMaxLinks) {
					++more;
					continue;
				}
				if (!shown) blocks.push_back({ { "h", a_head } });
				++shown;
				blocks.push_back({ { "link", Title(q) }, { "to", "q:" + Hex(q.id) }, { "sub", std::format("{} · {} · Stufe {}", Kind(q.edid), q.edid, q.stage) } });
			}
			if (more) blocks.push_back({ { "note", std::format("+ {} weitere (im Log)", more) } });
		};
		(void)section;
		blocks.push_back({ { "hr", true } });
		blocks.push_back({ { "link", "Neu einlesen" }, { "to", "refresh" } });
		blocks.push_back({ { "link", "Rohdaten ins Log" }, { "to", "rawdump" }, { "sub", "zum Vergleich vor und nach dem Annehmen" } });
		blocks.push_back({ { "note", std::format("Prototyp {}. Log: Documents\\My Games\\Starfield\\SFSE\\Logs\\StarPhoneMissionBoard.log", kVersion) } });

		json page = { { "id", "home" }, { "title", "Mission Board" }, { "blocks", blocks } };
		SetPage(page, "home");
		g_page = "home";
	}

	void ShowQuest(std::uint32_t a_id)
	{
		const Quest* q = FindCandidate(a_id);
		if (!q) return ShowHome(false);
		json blocks = json::array();
		blocks.push_back({ { "h", Title(*q) } });
		blocks.push_back({ { "kv", { "Art (geraten)", Kind(q->edid) } } });
		blocks.push_back({ { "kv", { "Editor-ID", q->edid } } });
		blocks.push_back({ { "kv", { "Form-ID", Hex(q->id) } } });
		blocks.push_back({ { "kv", { "Stufe", std::to_string(q->stage) } } });
		blocks.push_back({ { "kv", { "Läuft", q->running() ? "ja" : "nein" } } });
		blocks.push_back({ { "kv", { "Befüllt", q->filled ? "ja" : "nein" } } });
		blocks.push_back({ { "kv", { "Im Questlog", InLog(*q) ? "ja" : "nein" } } });
		if (State(*q) == 0) {
			blocks.push_back({ { "link", "Annehmen" }, { "to", "accept:" + Hex(q->id) }, { "sub", "MissionAccepted wie am Terminal, sonst setstage" } });
			blocks.push_back({ { "link", "Annehmen nur per setstage (Test)" }, { "to", "acceptstage:" + Hex(q->id) }, { "sub", std::format("setstage auf {}", g_config.acceptStage_) } });
		} else if (State(*q) == 3)
			blocks.push_back({ { "note", "Fracht oder Passagiere: annehmen nur an einem Ort, an dem das Spiel sie verlädt." } });
		else if (!q->running())
			blocks.push_back({ { "note", "Läuft nicht: steht nicht auf dem Board, Annehmen nicht möglich." } });
		blocks.push_back({ { "link", "Ziele vom Handy ins Log" }, { "to", "objectives:" + Hex(q->id) }, { "sub", "Fetch quest:<id>" } });
		const std::string back = "cat:" + std::to_string(g_lastCat);
		blocks.push_back({ { "link", "Zurück" }, { "to", back } });
		json page = { { "id", "q" + Hex(q->id) }, { "title", "Mission Board" }, { "back", back }, { "anim", "push" }, { "blocks", blocks } };
		SetPage(page, "quest");
		g_page = "q:" + Hex(q->id);
	}

	void Refresh()
	{
		ScanQuests();
		ReadPlace();
		if (HAS(Fetch)) {
			REX::INFO("asking the phone for the quest list");
			auto ask = [&]() { g_api->Fetch(g_app, "quests", "quests"); };  // the answer shows the page again
			Guard("Fetch quests", ask);
		}
		LogCandidates();
		ShowHome(false);
		REX::INFO("refresh done");
	}

	void Accept(std::uint32_t a_id, bool a_setStage)
	{
		const Quest* q = FindCandidate(a_id);
		if (!q) return;
		if (State(*q) != 0) {
			REX::INFO("accept {:08X} '{}': not on the board here (state {}), nothing done", q->id, q->edid, State(*q));
			return;
		}
		// the form ID: the console does not know every editor ID (Fleet Link: "FC_QUST_Manager not found")
		const std::string ref = Hex(q->id);
		std::string       cmd = a_setStage ? g_config.acceptStage : g_config.accept;
		for (std::size_t p; (p = cmd.find("{quest}")) != std::string::npos;) cmd.replace(p, 7, ref);
		for (std::size_t p; (p = cmd.find("{stage}")) != std::string::npos;) cmd.replace(p, 7, std::to_string(g_config.acceptStage_));
		REX::INFO("accept {:08X} '{}' ({}), stage before {} running {}", q->id, q->edid, a_setStage ? "setstage" : "function", q->stage, int(q->running()));
		g_lastAccept = q->id;
		g_lastAcceptStage = q->stage;
		g_lastAcceptWasFunction = !a_setStage;
		std::size_t start = 0;
		while (start <= cmd.size()) {
			const auto bar = cmd.find(" | ", start);
			RunConsole(Trim(cmd.substr(start, bar == std::string::npos ? std::string::npos : bar - start)));
			if (bar == std::string::npos) break;
			start = bar + 3;
		}
		if (HAS(SetTimer)) g_api->SetTimer(g_app, "after-accept", 1500, 0);
	}

	// after an accept: the stage of that quest now
	void LogAfterAccept()
	{
		if (const Quest* q = FindCandidate(g_lastAccept))
			REX::INFO("after accept {:08X} '{}': stage {} running {} in quest log {}", q->id, q->edid, q->stage, int(q->running()), int(InLog(*q)));
	}

	int32_t OnEvent(void*, const StarPhoneEvent* a_ev)
	{
		if (!a_ev) return 0;
		const std::string target = a_ev->target ? a_ev->target : "";
		const std::string text = (a_ev->size >= offsetof(StarPhoneEvent, text) + sizeof(const char*) && a_ev->text) ? a_ev->text : "";
		std::lock_guard lk(g_lock);
		switch (a_ev->type) {
		case STARPHONE_EVENT_OPEN:
			Refresh();
			break;
		case STARPHONE_EVENT_FETCH:
			if (target == "quests") {
				if (a_ev->value == 1) ReadPlayerQuests(text);
				else REX::WARN("phone quests failed: {}", text);
				LogCandidates();
				if (g_page == "home") ShowHome(false);
				else if (g_page.rfind("cat:", 0) == 0) ShowCategory(std::atoi(g_page.c_str() + 4));
				else ShowQuest(std::uint32_t(std::strtoul(g_page.c_str() + 2, nullptr, 16)));
			} else if (target.rfind("obj:", 0) == 0) {
				REX::INFO("objectives {} ({}): {}", target.substr(4), a_ev->value == 1 ? "ok" : "failed", text.substr(0, 3000));
				if (HAS(Notify)) g_api->Notify(g_app, "Mission Board", a_ev->value == 1 ? "Ziele stehen im Log." : "Keine Ziele vom Handy.");
			}
			break;
		case STARPHONE_EVENT_TIMER:
			if (target == "after-accept") {
				Refresh();
				LogAfterAccept();
				// 0.0.6 test: the function took vanilla and DLC missions (it sets the quest's own AcceptStage, 100 for
				// some DLC bounties), setstage 10 only vanilla ones. setstage is the fallback when nothing moved.
				const Quest* q = FindCandidate(g_lastAccept);
				if (q && g_lastAcceptWasFunction && q->stage == g_lastAcceptStage && State(*q) == 0) {
					REX::INFO("the function did not move the stage: setstage as fallback");
					Accept(q->id, true);
				}
			}
			break;
		case STARPHONE_EVENT_LINK:
			if (target == "home") ShowHome(false);
			else if (target == "refresh") Refresh();
			else if (target.rfind("cat:", 0) == 0) ShowCategory(std::atoi(target.c_str() + 4));
			else if (target.rfind("q:", 0) == 0) ShowQuest(std::uint32_t(std::strtoul(target.c_str() + 2, nullptr, 16)));
			else if (target.rfind("accept:", 0) == 0) Accept(std::uint32_t(std::strtoul(target.c_str() + 7, nullptr, 16)), false);
			else if (target.rfind("acceptstage:", 0) == 0) Accept(std::uint32_t(std::strtoul(target.c_str() + 12, nullptr, 16)), true);
			else if (target == "rawdump") {
				g_dumpNext = true;
				Refresh();
				if (HAS(Notify)) g_api->Notify(g_app, "Mission Board", "Rohdaten stehen im Log.");
			}
			else if (target.rfind("objectives:", 0) == 0 && HAS(Fetch)) {
				const auto id = target.substr(11);
				// the id format of "quest:<id>" is not documented: try hex and decimal
				g_api->Fetch(g_app, ("quest:" + id).c_str(), ("obj:" + id + " hex").c_str());
				g_api->Fetch(g_app, ("quest:" + std::to_string(std::strtoul(id.c_str(), nullptr, 16))).c_str(), ("obj:" + id + " dec").c_str());
			}
			break;
		default:
			break;
		}
		return 0;
	}

	void OnMessage(SFSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg || a_msg->type != SFSE::MessagingInterface::kPostLoad) return;
		ReadIni();
		const auto phone = REX::W32::GetModuleHandleW(L"PhoneTest.dll");
		const auto get = phone ? reinterpret_cast<StarPhone_GetAPI_t>(REX::W32::GetProcAddress(phone, "StarPhone_GetAPI")) : nullptr;
		g_api = get ? get(STARPHONE_API_VERSION) : nullptr;
		if (!g_api || !HAS(Fetch)) {
			REX::WARN("StarPhone Pro Max not found (or too old): no Mission Board app");
			g_api = nullptr;
			return;
		}
		StarPhoneAppDesc d{};
		d.size = sizeof(d);
		d.id = kAppId;
		d.name_zh = "Mission Board";
		d.name_en = "Mission Board";
		d.icon = 0xE7C1;  // Flag (Segoe Fluent Icons)
		d.drain = 0.03f;
		d.dir = nullptr;
		d.on_event = OnEvent;
		d.flags = 0;
		g_app = g_api->RegisterApp(&d);
		if (g_app < 0) {
			REX::ERROR("the phone did not add the app (too many apps?)");
			return;
		}
		REX::INFO("registered with the phone as app {} (Mission Board {})", g_app, kVersion);
		std::lock_guard lk(g_lock);
		json page = { { "id", "start" }, { "title", "Mission Board (Test)" }, { "blocks", json::array({ { { "p", "Wird beim Öffnen eingelesen." } } }) } };
		g_api->SetPage(g_app, page.dump().c_str());
	}
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* a_sfse)
{
	SFSE::Init(a_sfse);
	if (const auto* msg = SFSE::GetMessagingInterface(); !msg || !msg->RegisterListener(OnMessage)) {
		REX::ERROR("could not register for SFSE messages");
	}
	return true;
}
