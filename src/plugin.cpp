// StarPhone Mission Board 0.2.2 (prototype): finds the mission board quests of the game and shows them on the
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
#include "core/board.h"
#include "win/phonemouse.h"
#include "core/gamefiles.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <thread>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <array>
#include <cmath>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	constexpr const char* kVersion = "0.4.0";
	constexpr const char* kAppId = "missionboard";
	constexpr const char* kIniPath = "Data\\SFSE\\Plugins\\StarPhoneMissionBoard.ini";
	constexpr const char* kPhoneIni = "Data\\SFSE\\Plugins\\PhoneTest.ini";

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
		bool                     names = true;       // fill <Alias=...> from sqv
		int                      bottomMargin = 0;   // [display] pixels the phone's frame covers at the bottom
		// [factions] parts of editor IDs that give a mission its faction (lower case; the part must end there or be
		// followed by a digit or '_'), words of the first line of its text (the game's sender line, e.g. "Tracker's
		// Alliance Contract"), and the editor IDs of the game's factions the player must be in (none: open to all)
		std::vector<std::string> factionTags[7] = { {}, { "_uc" }, { "_fcr" }, { "_rir" }, { "_cfr" }, { "_ta", "_elitebounty" },
			{ "mb_surveyplanet", "mb_surveytrait" } };
		std::vector<std::string> senderWords[7] = { {}, { "united colonies", "sysdef", "vanguard" }, { "freestar" }, { "ryujin" },
			{ "crimson fleet" }, { "tracker" }, { "constellation" } };
		std::vector<std::string> memberTags[7] = { {}, { "ucsysdeffaction", "ucvanguardfaction", "playervanguardfaction" },
			{ "freestarrangerfaction" }, { "ryujinindustriesfaction" }, { "crimefactioncrimsonfleet", "groupfactioncrimsonfleet" }, {}, {} };
		// and the quest that makes the player a member: done (started, and no longer among the phone's active quests).
		// The game's faction check alone flips with the place (Ryujin, then Freestar without their quest lines: Michael)
		std::vector<std::string> memberQuests[7] = { {}, { "uc01" }, { "fc01" }, { "ri01" }, { "cf01" }, {}, {} };
		bool                     requireMember = true;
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
		  << "accept_stage=10\n\n"
		  << "[names]\n"
		  << "; 1: fill the placeholders of mission names (<Alias=PrimaryRef> ...) from the console command sqv\n"
		  << "names=1\n\n"
		  << "[factions]\n"
		  << "; parts of editor IDs that give a mission its faction (any case; comma separated)\n"
		  << "missions_uc=_UC\n"
		  << "missions_fc=_FCR\n"
		  << "missions_ry=_RIR\n"
		  << "missions_cf=_CFR\n"
		  << "missions_ta=_TA, _EliteBounty\n"
		  << "missions_co=MB_SurveyPlanet, MB_SurveyTrait\n"
		  << "; words of the first line of a mission's text (its sender) that give it a faction\n"
		  << "sender_uc=United Colonies, SysDef, Vanguard\n"
		  << "sender_fc=Freestar\n"
		  << "sender_ry=Ryujin\n"
		  << "sender_cf=Crimson Fleet\n"
		  << "sender_ta=Tracker\n"
		  << "sender_co=Constellation\n"
		  << "; 1: a faction's missions only for its members; members_xx: editor IDs of factions (any of them; empty: open to all)\n"
		  << "require_membership=1\n"
		  << "members_uc=UCSysDefFaction, UCVanguardFaction, PlayerVanguardFaction\n"
		  << "members_fc=FreestarRangerFaction\n"
		  << "members_ry=RyujinIndustriesFaction\n"
		  << "members_cf=CrimeFactionCrimsonFleet, GroupFactionCrimsonFleet\n"
		  << "members_ta=\n"
		  << "members_co=\n"
		  << "; and the quest that makes one a member: done (started, not active any more; editor IDs; empty: no condition)\n"
		  << "questline_uc=UC01\n"
		  << "questline_fc=FC01\n"
		  << "questline_ry=RI01\n"
		  << "questline_cf=CF01\n\n"
		  << "[display]\n"
		  << "; pixels at the bottom of the board that the phone's frame covers (at 566 pixels high)\n"
		  << "bottom_margin=0\n";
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
			else if (key == "names") g_config.names = std::atoi(val.c_str()) != 0;
			else if (key.rfind("questline_", 0) == 0) {
				static const char* kIds[7] = { "", "uc", "fc", "ry", "cf", "ta", "co" };
				for (int i = 1; i < 7; ++i)
					if (key.substr(10) == kIds[i]) list(g_config.memberQuests[i]);
			}
			else if (key == "require_membership") g_config.requireMember = std::atoi(val.c_str()) != 0;
			else if (key.rfind("missions_", 0) == 0 || key.rfind("members_", 0) == 0 || key.rfind("sender_", 0) == 0) {
				// (0.3.2 and before: faction_xx / member_xx, with other meanings; no longer read)
				static const char* kIds[7] = { "", "uc", "fc", "ry", "cf", "ta", "co" };
				const auto        us = key.find('_');
				const std::string kind = key.substr(0, us), id = key.substr(us + 1);
				for (int i = 1; i < 7; ++i)
					if (id == kIds[i]) list(kind == "members" ? g_config.memberTags[i] : kind == "sender" ? g_config.senderWords[i] : g_config.factionTags[i]);
			}
			else if (key == "bottom_margin") g_config.bottomMargin = std::clamp(std::atoi(val.c_str()), 0, 200);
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

	// ---- console output: the names the game filled into a mission (sqv), caught at ConsoleLog::AddString ----

	using AddString_t = void (*)(void*, void*, void*, void*);
	AddString_t       g_origAddString = nullptr;
	thread_local bool t_capture = false;  // set around our own sqv on the thread that runs it
	std::string       g_captured;
	// text the console gets from any thread in the seconds after our sqv (if the game prints it later)
	std::atomic<std::int64_t> g_lateUntil{ 0 };
	std::mutex                g_lateLock;
	std::string               g_late;

	std::int64_t NowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

	void Late(const char* a_text)
	{
		if (NowMs() > g_lateUntil.load()) return;
		std::lock_guard lk(g_lateLock);
		if (g_late.size() < 4 * 1024 * 1024) g_late += a_text, g_late += '\n';
	}

	// copies a C string that may be bad memory; false on a fault
	bool CopyCString(const void* a_src, char* a_out, std::size_t a_max)
	{
		__try {
			const char* s = static_cast<const char*>(a_src);
			std::size_t n = 0;
			for (; n + 1 < a_max && s[n]; ++n) a_out[n] = s[n];
			a_out[n] = 0;
			return true;
		} __except (1) {
			a_out[0] = 0;
			return false;
		}
	}

	bool ReadCode(std::uintptr_t a_addr, std::uint8_t* a_out, std::size_t a_n)
	{
		__try {
			std::memcpy(a_out, reinterpret_cast<const void*>(a_addr), a_n);
			return true;
		} __except (1) {
			return false;
		}
	}

	void AddStringThunk(void* a, void* b, void* c, void* d)
	{
		if (t_capture && g_captured.size() < 64 * 1024) {
			static char buf[4096];
			if (CopyCString(b, buf, sizeof(buf))) g_captured += buf;
		} else if (NowMs() <= g_lateUntil.load()) {
			char buf[1024];
			if (CopyCString(b, buf, sizeof(buf))) Late(buf);
		}
		g_origAddString(a, b, c, d);
	}

	// ConsoleLog::Print(this, fmt, va_list): what most console commands print through (0.1.3: sqv did not reach
	// AddString, only the echo of the command did)
	using Print_t = void (*)(void*, const char*, std::va_list);
	Print_t g_origPrint = nullptr;

	void PrintThunk(void* a_log, const char* a_fmt, std::va_list a_args)
	{
		if (t_capture && a_fmt && g_captured.size() < 64 * 1024) {
			static char buf[4096];
			std::va_list copy;
			va_copy(copy, a_args);
			const int n = std::vsnprintf(buf, sizeof(buf), a_fmt, copy);
			va_end(copy);
			if (n > 0) g_captured += buf, g_captured += '\n';
		} else if (a_fmt && NowMs() <= g_lateUntil.load()) {
			char         buf[1024];
			std::va_list copy;
			va_copy(copy, a_args);
			if (std::vsnprintf(buf, sizeof(buf), a_fmt, copy) > 0) Late(buf);
			va_end(copy);
		}
		g_origPrint(a_log, a_fmt, a_args);
	}

	std::string HexBytes(const std::uint8_t* a_b, std::size_t a_n)
	{
		std::string out;
		for (std::size_t i = 0; i < a_n; ++i) out += std::format("{:02X}", a_b[i]);
		return out;
	}

	// ConsoleLog::Print calls AddString (or one of its helpers does): that call is pointed at the thunk
	void InstallConsoleCapture()
	{
		const std::uintptr_t print = RE::ID::ConsoleLog::Print.address(), add = RE::ID::ConsoleLog::AddString.address();
		std::uint8_t         head[32];
		if (ReadCode(print, head, sizeof(head))) REX::INFO("console capture: Print {:X} {}", print, HexBytes(head, sizeof(head)));
		if (ReadCode(add, head, sizeof(head))) REX::INFO("console capture: AddString {:X} {}", add, HexBytes(head, sizeof(head)));
		// a call (E8) or jump (E9) to a_target in the first a_len bytes of a_fn
		auto find = [&](std::uintptr_t a_fn, std::size_t a_len, std::uintptr_t a_target, bool& a_jmp) -> std::uintptr_t {
			std::vector<std::uint8_t> code(a_len + 5);
			if (!ReadCode(a_fn, code.data(), code.size())) return 0;
			for (std::size_t i = 0; i < a_len; ++i) {
				if (code[i] != 0xE8 && code[i] != 0xE9) continue;
				std::int32_t rel;
				std::memcpy(&rel, &code[i + 1], 4);
				if (a_fn + i + 5 + std::intptr_t(rel) == a_target) {
					a_jmp = code[i] == 0xE9;
					return a_fn + i;
				}
			}
			return 0;
		};
		// Print starts with "mov [rsp+8], rbx; mov [rsp+10h], rbp; push rsi; push rdi" (12 bytes, nothing relative):
		// they move into a stub that goes on at Print + 12
		{
			static constexpr std::uint8_t kHead[12] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x56, 0x57 };
			std::uint8_t b[12];
			if (ReadCode(print, b, sizeof(b)) && std::memcmp(b, kHead, sizeof(kHead)) == 0) {
				auto&               t = REL::GetTrampoline();
				auto*               stub = static_cast<std::uint8_t*>(t.allocate(32));
				const std::uint64_t cont = print + 12;
				const std::uint8_t  jmpAbs[] = { 0xFF, 0x25, 0, 0, 0, 0 };
				std::memcpy(stub, kHead, 12);
				std::memcpy(stub + 12, jmpAbs, 6);
				std::memcpy(stub + 18, &cont, 8);
				g_origPrint = reinterpret_cast<Print_t>(stub);
				(void)t.write_jmp<5>(print, &PrintThunk);
				REX::INFO("console capture: Print detoured (stub {:X})", reinterpret_cast<std::uintptr_t>(stub));
			} else REX::WARN("console capture: Print starts differently, not detoured");
		}
		// 0.1.2 found no call in Print. AddString starts with "test rdx, rdx; jz rel32" (48 85 D2 0F 84 ..): those
		// 9 bytes move into a stub that then goes on at AddString + 9, and AddString jumps to the thunk
		{
			std::uint8_t b[9];
			if (ReadCode(add, b, sizeof(b)) && b[0] == 0x48 && b[1] == 0x85 && b[2] == 0xD2 && b[3] == 0x0F && b[4] == 0x84) {
				std::int32_t rel;
				std::memcpy(&rel, b + 5, 4);
				const std::uint64_t zero = add + 9 + std::intptr_t(rel), cont = add + 9;
				auto& t = REL::GetTrampoline();
				auto* stub = static_cast<std::uint8_t*>(t.allocate(36));
				const std::uint8_t code[] = { 0x48, 0x85, 0xD2, 0x75, 0x0E, 0xFF, 0x25, 0, 0, 0, 0 };
				std::memcpy(stub, code, sizeof(code));
				std::memcpy(stub + 11, &zero, 8);
				const std::uint8_t jmpAbs[] = { 0xFF, 0x25, 0, 0, 0, 0 };
				std::memcpy(stub + 19, jmpAbs, 6);
				std::memcpy(stub + 25, &cont, 8);
				g_origAddString = reinterpret_cast<AddString_t>(stub);
				(void)t.write_jmp<5>(add, &AddStringThunk);
				REX::INFO("console capture: AddString detoured (stub {:X})", reinterpret_cast<std::uintptr_t>(stub));
				return;
			}
		}
		bool           jmp = false;
		std::uintptr_t site = find(print, 0x800, add, jmp);
		if (!site) {  // one call deeper
			std::vector<std::uint8_t> code(0x805);
			if (ReadCode(print, code.data(), code.size()))
				for (std::size_t i = 0; i < 0x800 && !site; ++i) {
					if (code[i] != 0xE8) continue;
					std::int32_t rel;
					std::memcpy(&rel, &code[i + 1], 4);
					const std::uintptr_t callee = print + i + 5 + std::intptr_t(rel);
					site = find(callee, 0x400, add, jmp);
				}
		}
		if (!site) {
			REX::WARN("console capture: no call to AddString found, names stay as placeholders");
			return;
		}
		auto& t = REL::GetTrampoline();
		g_origAddString = reinterpret_cast<AddString_t>(jmp ? t.write_jmp<5>(site, &AddStringThunk) : t.write_call<5>(site, &AddStringThunk));
		REX::INFO("console capture: {} at {:X} (Print + {:X}) hooked", jmp ? "jump" : "call", site, site - print);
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
		const void*   ptr = nullptr;   // the TESQuest (for the string hunt)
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
			{ "passenger", "passenger" }, { "cargo", "cargo" }, { "supply", "supply" }, { "survey", "survey" },
			{ "bountyspace", "shipbounty" }, { "piracy", "piracy" }, { "bounty", "bounty" }, { "hunt", "clear" },
			{ "rescue", "rescue" }, { "hack", "hack" }, { "sabotage", "sabotage" }, { "plantevidence", "evidence" },
			{ "smuggle", "smuggle" }, { "steal", "steal" },
		};
		for (const auto& [w, k] : kinds)
			if (l.find(w) != std::string::npos) return k;
		return "other";
	}

	bool g_huntNext = false;  // string hunt on two board missions after the next scan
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

	// ---- the hunt for the board text: readable strings reachable from a mission quest, with the path to them ----
	// (the text of the board is the log entry of the ready stage; where the game keeps it is not known yet)

	// a printable text at a_addr (at least 12 characters), or empty
	std::string ReadableAt(std::uintptr_t a_addr)
	{
		char buf[200];
		if (!ReadCode(a_addr, reinterpret_cast<std::uint8_t*>(buf), sizeof(buf) - 1)) return {};
		buf[sizeof(buf) - 1] = 0;
		std::size_t n = 0;
		for (; n < sizeof(buf) - 1 && buf[n]; ++n) {
			const unsigned char ch = static_cast<unsigned char>(buf[n]);
			if (ch < 0x20 && ch != '\n' && ch != '\t') return {};
		}
		if (n < 12) return {};
		std::string out(buf, n);
		for (auto& ch : out)
			if (ch == '\n' || ch == '\t') ch = ' ';
		return out;
	}

	void StringHunt(const Quest& q)
	{
		struct Node
		{
			std::uintptr_t addr;
			std::size_t    size;
			std::string    path;
			int            depth;
		};
		std::vector<Node>        queue{ { reinterpret_cast<std::uintptr_t>(q.ptr), 0x340, "q", 0 } };
		std::set<std::uintptr_t> seen{ reinterpret_cast<std::uintptr_t>(q.ptr) };
		const std::uintptr_t     base = REX::FModule::GetExecutingModule().GetBaseAddress();
		int                      lines = 0, nodes = 0;
		REX::INFO("string hunt {:08X} {} (stage {}):", q.id, q.edid, q.stage);
		for (std::size_t i = 0; i < queue.size() && nodes < 3000 && lines < 400; ++i) {
			const Node n = queue[i];
			std::vector<std::uint8_t> bytes(n.size);
			if (!ReadCode(n.addr, bytes.data(), bytes.size())) continue;
			++nodes;
			for (std::size_t off = 0; off + 8 <= n.size; off += 8) {
				std::uint64_t v;
				std::memcpy(&v, &bytes[off], 8);
				if (v < 0x10000 || v > 0x7FFFFFFFFFFFull) continue;
				if (v >= base && v < base + 0x10000000) continue;  // the game's code and tables (vtables)
				const std::string path = std::format("{}+{:X}", n.path, off);
				if (auto text = ReadableAt(v); !text.empty()) {
					REX::INFO("  {} -> \"{}\"", path, text);
					++lines;
					continue;
				}
				if (n.depth < 3 && seen.insert(v).second) queue.push_back({ v, std::size_t(n.depth == 0 ? 0x100 : 0x80), path, n.depth + 1 });
			}
		}
		REX::INFO("string hunt: {} blocks read, {} texts", nodes, lines);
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
                out.ptr = q;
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
			g_huntNext = true;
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

	std::string g_shipPlace;  // where the ship is, while the player is inside it
	std::string g_placeSystem;  // the star system of the player's place (or the ship's)

	std::string FormName(std::uint32_t a_id);

	std::string g_placeSystemKey;  // Key() of the editor ID of the player's star system location
	std::string g_placePlanet;  // the planet of the player's place (or the ship's)

	// the first parent of a location (itself included) with the given type keyword (lower case): its name
	std::string ParentOf(RE::BGSLocation* a_loc, const char* a_type)
	{
		for (int depth = 0; a_loc && depth < 10; ++depth) {
			for (auto* kw : a_loc->keywords) {
				const char* e = kw ? kw->GetFormEditorID() : nullptr;
				if (e && Lower(e) == a_type) {
					const char* n = a_loc->GetFullName();
					return n ? n : "";
				}
			}
			a_loc = a_loc->parentLocation.get();
		}
		return "";
	}

	struct PickupPlace
	{
		std::string name, system, planet, systemKey;  // systemKey: Key() of the system location's editor ID
	};

	// names compared without case, spaces and signs; "System" and "Location" left out ("AlphaCentauriSystemLocation")
	std::string Key(std::string a_s)
	{
		std::string out;
		for (char ch : a_s)
			if (std::isalnum(static_cast<unsigned char>(ch))) out += char(std::tolower(static_cast<unsigned char>(ch)));
		for (const char* cut : { "location", "system", "star" })
			if (auto at = out.find(cut); at != std::string::npos && at > 0) out.erase(at, std::strlen(cut));
		return out;
	}

	// the editor ID of the star system a location lies in
	std::string SystemKey(RE::BGSLocation* a_loc)
	{
		for (int depth = 0; a_loc && depth < 10; ++depth) {
			for (auto* kw : a_loc->keywords) {
				const char* e = kw ? kw->GetFormEditorID() : nullptr;
				if (e && Lower(e) == "loctypestarsystem") {
					const char* ed = a_loc->GetFormEditorID();
					return ed ? Key(ed) : "";
				}
			}
			a_loc = a_loc->parentLocation.get();
		}
		return "";
	}
	// every place that has a pickup keyword: keyword (lower case) -> places; read once from the game's locations
	std::map<std::string, std::vector<PickupPlace>> g_pickupPlaces;
	// star system name -> position in parsecs (Starfield.esm, STDT)
	std::map<std::string, std::array<float, 3>> g_starPos;
	bool g_pickupRead = false;

	const std::array<float, 3>* StarAt(const std::string& a_name, const std::string& a_key)
	{
		if (auto it = g_starPos.find(Key(a_name)); !a_name.empty() && it != g_starPos.end()) return &it->second;
		if (auto it = g_starPos.find(a_key); !a_key.empty() && it != g_starPos.end()) return &it->second;
		return nullptr;
	}
	const std::array<float, 3>* StarAt(const PickupPlace& a_p) { return StarAt(a_p.system, a_p.systemKey); }

	void ReadPickupPlaces()
	{
		if (g_pickupRead) return;
		g_pickupRead = true;
		std::set<std::string> wanted;
		for (const auto& [w, kw] : g_config.pickup) wanted.insert(kw);
		int seen = 0;
		std::vector<RE::BGSLocation*> locs;
		std::vector<std::pair<std::uint32_t, std::string>> starForms;  // in memory: form ID, editor ID
		if (auto* map = *reinterpret_cast<std::uint8_t**>(kAllForms.address())) {
			auto* lock = reinterpret_cast<RE::BSReadWriteLock*>(map + 0x30);
			lock->LockRead();
			const auto* entries = *reinterpret_cast<const std::uint8_t* const*>(map + 0x10);
			const auto  capacity = std::min<std::uint64_t>(*reinterpret_cast<const std::uint64_t*>(map + 0x18), 1ull << 26);
			auto        walk = [&]() {
                for (std::uint64_t i = 0; entries && i < capacity; ++i) {
                    const auto* e = entries + i * 0x18;
                    if (*reinterpret_cast<const std::int32_t*>(e + 0x10) == -1) continue;
                    auto* form = *reinterpret_cast<RE::TESForm* const*>(e + 8);
                    if (!form || *reinterpret_cast<const std::uint32_t*>(e) != form->GetFormID()) continue;
                    if (form->GetFormType() == RE::FormType::kLCTN) locs.push_back(static_cast<RE::BGSLocation*>(form));
                }
			};
			Guard("form table (locations)", walk);
			lock->UnlockRead();
		}
		auto scan = [&]() {
			for (auto* loc : locs) {
				++seen;
				const char* n = loc->GetFullName();
				if (!n || !*n) continue;
				for (auto* kw : loc->keywords) {
					const char* e = kw ? kw->GetFormEditorID() : nullptr;
					if (!e) continue;
					const auto k = Lower(e);
					if (!wanted.count(k)) continue;
					auto& v = g_pickupPlaces[k];
					if (std::none_of(v.begin(), v.end(), [&](const PickupPlace& p) { return p.name == n; }))
						v.push_back({ n, ParentOf(loc, "loctypestarsystem"), ParentOf(loc, "loctypeplanet"), SystemKey(loc) });
				}
			}
		};
		Guard("pickup places", scan);
		// the stars' positions: by the name in the game (the form's full name) and by the record's own name
		std::map<std::uint32_t, MB::StarPos> stars;
		std::string                          log;
		MB::ReadStars("Data\\Starfield.esm", stars, log);
		int shown = 0;
		for (const auto& [id, st] : stars) {
			const std::array<float, 3> p{ st.x, st.y, st.z };
			if (!st.name.empty()) g_starPos.emplace(Key(st.name), p);
			if (!st.edid.empty()) g_starPos.emplace(Key(st.edid), p);
			if (auto n = FormName(id); !n.empty()) g_starPos.emplace(Key(n), p);
			if (shown++ < 8) REX::INFO("  star {:06X} edid '{}' name '{}' at {:.2f} {:.2f} {:.2f} [{}]", id, st.edid, st.name, st.x, st.y, st.z, st.tags);
		}
		while (!log.empty() && log.back() == '\n') log.pop_back();
		REX::INFO("pickup places: {} locations read; {}; {} star names with positions", seen, log, g_starPos.size());
		for (const auto& [k, v] : g_pickupPlaces) {
			std::string list;
			for (const auto& p : v) list += std::format("{}{} ({}, {} / {}{})", list.empty() ? "" : ", ", p.name, p.planet, p.system, p.systemKey, StarAt(p) ? "" : ", no position");
			REX::INFO("  {}: {}", k, list);
		}
	}

	// the nearest place where a mission can be taken (the mission's own target left out): the player's planet first,
	// then the player's system, then the nearest system by the stars' positions
	std::string PickupList(const std::string& a_kw, const std::vector<std::pair<std::string, std::string>>& a_details)
	{
		ReadPickupPlaces();
		auto it = g_pickupPlaces.find(a_kw);
		if (it == g_pickupPlaces.end()) return "";
		const auto* here = StarAt(g_placeSystem, g_placeSystemKey);
		const PickupPlace* best = nullptr;
		double             bestD = 1e30;
		for (const auto& p : it->second) {
			if (std::any_of(a_details.begin(), a_details.end(), [&](const auto& d) { return d.second == p.name; })) continue;
			double d;
			if (!g_placeSystem.empty() && p.system == g_placeSystem) d = !g_placePlanet.empty() && p.planet == g_placePlanet ? 0.0 : 0.5;
			else {
				const auto* there = StarAt(p);
				if (!here || !there) d = 1e20;
				else {
					const double dx = (*here)[0] - (*there)[0], dy = (*here)[1] - (*there)[1], dz = (*here)[2] - (*there)[2];
					d = 1.0 + std::sqrt(dx * dx + dy * dy + dz * dz);
				}
			}
			if (d < bestD) bestD = d, best = &p;
		}
		if (!best) return "";
		static std::string lastLog;
		const auto line = std::format("nearest pick up for {}: {} ({}, {}), distance {}", a_kw, best->name, best->planet, best->system, bestD < 1e19 ? std::format("{:.2f} pc", std::max(0.0, bestD - 1.0)) : "unknown");
		if (line != lastLog) lastLog = line, REX::INFO("{}", line);
		return best->name;
	}

	void ReadPlace()
	{
		g_atPickup = false;
		g_placeName.clear();
		g_placeKeywords.clear();
		g_shipPlace.clear();
		g_placeSystem.clear();
		g_placePlanet.clear();
		g_placeSystemKey.clear();
		std::string chain;
		// the keywords of a location and its parents; the name of the first one
		auto add = [&](RE::BGSLocation* loc, std::string& a_name) {
			for (int depth = 0; loc && depth < 8; ++depth) {
				const char* n = loc->GetFullName();
				if (depth == 0) a_name = n ? n : "";
				chain += std::format(" > {:08X} '{}' [", loc->GetFormID(), n ? n : "");
				for (auto* kw : loc->keywords) {
					const char* e = kw ? kw->GetFormEditorID() : nullptr;
					if (!e) continue;
					chain += std::string(e) + " ";
					g_placeKeywords.insert(Lower(e));
				}
				chain += "]";
				if (g_placeSystem.empty() && g_placeKeywords.count("loctypestarsystem") && n) {
					g_placeSystem = n;
					const char* ed = loc->GetFormEditorID();
					g_placeSystemKey = ed ? Key(ed) : "";
				}
				if (g_placePlanet.empty() && g_placeKeywords.count("loctypeplanet") && n) g_placePlanet = n;
				loc = loc->parentLocation.get();
			}
		};
		auto walk = [&]() {
			auto* player = RE::PlayerCharacter::GetSingleton();
			add(player ? player->GetCurrentLocation() : nullptr, g_placeName);
			// inside the ship: where the ship is (landed or docked counts as being there, also for pickups)
			if (!player || !g_placeKeywords.count("loctypeshipinterior")) return;
			RE::TESObjectREFR* ship = player->GetSpaceship();
			if (!ship) return;
			const bool landed = ship->IsSpaceshipLanded(), docked = ship->IsSpaceshipDocked();
			RE::BGSLocation* at = ship->GetCurrentLocation();
			chain += std::format(" | ship {:08X} landed {} docked {}", ship->GetFormID(), int(landed), int(docked));
			if (landed || docked) add(at, g_shipPlace);
			else if (const char* n = at ? at->GetFullName() : nullptr) g_shipPlace = n;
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
	// ---- factions: from the mission's editor ID; the player's membership from the game's factions ----

	std::string GameText(const Quest& q);

	int FactionOf(const Quest& q)
	{
		const auto l = Lower(q.edid);
		for (int f = 1; f < 7; ++f)
			for (const auto& tag : g_config.factionTags[f])
				for (std::size_t p = l.find(tag); p != std::string::npos; p = l.find(tag, p + 1)) {
					const std::size_t e = p + tag.size();
					if (e >= l.size() || l[e] == '_' || std::isdigit(static_cast<unsigned char>(l[e]))) return f;
				}
		// the first line of the mission's text names its sender ("Tracker's Alliance Contract", "United Colonies SysDef")
		const auto text = GameText(q);
		const auto line = Lower(text.substr(0, text.find('\n')));
		if (line.size() < text.size() && line.size() <= 60)
			for (int f = 1; f < 7; ++f)
				for (const auto& w : g_config.senderWords[f])
					if (line.find(w) != std::string::npos) return f;
		return 0;
	}

	bool g_member[7] = { true, true, true, true, true, true, true };

	// once per refresh: is the player in one of the factions named for each (by editor ID)?
	void ReadMembership()
	{
		static std::vector<std::pair<std::string, RE::TESFaction*>> factions;  // the game's factions (read once)
		static bool read = false;
		if (!read) {
			read = true;
			// the game keeps no editor IDs of factions in memory: they come from Starfield.esm (form ID -> editor ID)
			std::map<std::uint32_t, std::string> ids;
			std::string                          log;
			MB::ReadEditorIds("Data\\Starfield.esm", "FACT", ids, log);
			while (!log.empty() && log.back() == '\n') log.pop_back();
			REX::INFO("factions: {}", log);
			for (const auto& [id, ed] : ids) {
				const auto l = Lower(ed);
				bool       wanted = false;
				for (int f = 1; f < 7; ++f)
					for (const auto& tag : g_config.memberTags[f]) wanted = wanted || l == tag;
				if (!wanted) continue;
				auto* form = RE::TESForm::LookupByID(id);
				if (form && form->GetFormType() == RE::FormType::kFACT) factions.emplace_back(l, static_cast<RE::TESFaction*>(form));
			}
			std::string names;
			for (const auto& [ed, form] : factions) names += " " + ed;
			REX::INFO("factions: {} to ask:{}", factions.size(), names);
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;
		// once: the factions the player's base record has from the start, with their ranks (Ryujin: the game says
		// "member" although Michael never joined)
		static bool baseLogged = false;
		if (!baseLogged) {
			baseLogged = true;
			std::string list;
			auto        read = [&]() {
                if (auto* npc = player->GetNPC())
                    for (const auto& fr : npc->factions) {
                        const auto id = fr.faction ? fr.faction->GetFormID() : 0u;
                        std::string name;
                        for (const auto& [ed, form] : factions)
                            if (form == fr.faction) name = ed;
                        list += std::format(" {:08X}{}{}={}", id, name.empty() ? "" : ":", name, int(fr.rank));
                    }
			};
			Guard("base factions", read);
			REX::INFO("player base factions:{}", list.empty() ? " none" : list);
		}
		static std::string last;
		std::string        log;
		for (int f = 1; f < 7; ++f) {
			int  known = 0;
			bool in = false;
			std::string names;
			for (const auto& [ed, form] : factions) {
				if (std::none_of(g_config.memberTags[f].begin(), g_config.memberTags[f].end(), [&](const std::string& tag) { return ed == tag; })) continue;
				++known;
				bool yes = false;
				auto ask = [&]() { yes = player->IsInFaction(form); };
				Guard("faction", ask);
				if (yes) in = true, names += (names.empty() ? "" : ",") + ed;
			}
			// no faction found to ask: the missions stay (a mod or another game version may name them otherwise)
			// the joining quest done: started and not active any more (the phone's list not here yet: not a member yet)
			std::string qlog;
			bool        done = g_config.memberQuests[f].empty();
			int         found = 0;
			for (const auto& want : g_config.memberQuests[f])
				for (const auto& q : g_quests)
					if (Lower(q.edid) == want) {
						++found;
						const bool active = g_playerQuests.count(q.id) != 0;
						done = done || (q.stage > 0 && !active && !g_playerQuests.empty());
						qlog += std::format(" {} stage {}{}", q.edid, q.stage, active ? " active" : g_playerQuests.empty() ? " (no quest list yet)" : "");
					}
			if (!g_config.memberQuests[f].empty() && found == 0) done = true, qlog = " quest line not found";
			if (!qlog.empty()) names += (names.empty() ? "" : ";") + qlog;
			g_member[f] = !g_config.requireMember || known == 0 || (in && done);
			log += std::format(" {}={}({} of {}{}{})", f, int(g_member[f]), int(in), known, names.empty() ? "" : ": ", names);
		}
		if (log != last) last = log, REX::INFO("membership:{}", log);
	}

	std::set<std::uint32_t> g_acceptedHere;  // missions taken from this board (their accept stage may be 100: DLC bounties)

	int State(const Quest& q)
	{
		if (InLog(q)) return 1;
		if (g_acceptedHere.count(q.id) && q.running() && q.stage >= g_config.acceptStage_) return 1;
		if (!q.running()) return 2;
		if (q.stage >= g_config.readyStage && q.stage < g_config.acceptStage_) {
			if (!q.filled) return 2;
			if (!g_member[FactionOf(q)]) return 2;  // a faction's mission for its members only
			const auto kw = PickupKeyword(q);
			return !kw.empty() && !g_placeKeywords.count(kw) ? 3 : 0;  // 3: on the board, but only to be taken at a pickup place
		}
		if (q.stage >= g_config.acceptStage_ && q.stage < 100) return 1;
		return 2;
	}

	// ---- names: what the game filled into <Alias=...> of a mission, read from "sqv <quest>" ----
	//
	// 0.1.4: sqv prints a moment after the command (not while it runs), through ConsoleLog::Print, e.g.
	//   - 8 Aliases for quest 'MB_Bounty01Far' (00002C1C)-
	//   LOC 'TargetPlanetLocation'-> 'SAlphaTirna_PTirnaVIII_MTirnaVIII-c' (0001A733)
	//   REF 'PrimaryRef'-> '' (FF0BC40E)
	//   RewardAmountGlobalActual const = MissionBoardBounty01RewardActual (0006BAD6)
	// so the app asks for every mission, reads what came in a little later, and looks up the form IDs for names.

	struct Filled
	{
		std::map<std::string, std::uint32_t> aliases;  // alias name -> form ID of what fills it
		std::uint32_t                        reward = 0;  // the global with the reward
	};
	std::map<std::uint32_t, Filled> g_filled;  // per quest
	std::set<std::uint32_t>         g_sqvAsked;  // asked since the app opened

	// the hex number in the last "( ... )" of a line
	bool LastParenHex(const std::string& a_line, std::uint32_t& a_out)
	{
		const auto close = a_line.rfind(')');
		const auto open = close == std::string::npos ? close : a_line.rfind('(', close);
		if (open == std::string::npos || close - open != 9) return false;
		char* end = nullptr;
		a_out = std::uint32_t(std::strtoul(a_line.substr(open + 1, 8).c_str(), &end, 16));
		return end && *end == 0;
	}

	void ParseLate()
	{
		std::string text;
		{
			std::lock_guard lk(g_lateLock);
			text.swap(g_late);
		}
		if (text.empty()) return;
		std::uint32_t      cur = 0;
		int                n = 0;
		std::stringstream  ss(text);
		for (std::string line; std::getline(ss, line);) {
			line = Trim(line);
			std::uint32_t id = 0;
			if (line.find("Aliases for quest") != std::string::npos || line.find(" on quest ") != std::string::npos) {
				if (LastParenHex(line, id)) cur = id;
				continue;
			}
			if (!cur) continue;
			if (line.rfind("RewardAmountGlobalActual", 0) == 0) {
				if (LastParenHex(line, id)) g_filled[cur].reward = id;
				continue;
			}
			if ((line.rfind("LOC '", 0) == 0 || line.rfind("REF '", 0) == 0) && LastParenHex(line, id)) {
				const auto e = line.find('\'', 5);
				if (e == std::string::npos) continue;
				g_filled[cur].aliases[line.substr(5, e - 5)] = id;
				++n;
			}
		}
		REX::INFO("names: {} alias fills read from {} chars of console text ({} quests known)", n, text.size(), g_filled.size());
	}

	// asks the game for the fills of every mission not asked yet since the app opened
	void RequestNames()
	{
		if (!g_origPrint && !g_origAddString) return;
		int asked = 0;
		for (const auto& q : g_candidates) {
			if (q.name.find("<Alias=") == std::string::npos || g_sqvAsked.count(q.id)) continue;
			const int st = State(q);
			if (st == 2) continue;
			if (!asked++) {
				// a batch still on its way (asked a moment ago) keeps its text: only a new start clears it
				if (NowMs() > g_lateUntil.load()) {
					std::lock_guard lk(g_lateLock);
					g_late.clear();
				}
				g_lateUntil = NowMs() + 4000;
			}
			g_sqvAsked.insert(q.id);
			RunConsole(std::format("sqv {:08X}", q.id));
		}
		if (asked && HAS(SetTimer)) {
			g_api->SetTimer(g_app, "names1", 700, 0);
			g_api->SetTimer(g_app, "names2", 2500, 0);
		}
	}

	std::string FormName(std::uint32_t a_id)
	{
		std::string out;
		auto        get = [&]() {
            auto* form = RE::TESForm::LookupByID(a_id);
            if (!form) return;
            if (auto* ref = form->AsReference()) {
                const char* n = ref->GetDisplayFullName();
                if ((!n || !*n) && ref->GetBaseObject()) {
                    auto* full = starfield_cast<RE::TESFullName*>(ref->GetBaseObject().get());
                    n = full ? full->GetFullName() : nullptr;
                }
                out = n ? n : "";
                return;
            }
            auto*       full = starfield_cast<RE::TESFullName*>(form);
            const char* n = full ? full->GetFullName() : nullptr;
            out = n ? n : "";
		};
		Guard("name", get);
		return out;
	}

	std::string Credits(float a_v)
	{
		std::string d = std::to_string(std::max(0, int(std::lround(a_v))));
		for (int i = int(d.size()) - 3; i > 0; i -= 3) d.insert(std::size_t(i), ".");
		return d + " cr";
	}

	// the role of an alias in the texts: target, planet, system, place
	const char* AliasRole(const std::string& a_alias)
	{
		if (a_alias == "PrimaryRef") return "target";
		if (a_alias == "TargetPlanetLocation") return "planet";
		if (a_alias == "TargetSystemLocation" || a_alias == "PlayerStarSystemLocation") return "system";
		if (a_alias == "TargetLocation") return "place";
		return nullptr;
	}

	const char* RoleLabel(const std::string& a_role)
	{
		if (a_role == "target") return MB::Tr("Target", "Ziel");
		if (a_role == "planet") return MB::Tr("Planet", "Planet");
		if (a_role == "system") return MB::Tr("System", "System");
		if (a_role == "place") return MB::Tr("Location", "Ort");
		return nullptr;
	}

	std::map<std::string, std::string> g_roles;  // of the quest FilledTitle filled last (for ShortText)

	// the name with every <Alias=X> filled in (or [X] when unknown); a_details gets label / value per alias and the reward
	std::string FilledTitle(const Quest& q, std::vector<std::pair<std::string, std::string>>* a_details)
	{
		std::string s = q.name.empty() ? q.edid : q.name;
		const auto  it = g_filled.find(q.id);
		if (a_details) g_roles.clear();
		for (std::size_t p; (p = s.find("<Alias=")) != std::string::npos;) {
			const auto end = s.find('>', p);
			if (end == std::string::npos) break;
			const std::string alias = s.substr(p + 7, end - p - 7);
			std::string       value;
			if (it != g_filled.end())
				if (auto a = it->second.aliases.find(alias); a != it->second.aliases.end()) value = FormName(a->second);
			if (a_details && !value.empty()) {
				const char* role = AliasRole(alias);
				if (role) g_roles[role] = value;
				a_details->emplace_back(role ? RoleLabel(role) : alias.c_str(), value);
			}
			s.replace(p, end - p + 1, value.empty() ? "[" + alias + "]" : value);
		}
		if (a_details && it != g_filled.end() && it->second.reward) {
			float v = -1;
			auto  get = [&]() {
                if (auto* g = RE::TESForm::LookupByID<RE::TESGlobal>(it->second.reward)) v = g->GetValue();
			};
			Guard("reward", get);
			if (v >= 0) a_details->emplace_back(MB::Tr("Reward", "Belohnung"), Credits(v));
		}
		return s;
	}

	void LogCandidates()
	{
		REX::INFO("mission candidates ({}):", g_candidates.size());
		for (const auto& q : g_candidates)
			REX::INFO("  {:08X} {:<40} stage {:3} {} {} {} {} {} name '{}'", q.id, q.edid, q.stage, q.running() ? "RUN" : "---", q.filled ? "FILLED" : "      ",
				InLog(q) ? "LOG" : "   ", State(q) == 0 ? "BOARD" : State(q) == 1 ? "ACCEPTED" : State(q) == 3 ? "PICKUP" : "", Kind(q.edid), q.name);
	}

	// ---- pages ----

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
	// (the names are drawn by core/board.cpp)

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

	// ---- the drawn board (Entwurf v2) ----

	MB::Board g_board;
	bool      g_pageShown = false;  // the canvas page was sent since the app opened

	// ---- the game's own mission texts (Starfield.esm + the string tables), read once on a thread of our own ----

	std::mutex                                  g_textLock;
	std::map<std::uint32_t, MB::QuestTextIds>   g_textIds;      // per quest form ID (Starfield.esm forms only)
	std::set<std::uint32_t>                     g_textAsked;    // looked up in the plugin already
	MB::StringTables                            g_strings;
	std::string                                 g_stringsLang;  // "en" / "de" of g_strings
	std::atomic<bool>                           g_textBusy{ false };
	bool                                        g_textLogged = false;

	// texts of missions from Bethesda's own creations (SFBGS003_MB_EliteBounty...: the plugin SFBGS003.esm), per runtime form ID
	std::map<std::uint32_t, MB::QuestTextIds>   g_dlcTextIds;
	std::map<std::string, MB::StringTables>     g_dlcStrings;  // per plugin name (lower case), in g_stringsLang
	std::map<std::uint32_t, std::string>        g_dlcPlugin;   // runtime form ID -> plugin name (lower case)

	// the plugin of a creation's mission from its editor ID ("SFBGS003_MB_..." -> "sfbgs003"); empty if none
	std::string DlcPlugin(const Quest& q)
	{
		const auto l = Lower(q.edid);
		if (l.rfind("sfbgs", 0) != 0) return {};
		const auto us = l.find('_');
		return us == std::string::npos ? std::string() : l.substr(0, us);
	}

	void EnsureTexts()
	{
		if (g_textBusy.load()) return;
		const std::string lang = MB::German() ? "de" : "en";
		// State() is asked before the lock: it reads the texts itself (FactionOf -> GameText), and the lock is not
		// recursive (0.3.5 crashed here)
		std::vector<const Quest*> open;
		for (const auto& q : g_candidates)
			if (((q.id >> 24) == 0 || !DlcPlugin(q).empty()) && State(q) != 2) open.push_back(&q);
		std::set<std::uint32_t>                                     want;
		std::map<std::string, std::map<std::uint32_t, std::uint32_t>> dlc;  // plugin -> local ID -> runtime ID
		bool                                                        newLang = false;
		{
			std::lock_guard lk(g_textLock);
			for (const auto* q : open) {
				if (g_textAsked.count(q->id)) continue;
				g_textAsked.insert(q->id);
				if ((q->id >> 24) == 0) want.insert(q->id & 0x00FFFFFF);
				else {
					// a light (FE) plugin keeps 12 bits of its own, a medium (FD) one 16
					const std::uint32_t local = (q->id >> 24) == 0xFE ? (q->id & 0xFFF) : (q->id & 0xFFFF);
					dlc[DlcPlugin(*q)][local] = q->id;
					g_dlcPlugin[q->id] = DlcPlugin(*q);
				}
			}
			newLang = g_stringsLang != lang;
			if (want.empty() && dlc.empty() && !newLang) return;
		}
		if (newLang) {
			// all creations' strings again in the new language
			std::lock_guard lk(g_textLock);
			for (const auto& [id, pl] : g_dlcPlugin) dlc[pl];
		}
		g_textBusy = true;
		std::thread([want, dlc, lang, newLang]() {
			std::string                               log;
			std::map<std::uint32_t, MB::QuestTextIds> ids;
			if (!want.empty()) MB::ReadQuestTexts("Data\\Starfield.esm", want, ids, log);
			MB::StringTables strings;
			if (newLang) {
				strings.Load("Data\\Starfield - Localization.ba2", "Data\\Strings", "starfield_" + lang, log);
				if (!strings.Loaded() && lang != "en") strings.Load("Data\\Starfield - Localization.ba2", "Data\\Strings", "starfield_en", log);
			}
			std::map<std::uint32_t, MB::QuestTextIds> dlcIds;
			std::map<std::string, MB::StringTables>   dlcStrings;
			for (const auto& [pl, locals] : dlc) {
				const std::string upper = [&] { std::string u = pl; for (auto& ch : u) ch = char(std::toupper(static_cast<unsigned char>(ch))); return u; }();
				if (!locals.empty()) {
					std::set<std::uint32_t>                   l;
					std::map<std::uint32_t, MB::QuestTextIds> got;
					for (const auto& [loc, rt] : locals) l.insert(loc);
					MB::ReadQuestTexts("Data\\" + upper + ".esm", l, got, log);
					for (auto& [loc, t] : got)
						if (auto it = locals.find(loc & 0xFFFF); it != locals.end()) dlcIds[it->second] = std::move(t);
						else if (auto it2 = locals.find(loc & 0xFFF); it2 != locals.end()) dlcIds[it2->second] = std::move(t);
				}
				// the creation's strings: in its own archive or loose
				MB::StringTables st;
				for (const char* ba2 : { " - Localization.ba2", " - Main.ba2" }) {
					st.Load("Data\\" + upper + ba2, "Data\\Strings", pl + "_" + lang, log);
					if (!st.Loaded() && lang != "en") st.Load("Data\\" + upper + ba2, "Data\\Strings", pl + "_en", log);
					if (st.Loaded()) break;
				}
				if (st.Loaded()) dlcStrings[pl] = std::move(st);
			}
			{
				std::lock_guard lk(g_textLock);
				for (auto& [id, t] : ids) g_textIds[id] = std::move(t);
				for (auto& [id, t] : dlcIds) g_dlcTextIds[id] = std::move(t);
				for (auto& [pl, st] : dlcStrings) g_dlcStrings[pl] = std::move(st);
				for (const auto& [rt, pl] : g_dlcPlugin) {
					const auto it = g_dlcTextIds.find(rt);
					const auto st = g_dlcStrings.find(pl);
					if (it == g_dlcTextIds.end()) {
						log += std::format("{:08X} ({}): no texts\n", rt, pl);
						continue;
					}
					const auto& t = it->second;
					auto        get = [&](std::uint32_t a_id) { return st == g_dlcStrings.end() || !a_id ? std::string("-") : "'" + st->second.Get(a_id) + "'"; };
					log += std::format("{:08X} ({}): summary {:08X} {} | ready stage {} log {:08X} {} | {} detail rows", rt, pl, t.summary, get(t.summary),
						t.readyStage, t.readyLog, get(t.readyLog), t.details.size());
					for (const auto& dt : t.details) log += std::format(" [{:08X} {} / {:08X} {}]", dt[0], get(dt[0]), dt[1], get(dt[1]));
					log += "\n";
				}
				if (newLang) g_strings = std::move(strings), g_stringsLang = lang;
			}
			REX::INFO("game texts ({}):\n{}", lang, log);
			g_textBusy = false;
			if (g_api && HAS(SetTimer)) g_api->SetTimer(g_app, "texts", 10, 0);  // back on the game's thread
		}).detach();
	}

	// the text IDs and strings of a mission (Starfield.esm or a creation); false if not known yet (call under g_textLock)
	bool TextsOf(const Quest& q, const MB::QuestTextIds*& a_ids, const MB::StringTables*& a_strings)
	{
		if ((q.id >> 24) == 0) {
			const auto it = g_textIds.find(q.id & 0x00FFFFFF);
			if (it == g_textIds.end() || !g_strings.Loaded()) return false;
			a_ids = &it->second, a_strings = &g_strings;
			return true;
		}
		const auto it = g_dlcTextIds.find(q.id);
		const auto pl = g_dlcPlugin.find(q.id);
		if (it == g_dlcTextIds.end() || pl == g_dlcPlugin.end()) return false;
		const auto st = g_dlcStrings.find(pl->second);
		if (st == g_dlcStrings.end() || !st->second.Loaded()) return false;
		a_ids = &it->second, a_strings = &st->second;
		return true;
	}

	// a value of the player's ship (actor value by editor ID); -1 if there is no ship or no such value
	float ShipValue(const char* a_av)
	{
		float v = -1;
		auto  get = [&]() {
            auto* player = RE::PlayerCharacter::GetSingleton();
            RE::TESObjectREFR* ship = player ? player->GetSpaceship() : nullptr;
            auto* av = RE::TESForm::LookupByEditorID<RE::ActorValueInfo>(a_av);
            if (ship && av) v = ship->GetActorValue(*av);
		};
		Guard("ship value", get);
		return v;
	}

	// the weight of the ship's cargo: the inventory list's cached weight (-1 if unknown)
	float ShipCargoWeight()
	{
		float v = -1;
		auto  get = [&]() {
            auto* player = RE::PlayerCharacter::GetSingleton();
            RE::TESObjectREFR* ship = player ? player->GetSpaceship() : nullptr;
            if (!ship) return;
            auto list = ship->inventoryList.LockRead();
            if (*list) v = (*list)->cachedWeight;
		};
		Guard("ship cargo", get);
		return v;
	}

	// once: the ship's values for passengers, crew and cargo to the log (to find what the game's board shows)
	void LogShipValues()
	{
		static bool done = false;
		if (done) return;
		std::vector<RE::ActorValueInfo*> avs;
		if (auto* map = *reinterpret_cast<std::uint8_t**>(kAllForms.address())) {
			auto* lock = reinterpret_cast<RE::BSReadWriteLock*>(map + 0x30);
			lock->LockRead();
			const auto* entries = *reinterpret_cast<const std::uint8_t* const*>(map + 0x10);
			const auto  capacity = std::min<std::uint64_t>(*reinterpret_cast<const std::uint64_t*>(map + 0x18), 1ull << 26);
			auto        walk = [&]() {
                for (std::uint64_t i = 0; entries && i < capacity; ++i) {
                    const auto* e = entries + i * 0x18;
                    if (*reinterpret_cast<const std::int32_t*>(e + 0x10) == -1) continue;
                    auto* form = *reinterpret_cast<RE::TESForm* const*>(e + 8);
                    if (!form || *reinterpret_cast<const std::uint32_t*>(e) != form->GetFormID()) continue;
                    if (form->GetFormType() == RE::FormType::kAVIF) avs.push_back(static_cast<RE::ActorValueInfo*>(form));
                }
			};
			Guard("form table (actor values)", walk);
			lock->UnlockRead();
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		RE::TESObjectREFR* ship = player ? player->GetSpaceship() : nullptr;
		if (!ship) return;
		done = true;
		std::string out;
		auto        read = [&]() {
            for (auto* av : avs) {
                const char* e = av->GetFormEditorID();
                if (!e) continue;
                const auto l = Lower(e);
                if (l.find("passenger") == std::string::npos && l.find("crew") == std::string::npos && l.find("cargo") == std::string::npos && l.find("weight") == std::string::npos) continue;
                out += std::format(" {}={}", e, ship->GetActorValue(*av));
            }
		};
		Guard("ship values", read);
		REX::INFO("ship {:08X} values ({} actor values):{} | inventory weight {}", ship->GetFormID(), avs.size(), out, ShipCargoWeight());
	}

	// <Alias=X> / <Alias.ShortName=X> with what fills alias X, <Global=X> with the value of global X
	std::string FillTags(const Quest& q, std::string s)
	{
		const auto it = g_filled.find(q.id);
		for (std::size_t p = 0; (p = s.find('<', p)) != std::string::npos;) {
			const auto end = s.find('>', p);
			const auto eq = s.find('=', p);
			if (end == std::string::npos) break;
			if (eq == std::string::npos || eq > end) {
				++p;
				continue;
			}
			const std::string kind = s.substr(p + 1, eq - p - 1), name = s.substr(eq + 1, end - eq - 1);
			std::string       value;
			if (kind.rfind("Alias", 0) == 0) {
				if (it != g_filled.end())
					if (auto a = it->second.aliases.find(name); a != it->second.aliases.end()) value = FormName(a->second);
			} else if (kind == "Global") {
				float v = -1;
				auto  get = [&]() {
                    if (auto* g = RE::TESForm::LookupByEditorID<RE::TESGlobal>(name)) v = g->GetValue();
				};
				Guard("global", get);
				// the game's board sets the passenger space only when its terminal is opened: the ship's own value
				// the same for the cargo space: each kind of cargo mission has globals of its own, set only for the
				// missions the terminal showed
				if (name.find("CargoSpaceTotal") != std::string::npos) {
					LogShipValues();
					if (const float sv = ShipValue("CarryWeight"); sv > 0) v = sv;
				} else if (name.find("CargoSpaceCurrent") != std::string::npos) {
					LogShipValues();
					if (const float sv = ShipCargoWeight(); sv >= 0) v = sv;
				}
				if (name.ends_with("PlayerPassengerSpaceTotal")) {
					LogShipValues();
					if (const float sv = ShipValue("SpaceshipPassengerSlots"); sv >= 0) v = sv;
				}
				if (v >= 0) {
					value = Credits(v);
					value.resize(value.size() - 3);  // the number without " cr"
				}
			}
			if (value.empty()) value = "[" + name + "]";
			s.replace(p, end - p + 1, value);
			p += value.size();
		}
		return s;
	}

	// the game's board text of a mission (its summary, else the log entry of its ready stage); empty if not known
	std::string GameText(const Quest& q)
	{
		std::lock_guard          lk(g_textLock);
		const MB::QuestTextIds*  t0 = nullptr;
		const MB::StringTables*  st = nullptr;
		if (!TextsOf(q, t0, st)) return {};
		std::string text = t0->summary ? st->Get(t0->summary) : "";
		if (text.empty() && t0->readyLog) text = st->Get(t0->readyLog);
		if (!g_textLogged) {
			g_textLogged = true;
			int n = 0;
			for (const auto& [id, t] : g_textIds) {
				if (n++ >= 8) break;
				std::string details;
				for (const auto& dt : t.details) details += std::format(" | {} / {} / {}", g_strings.Get(dt[0]), g_strings.Get(dt[1]), g_strings.Get(dt[2]));
				REX::INFO("text {:08X}: summary '{}' / ready stage {} log '{}'{}", id, g_strings.Get(t.summary), t.readyStage, g_strings.Get(t.readyLog), details);
			}
		}
		return text.empty() ? text : FillTags(q, text);
	}

	// the game's detail rows of a mission (title, value with its placeholders filled); empty if not known
	std::vector<std::pair<std::string, std::string>> GameDetails(const Quest& q)
	{
		std::vector<std::pair<std::string, std::string>> out;
		std::lock_guard          lk(g_textLock);
		const MB::QuestTextIds*  t0 = nullptr;
		const MB::StringTables*  st = nullptr;
		if (!TextsOf(q, t0, st)) return out;
		for (const auto& dt : t0->details) {
			const std::string title = st->Get(dt[0]), value = st->Get(dt[1]);
			if (title.empty() || value.empty()) continue;
			out.emplace_back(title, FillTags(q, value));
		}
		return out;
	}

	// a short text from the kind of mission and what the game filled in (until the game's own text can be read)
	std::string ShortText(const std::string& a_kind)
	{
		auto get = [](const char* k) { auto it = g_roles.find(k); return it == g_roles.end() ? std::string() : it->second; };
		const std::string target = get("target"), planet = !get("planet").empty() ? get("planet") : get("place"), system = get("system");
		const std::string where = !planet.empty() ? planet : system;
		const bool        de = MB::German();
		if (a_kind == "bounty") {
			if (target.empty()) return "";
			return de ? std::format("Auf {} ist ein Kopfgeld ausgesetzt. Finde das Ziel{} und schalte es aus.", target, where.empty() ? "" : " auf " + where)
			          : std::format("There is a bounty on {}. Track the target down{} and take it out.", target, where.empty() ? "" : " on " + where);
		}
		if (a_kind == "shipbounty" || a_kind == "piracy") {
			if (target.empty()) return "";
			return de ? std::format("Spür das Schiff {}{} auf und zerstör es.", target, system.empty() ? "" : " im System " + system)
			          : std::format("Hunt down the ship {}{} and destroy it.", target, system.empty() ? "" : " in the " + system + " system");
		}
		if (a_kind == "passenger")
			return de ? std::format("Bring {} sicher{}. Die Passagiere kommen beim Annehmen an Bord.", target.empty() ? "die Passagiere" : target, where.empty() ? " ans Ziel" : " nach " + where)
			          : std::format("Take {} safely{}. The passengers come aboard when you accept.", target.empty() ? "the passengers" : target, where.empty() ? " to their destination" : " to " + where);
		if (a_kind == "cargo")
			return de ? std::format("Liefere {}{}. Die Ladung kommt beim Annehmen ins Frachtmodul deines Schiffs.", target.empty() ? "die Fracht" : target, where.empty() ? "" : " nach " + where)
			          : std::format("Deliver {}{}. The cargo goes into your ship's hold when you accept.", target.empty() ? "the cargo" : target, where.empty() ? "" : " to " + where);
		if (a_kind == "supply")
			return de ? std::format("Beschaffe {} und liefere es ab.", target.empty() ? "die verlangten Rohstoffe" : target)
			          : std::format("Get {} and deliver it.", target.empty() ? "the requested resources" : target);
		if (a_kind == "survey")
			return de ? std::format("Scanne {} vollständig.", where.empty() ? "den Planeten" : where) : std::format("Fully survey {}.", where.empty() ? "the planet" : where);
		if (a_kind == "clear")
			return de ? std::format("Säubere {} von Feinden.", where.empty() ? "den Ort" : where) : std::format("Clear {} of enemies.", where.empty() ? "the location" : where);
		if (a_kind == "rescue")
			return de ? std::format("Rette {}{}.", target.empty() ? "die Geiseln" : target, where.empty() ? "" : " auf " + where)
			          : std::format("Rescue {}{}.", target.empty() ? "the hostages" : target, where.empty() ? "" : " on " + where);
		return "";
	}

	MB::BoardData BuildData()
	{
		MB::BoardData d;
		d.place = QueryText("place");
		if (d.place.empty()) d.place = g_placeName;
		d.system = QueryText("system");
		if (!g_shipPlace.empty()) {
			const std::string sys = d.system;
			d.system = g_shipPlace;
			if (!sys.empty() && sys != "—" && sys != "-" && sys != g_shipPlace) d.system += " · " + sys;
		}
		d.date = QueryText("date");
		{
			// the phone's date may end in its clock ("Oct 1, 2330 08:44"): the date alone; the clock under it is the
			// universal time from the game's hours
			std::string phoneTime;
			if (const auto sp = d.date.rfind(' '); sp != std::string::npos && d.date.find(':', sp) != std::string::npos)
				phoneTime = d.date.substr(sp + 1), d.date = Trim(d.date.substr(0, sp));
			const std::string gh = QueryText("game_hours");
			if (!gh.empty()) {
				const double hours = std::atof(gh.c_str());
				const double day = std::fmod(std::max(0.0, hours), 24.0);
				const int    hh = int(day), mm = int((day - hh) * 60.0);
				d.time = std::format("{:02}:{:02} UTC", hh, mm);
			}
			static int logged = 0;
			if (logged < 3 && !gh.empty()) {
				++logged;
				REX::INFO("clock: phone '{}' (date '{}'), game hours {} -> {}", phoneTime, d.date, gh, d.time);
			}
		}
		d.version = kVersion;
		d.fault = g_fault;
		d.bottomMargin = g_config.bottomMargin;
		std::string here;
		for (const auto& [w, kw] : g_config.pickup)
			if (g_placeKeywords.count(kw)) here += std::string(here.empty() ? "" : ", ") + (w == "cargo" ? MB::Tr("cargo", "Fracht") : w == "passenger" ? MB::Tr("passengers", "Passagiere") : w == "smuggle" ? MB::Tr("contraband", "Schmuggelware") : w.c_str());
		d.atPickup = !here.empty();
		d.pickupNote = here.empty() ? MB::Tr("No cargo or passengers to pick up here", "Hier gibt es keine Fracht und keine Passagiere zum Abholen")
		                             : MB::Tr("Pick up location for: ", "Abholort für: ") + here;
		for (const auto& q : g_candidates) {
			const int st = State(q);
			if (st == 2) continue;
			MB::Mission m;
			m.id = q.id;
			m.title = FilledTitle(q, &m.details);
			m.kind = Kind(q.edid);
			m.edid = q.edid;
			m.faction = FactionOf(q);
			m.category = Category(q);
			m.state = st;
			m.stage = q.stage;
			if (auto rows = GameDetails(q); !rows.empty()) {
				// the game's rows, then our reward (the game shows it elsewhere on its board)
				const std::string reward = MB::Tr("Reward", "Belohnung");
				for (const auto& [k, v] : m.details)
					if (k == reward) rows.emplace_back(k, v);
				m.details = std::move(rows);
			}
			m.description = GameText(q);
			if (m.description.empty()) m.description = ShortText(m.kind);
			if (st == 0 && !PickupKeyword(q).empty()) {
				// at a pick up location: this place is it
				const std::string here = !g_shipPlace.empty() ? g_shipPlace : g_placeName;
				if (!here.empty()) m.details.insert(m.details.begin(), { MB::Tr("Pick Up Location", "Abholort"), here });
			}
			if (st == 3) {
				m.pickup = PickupList(PickupKeyword(q), m.details);
				if (!m.pickup.empty()) m.details.insert(m.details.begin(), { MB::Tr("Pick Up Location", "Abholort"), m.pickup });
			}
			d.missions.push_back(std::move(m));
		}
		return d;
	}

	// the canvas page fills the phone's screen under the status bar; its size follows PhoneTest.ini the way the phone
	// works it out (as Fleet Link and Squad Link: 636 x 566 on the test phone)
	void CanvasSize(int& a_w, int& a_h)
	{
		int   rotate = 0;
		float aspect = 1.0f, inset[4] = { 0, 0, 0, 0 };
		if (std::ifstream in{ kPhoneIni }) {
			static constexpr const char* kInsets[4] = { "screen_inset_left=", "screen_inset_top=", "screen_inset_right=", "screen_inset_bottom=" };
			for (std::string line; std::getline(in, line);) {
				line = Trim(line);
				if (line.rfind("screen_rotate=", 0) == 0) rotate = std::atoi(line.c_str() + 14);
				else if (line.rfind("screen_aspect=", 0) == 0) aspect = float(std::atof(line.c_str() + 14));
				for (int k = 0; k < 4; ++k) {
					const std::size_t n = std::strlen(kInsets[k]);
					if (line.rfind(kInsets[k], 0) == 0) inset[k] = std::clamp(float(std::atof(line.c_str() + n)), 0.0f, 0.45f);
				}
			}
		}
		aspect = std::clamp(aspect, 0.2f, 5.0f);
		rotate = ((rotate % 360) + 360) % 360 / 90 * 90;
		const bool sideways = rotate == 90 || rotate == 270;
		const int  cw = sideways ? 1332 : 756;
		const int  ch = std::max(16, int(std::lround(float(cw) * aspect)));
		const int  ix = std::clamp(int(float(cw) * inset[0]), 0, cw - 16), iy = std::clamp(int(float(ch) * inset[1]), 0, ch - 16);
		const int  iw = std::max(16, cw - ix - int(float(cw) * inset[2])), ih = std::max(16, ch - iy - int(float(ch) * inset[3]));
		const float H = float(ih);
		const int   statusBottom = int(H * 0.018f) + int(std::max(14.0f, H * 0.04f) * 1.45f) + 1;
		a_w = iw;
		a_h = std::max(16, ih - statusBottom);
		(void)iy;
	}

	// draws the board and shows it
	MB::BoardData g_lastData;
	bool          g_animTimer = false;
	bool          g_openAnim = false;  // the next picture starts the opening animation

	void Redraw(bool a_rebuild = true)
	{
		int w = 636, h = 566;
		CanvasSize(w, h);
		MB::Image img;
		auto      draw = [&]() {
            if (a_rebuild || g_lastData.version.empty()) g_lastData = BuildData();
            if (g_openAnim) g_openAnim = false, g_board.StartOpen();
            img = g_board.Draw(g_lastData, w, h);
		};
		if (!Guard("Draw", draw) || img.Empty()) return;
		auto send = [&]() { g_api->SetImage(g_app, "screen", img.rgba.data(), img.w, img.h); };
		if (!Guard("SetImage", send)) return;
		if (!g_pageShown) {
			g_pageShown = true;
			REX::INFO("canvas {} x {}", w, h);
			SetPage(json{ { "id", "board" }, { "title", "Mission Board" }, { "canvas", "mem:screen" } }, "board");
			if (HAS(SetTimer)) g_api->SetTimer(g_app, "clock", 2000, 1);  // the clock in the header
		}
		// the animation's frames come from a timer (about 30 a second) until it is over
		const bool anim = g_board.Animating();
		if (anim != g_animTimer && HAS(SetTimer)) {
			g_animTimer = anim;
			g_api->SetTimer(g_app, "anim", anim ? 33 : 0, anim ? 1 : 0);
		}
	}

	void Refresh()
	{
		ScanQuests();
		ReadPlace();
		ReadMembership();
		if (HAS(Fetch)) {
			REX::INFO("asking the phone for the quest list");
			auto ask = [&]() { g_api->Fetch(g_app, "quests", "quests"); };  // the answer shows the page again
			Guard("Fetch quests", ask);
		}
		LogCandidates();
		if (g_huntNext) {
			g_huntNext = false;
			int n = 0;
			for (const auto& q : g_candidates)
				if (State(q) == 0 && q.ptr && n < 2) {
					auto hunt = [&]() { StringHunt(q); };
					Guard("string hunt", hunt);
					++n;
				}
		}
		RequestNames();
		EnsureTexts();
		Redraw();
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
		g_acceptedHere.insert(q->id);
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

	// whether the prompts name the mouse buttons or the keys (g_lock held)
	void TellMouse()
	{
		if (g_board.SetMouse(PhoneMouse::Prompts()) && g_pageShown) Redraw(false);
	}

	// once a frame, on the game thread: where the phone's cursor is on the page
	void OnFrame()
	{
		PhoneMouse::Frame();
		if (!g_api->IsShown(g_app)) return;
		float           x = 0, y = 0;
		const bool      moved = PhoneMouse::Moved(x, y);
		std::lock_guard lk(g_lock);
		TellMouse();
		if (moved && g_pageShown && g_board.Point(x, y)) Redraw(false);
	}

	int32_t OnEvent(void*, const StarPhoneEvent* a_ev)
	{
		if (!a_ev) return 0;
		const std::string target = a_ev->target ? a_ev->target : "";
		const std::string text = (a_ev->size >= offsetof(StarPhoneEvent, text) + sizeof(const char*) && a_ev->text) ? a_ev->text : "";
		float             x = 0, y = 0;
		bool              click = false;
		if (a_ev->type == STARPHONE_EVENT_PHONE && a_ev->value == 1) PhoneMouse::PhoneOut();
		else if (a_ev->type == STARPHONE_EVENT_OPEN) PhoneMouse::Opened(kPhoneIni);
		else if (a_ev->type == STARPHONE_EVENT_CLOSE) PhoneMouse::Closed();
		else if (a_ev->type == STARPHONE_EVENT_KEY) click = PhoneMouse::KeyCause(a_ev->key == STARPHONE_KEY_ENTER, x, y) == PhoneMouse::Cause::kClick;
		std::lock_guard lk(g_lock);
		TellMouse();
		switch (a_ev->type) {
		case STARPHONE_EVENT_OPEN:
			g_pageShown = false;
			if (target == "settings") g_board.Options();
			else g_openAnim = true;
			g_sqvAsked.clear();
			Refresh();
			break;
		case STARPHONE_EVENT_CLOSE:
			g_pageShown = false;
			if (HAS(SetTimer)) g_api->SetTimer(g_app, "clock", 0, 0), g_api->SetTimer(g_app, "anim", 0, 0);
			g_animTimer = false;
			break;
		case STARPHONE_EVENT_KEY: {
			MB::Action act;
			bool       back = false;
			const bool used = click ? g_board.Click(x, y, act, back) : g_board.Key(a_ev->key, act);
			if (back) PhoneMouse::Back();
			if (act.type == MB::Action::kAccept) Accept(act.id, false);
			if (act.type == MB::Action::kLanguage) {
				MB::SetGerman(act.id == 1);
				if (HAS(StoreSet)) g_api->StoreSet(g_app, STARPHONE_STORE_GLOBAL, "language", act.id == 1 ? "de" : "en");
				REX::INFO("language: {}", act.id == 1 ? "de" : "en");
				EnsureTexts();
				Redraw();
			} else if (act.type == MB::Action::kDebug) {
				MB::SetDebug(act.id == 1);
				if (HAS(StoreSet)) g_api->StoreSet(g_app, STARPHONE_STORE_GLOBAL, "debug", act.id == 1 ? "1" : "0");
				Redraw();
			} else if (act.type == MB::Action::kRefresh) Refresh();
			else if (act.type == MB::Action::kRawDump) {
				g_dumpNext = true;
				Refresh();
				if (HAS(Notify)) g_api->Notify(g_app, "Mission Board", MB::Tr("Raw data is in the log.", "Rohdaten stehen im Log."));
			} else if (used) Redraw(act.type == MB::Action::kAccept);  // moving around changes no data: no new scan (0.3.9 stuttered)
			return used ? 1 : 0;
		}
		case STARPHONE_EVENT_FETCH:
			if (target == "quests") {
				if (a_ev->value == 1) {
					// membership needs the active quests; missions that only now count need their names and texts
					// (0.3.11: UC missions without either)
					ReadPlayerQuests(text);
					ReadMembership();
					RequestNames();
					EnsureTexts();
				}
				else REX::WARN("phone quests failed: {}", text);
				LogCandidates();
				Redraw();
			} else if (target.rfind("obj:", 0) == 0) {
				REX::INFO("objectives {} ({}): {}", target.substr(4), a_ev->value == 1 ? "ok" : "failed", text.substr(0, 3000));
				if (HAS(Notify)) g_api->Notify(g_app, "Mission Board", a_ev->value == 1 ? "Ziele stehen im Log." : "Keine Ziele vom Handy.");
			}
			break;
		case STARPHONE_EVENT_TIMER:
			if (target == "anim") Redraw(false);
			if (target == "clock" && g_pageShown && !g_board.Animating()) {
				// only the clock changes: the cached data with a new time
				g_lastData.time = QueryText("game_hours").empty() ? g_lastData.time : [] {
					const double day = std::fmod(std::max(0.0, std::atof(QueryText("game_hours").c_str())), 24.0);
					return std::format("{:02}:{:02} UTC", int(day), int((day - int(day)) * 60.0));
				}();
				Redraw(false);
			}
			if (target == "texts") EnsureTexts(), Redraw();  // missions that came while the texts were read get theirs now
			if (target == "names1" || target == "names2") {
				ParseLate();
				Redraw();
			}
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
				else if (q && HAS(Notify))
					g_api->Notify(g_app, "Mission Board", ((State(*q) == 1 ? MB::Tr("Accepted: ", "Angenommen: ") : MB::Tr("Not accepted: ", "Nicht angenommen: ")) + FilledTitle(*q, nullptr)).c_str());
			}
			break;
		case STARPHONE_EVENT_LINK:
			if (target == "refresh") Refresh();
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
		if (g_config.names) InstallConsoleCapture();
		const auto phone = REX::W32::GetModuleHandleW(L"PhoneTest.dll");
		const auto get = phone ? reinterpret_cast<StarPhone_GetAPI_t>(REX::W32::GetProcAddress(phone, "StarPhone_GetAPI")) : nullptr;
		g_api = get ? get(STARPHONE_API_VERSION) : nullptr;
		if (!g_api || !HAS(Fetch) || !HAS(SetImage)) {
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
		d.flags = STARPHONE_APP_HAS_SETTINGS;  // Settings > App settings opens the options
		g_app = g_api->RegisterApp(&d);
		if (g_app < 0) {
			REX::ERROR("the phone did not add the app (too many apps?)");
			return;
		}
		REX::INFO("registered with the phone as app {} (Mission Board {})", g_app, kVersion);
		if (HAS(StoreGet)) {
			char lang[16] = {};
			if (g_api->StoreGet(g_app, STARPHONE_STORE_GLOBAL, "language", lang, sizeof(lang)) > 0) MB::SetGerman(std::string_view(lang) == "de");
			char dbg[8] = {};
			if (g_api->StoreGet(g_app, STARPHONE_STORE_GLOBAL, "debug", dbg, sizeof(dbg)) > 0) MB::SetDebug(std::string_view(dbg) == "1");
		}
		PhoneMouse::Install([](const std::string& a) { REX::INFO("{}", a); });
		if (const auto* tasks = SFSE::GetTaskInterface()) tasks->AddPermanentTask(OnFrame);
		std::lock_guard lk(g_lock);
		json page = { { "id", "start" }, { "title", "Mission Board" }, { "blocks", json::array({ { { "p", "Loading..." } } }) } };
		g_api->SetPage(g_app, page.dump().c_str());
	}
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* a_sfse)
{
	SFSE::Init(a_sfse, { .trampoline = true, .trampolineSize = 256 });
	if (const auto* msg = SFSE::GetMessagingInterface(); !msg || !msg->RegisterListener(OnMessage)) {
		REX::ERROR("could not register for SFSE messages");
	}
	return true;
}
