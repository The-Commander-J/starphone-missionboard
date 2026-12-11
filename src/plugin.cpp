// StarPhone Mission Board 0.0.2 (prototype): finds the mission board quests of the game and shows them on the
// StarPhone Pro Max as a plain list page, so they can be compared in the game with the real mission board.
//
// What it reads (to be checked in the game; the log says what was found):
//   - every quest in the game's table of all forms (as Fleet Link walks it), with editor ID and name.
//   - mission quests: editor ID contains a word of [scan] words (MB_..., MissionBoard...) and none of [scan] skip
//     (helpers such as MB_CargoDestinationFinder..., MB_Parent).
//   - the player's quests from the phone (Fetch "quests"): a mission there counts as accepted.
// 0.0.1 found the same QUEST_DATA flags and type for every quest (the CommonLibSF offset does not fit), and
// TESQuest::IsStageDone has no address for this game version, so whether a mission is on the board is not read yet:
// 0.0.2 writes the raw bytes of the mission quests to the log once, to find where the state is.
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
	constexpr const char* kVersion = "0.0.2";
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
		std::uint16_t            runningFlag = 0x0001;             // QUEST_DATA flag for a running quest (as in Skyrim / Fallout 4)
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
		  << "; console line to accept a mission; {quest} = editor ID of the mission quest (or its form ID)\n"
		  << "; several lines with ' | '\n"
		  << "accept=" << g_config.accept << "\n\n"
		  << "[scan]\n"
		  << "; parts of editor IDs that mark mission quests (comma separated, any case)\n"
		  << "words=missionboard, mb_\n"
		  << "; parts of editor IDs that are helpers, not missions\n"
		  << "skip=destinationfinder, getallplanets, mb_parent\n"
		  << "; flag in QUEST_DATA that means 'running' (hex)\n"
		  << "running_flag=0x0001\n";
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
			else if (key == "running_flag") g_config.runningFlag = std::uint16_t(std::strtoul(val.c_str(), nullptr, 0));
		}
		REX::INFO("ini: accept '{}', {} words, running flag {:04X}", g_config.accept, g_config.words.size(), g_config.runningFlag);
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
		std::uint8_t  type = 0;
		std::uint16_t flags = 0;
		bool          byName = false;  // editor ID names a mission
		bool          running() const { return (flags & g_config.runningFlag) != 0; }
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
			{ "shipbounty", "Schiffsjagd" }, { "spacekill", "Schiffsjagd" }, { "ship", "Schiffsjagd" }, { "bounty", "Kopfgeld" },
			{ "kill", "Kopfgeld" }, { "hack", "Hacken" }, { "sabotage", "Sabotage" }, { "rescue", "Rettung" }, { "retrieve", "Bergung" },
		};
		for (const auto& [w, k] : kinds)
			if (l.find(w) != std::string::npos) return k;
		return "?";
	}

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
		static bool dumped = false;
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
                out.type = q->data.questType;
                out.flags = q->data.flags;
			};
			if (!Guard("quest", read)) continue;
			out.byName = IsMissionName(out.edid) && !IsHelper(out.edid);
			if (!dumped && IsMissionName(out.edid)) {
				std::vector<std::uint8_t> bytes(kRawEnd - kRawStart);
				auto copy = [&]() { std::memcpy(bytes.data(), reinterpret_cast<const std::uint8_t*>(q) + kRawStart, bytes.size()); };
				if (Guard("raw", copy)) raw.emplace_back(std::format("{:08X} {}", out.id, out.edid), std::move(bytes));
			}
			g_quests.push_back(std::move(out));
		}

		if (!dumped && !raw.empty()) {
			dumped = true;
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

	void LogCandidates()
	{
		REX::INFO("mission candidates ({}):", g_candidates.size());
		for (const auto& q : g_candidates)
			REX::INFO("  {:08X} {:<40} type {:3} flags {:04X} {} {} {} name '{}'", q.id, q.edid, int(q.type), q.flags, q.running() ? "RUN" : "---",
				g_playerQuests.count(q.id) ? "PLAYER" : "      ", Kind(q.edid), q.name);
	}

	// ---- pages ----

	std::string g_page = "home";  // "home" or "q:<id>"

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

	void ShowHome(bool)
	{
		json blocks = json::array();
		int accepted = 0;
		for (const auto& q : g_candidates) accepted += g_playerQuests.count(q.id) ? 1 : 0;
		blocks.push_back({ { "kv", { "Gefunden", std::format("{} Missions-Quests", g_candidates.size()) } } });
		blocks.push_back({ { "kv", { "Im Questlog", std::to_string(accepted) } } });
		blocks.push_back({ { "note", "Ob eine Mission gerade auf dem Board steht, kann 0.0.2 noch nicht lesen." } });
		if (!g_fault.empty()) blocks.push_back({ { "note", "Lesefehler: " + g_fault + " (siehe Log)" } });

		auto section = [&](const char* a_head, int a_mode) {
			int shown = 0, more = 0;
			for (const auto& q : g_candidates) {
				const int mode = g_playerQuests.count(q.id) ? 1 : 0;
				if (mode != a_mode) continue;
				if (shown >= kMaxLinks) {
					++more;
					continue;
				}
				if (!shown) blocks.push_back({ { "h", a_head } });
				++shown;
				blocks.push_back({ { "link", Title(q) }, { "to", "q:" + Hex(q.id) }, { "sub", std::format("{} · {}", Kind(q.edid), q.edid) } });
			}
			if (more) blocks.push_back({ { "note", std::format("+ {} weitere (im Log)", more) } });
		};
		section("Angenommen (im Questlog)", 1);
		section("Missions-Quests", 0);
		blocks.push_back({ { "hr", true } });
		blocks.push_back({ { "link", "Neu einlesen" }, { "to", "refresh" } });
		blocks.push_back({ { "note", std::format("Prototyp {}. Log: Documents\\My Games\\Starfield\\SFSE\\Logs\\StarPhoneMissionBoard.log", kVersion) } });

		json page = { { "id", "home" }, { "title", "Mission Board (Test)" }, { "blocks", blocks } };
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
		blocks.push_back({ { "kv", { "Im Questlog", g_playerQuests.count(q->id) ? "ja" : "nein" } } });
		if (!g_playerQuests.count(q->id))
			blocks.push_back({ { "link", "Annehmen (Test)" }, { "to", "accept:" + Hex(q->id) }, { "sub", "führt die Zeile accept aus der INI aus" } });
		blocks.push_back({ { "link", "Ziele vom Handy ins Log" }, { "to", "objectives:" + Hex(q->id) }, { "sub", "Fetch quest:<id>" } });
		blocks.push_back({ { "link", "Zurück" }, { "to", "home" } });
		json page = { { "id", "q" + Hex(q->id) }, { "title", "Mission Board (Test)" }, { "back", "home" }, { "anim", "push" }, { "blocks", blocks } };
		SetPage(page, "quest");
		g_page = "q:" + Hex(q->id);
	}

	void Refresh()
	{
		ScanQuests();
		if (HAS(Fetch)) {
			REX::INFO("asking the phone for the quest list");
			auto ask = [&]() { g_api->Fetch(g_app, "quests", "quests"); };  // the answer shows the page again
			Guard("Fetch quests", ask);
		}
		LogCandidates();
		ShowHome(false);
		REX::INFO("refresh done");
	}

	void Accept(std::uint32_t a_id)
	{
		const Quest* q = FindCandidate(a_id);
		if (!q) return;
		const std::string ref = q->edid.empty() ? Hex(q->id) : q->edid;
		std::string       cmd = g_config.accept;
		for (std::size_t p; (p = cmd.find("{quest}")) != std::string::npos;) cmd.replace(p, 7, ref);
		REX::INFO("accept {:08X} '{}'", q->id, q->edid);
		std::size_t start = 0;
		while (start <= cmd.size()) {
			const auto bar = cmd.find(" | ", start);
			RunConsole(Trim(cmd.substr(start, bar == std::string::npos ? std::string::npos : bar - start)));
			if (bar == std::string::npos) break;
			start = bar + 3;
		}
		if (HAS(SetTimer)) g_api->SetTimer(g_app, "after-accept", 1500, 0);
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
				else ShowQuest(std::uint32_t(std::strtoul(g_page.c_str() + 2, nullptr, 16)));
			} else if (target.rfind("obj:", 0) == 0) {
				REX::INFO("objectives {} ({}): {}", target.substr(4), a_ev->value == 1 ? "ok" : "failed", text.substr(0, 3000));
				if (HAS(Notify)) g_api->Notify(g_app, "Mission Board", a_ev->value == 1 ? "Ziele stehen im Log." : "Keine Ziele vom Handy.");
			}
			break;
		case STARPHONE_EVENT_TIMER:
			if (target == "after-accept") Refresh();
			break;
		case STARPHONE_EVENT_LINK:
			if (target == "home") ShowHome(false);
			else if (target == "refresh") Refresh();
			else if (target.rfind("q:", 0) == 0) ShowQuest(std::uint32_t(std::strtoul(target.c_str() + 2, nullptr, 16)));
			else if (target.rfind("accept:", 0) == 0) Accept(std::uint32_t(std::strtoul(target.c_str() + 7, nullptr, 16)));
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
