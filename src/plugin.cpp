// StarPhone Mission Board 0.0.1 (prototype): finds the mission board quests of the game and shows them on the
// StarPhone Pro Max as a plain list page, so they can be compared in the game with the real mission board.
//
// What it reads (to be checked in the game; the log says what was found):
//   - every quest in the game's table of all forms (as Fleet Link walks it), with editor ID, name, quest type and the
//     flags of its QUEST_DATA (CommonLibSF: TESQuest::data at 0x108).
//   - candidates: quests whose editor ID names a mission (MissionBoard..., MB_..., [scan] words in the INI), and
//     running quests of the same quest type as those.
//   - the player's quests from the phone (Fetch "quests"): a running candidate there counts as accepted, the others
//     as offered on the board.
// TESQuest::IsStageDone has no address for this game version in CommonLibSF, so stages are not read here.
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
	constexpr const char* kVersion = "0.0.1";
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
			if (key == "accept" && !val.empty()) g_config.accept = val;
			else if (key == "words") {
				g_config.words.clear();
				std::stringstream ss(val);
				std::string       w;
				while (std::getline(ss, w, ','))
					if (auto t = Lower(Trim(w)); !t.empty()) g_config.words.push_back(t);
			} else if (key == "running_flag") g_config.runningFlag = std::uint16_t(std::strtoul(val.c_str(), nullptr, 0));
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
	std::set<std::uint8_t>  g_missionTypes;  // quest types of the editor-ID matches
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
			out.byName = IsMissionName(out.edid);
			g_quests.push_back(std::move(out));
		}

		// quest types of the mission quests found by name: running quests of these types are candidates too
		g_missionTypes.clear();
		std::map<std::uint8_t, int> typesByName;
		for (const auto& q : g_quests)
			if (q.byName) ++typesByName[q.type];
		for (const auto& [t, n] : typesByName)
			if (n >= 3) g_missionTypes.insert(t);

		g_candidates.clear();
		for (const auto& q : g_quests)
			if (q.byName || (q.running() && g_missionTypes.count(q.type))) g_candidates.push_back(q);
		std::sort(g_candidates.begin(), g_candidates.end(), [](const Quest& a, const Quest& b) {
			if (a.running() != b.running()) return a.running();
			return a.edid < b.edid;
		});

		int running = 0, runningCand = 0;
		for (const auto& q : g_quests) running += q.running();
		for (const auto& q : g_candidates) runningCand += q.running();
		REX::INFO("scan: {} quests ({} running), {} mission candidates ({} running)", g_quests.size(), running, g_candidates.size(), runningCand);
		for (const auto& [t, n] : typesByName) REX::INFO("  quest type {} : {} quests by editor ID{}", int(t), n, g_missionTypes.count(t) ? " (mission type)" : "");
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

	void LogAllRunning()
	{
		std::map<std::uint8_t, std::vector<const Quest*>> byType;
		for (const auto& q : g_quests)
			if (q.running()) byType[q.type].push_back(&q);
		REX::INFO("all running quests by quest type:");
		for (const auto& [t, v] : byType) {
			REX::INFO("  type {}: {} running", int(t), v.size());
			for (const auto* q : v) REX::INFO("    {:08X} {:<40} flags {:04X} {} name '{}'", q->id, q->edid, q->flags, g_playerQuests.count(q->id) ? "PLAYER" : "", q->name);
		}
	}

	// ---- pages ----

	std::string g_page = "home";  // "home" or "q:<id>"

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
		int  offered = 0, accepted = 0, idle = 0;
		for (const auto& q : g_candidates) {
			if (!q.running()) ++idle;
			else if (g_playerQuests.count(q.id)) ++accepted;
			else ++offered;
		}
		blocks.push_back({ { "kv", { "Gefunden", std::format("{} Missions-Quests", g_candidates.size()) } } });
		blocks.push_back({ { "kv", { "Angeboten", std::to_string(offered) } } });
		blocks.push_back({ { "kv", { "Angenommen", std::to_string(accepted) } } });
		if (!g_fault.empty()) blocks.push_back({ { "note", "Lesefehler: " + g_fault + " (siehe Log)" } });

		auto section = [&](const char* a_head, int a_mode) {
			bool any = false;
			for (const auto& q : g_candidates) {
				const int mode = !q.running() ? 2 : g_playerQuests.count(q.id) ? 1 : 0;
				if (mode != a_mode) continue;
				if (!any) blocks.push_back({ { "h", a_head } }), any = true;
				blocks.push_back({ { "link", Title(q) }, { "to", "q:" + Hex(q.id) },
					{ "sub", std::format("{} · {} · Typ {} · Flags {:04X}", Kind(q.edid), q.edid, int(q.type), q.flags) } });
			}
		};
		section("Angeboten (läuft, nicht im Questlog)", 0);
		section("Angenommen (im Questlog)", 1);
		blocks.push_back({ { "hr", true } });
		blocks.push_back({ { "link", "Neu einlesen" }, { "to", "refresh" } });
		blocks.push_back({ { "link", "Alle laufenden Quests ins Log" }, { "to", "logall" }, { "sub", "nach Questtyp, zum Vergleich" } });
		blocks.push_back({ { "note", std::format("Nicht laufend: {} (nur im Log). Prototyp {}. Log: Documents\\My Games\\Starfield\\SFSE\\Logs\\StarPhoneMissionBoard.log", idle, kVersion) } });

		json page = { { "id", "home" }, { "title", "Mission Board (Test)" }, { "blocks", blocks } };
		if (g_api->SetPage(g_app, page.dump().c_str()) != 0) REX::WARN("SetPage home refused");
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
		blocks.push_back({ { "kv", { "Questtyp", std::to_string(q->type) } } });
		blocks.push_back({ { "kv", { "Flags", std::format("{:04X}", q->flags) } } });
		blocks.push_back({ { "kv", { "Läuft", q->running() ? "ja" : "nein" } } });
		blocks.push_back({ { "kv", { "Im Questlog", g_playerQuests.count(q->id) ? "ja" : "nein" } } });
		if (q->running() && !g_playerQuests.count(q->id))
			blocks.push_back({ { "link", "Annehmen (Test)" }, { "to", "accept:" + Hex(q->id) }, { "sub", "führt die Zeile accept aus der INI aus" } });
		blocks.push_back({ { "link", "Ziele vom Handy ins Log" }, { "to", "objectives:" + Hex(q->id) }, { "sub", "Fetch quest:<id>" } });
		blocks.push_back({ { "link", "Zurück" }, { "to", "home" } });
		json page = { { "id", "q" + Hex(q->id) }, { "title", "Mission Board (Test)" }, { "back", "home" }, { "anim", "push" }, { "blocks", blocks } };
		if (g_api->SetPage(g_app, page.dump().c_str()) != 0) REX::WARN("SetPage quest refused");
		g_page = "q:" + Hex(q->id);
	}

	void Refresh()
	{
		ScanQuests();
		if (HAS(Fetch)) g_api->Fetch(g_app, "quests", "quests");  // the answer shows the page again
		LogCandidates();
		ShowHome(false);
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
			else if (target == "logall") {
				LogAllRunning();
				if (HAS(Notify)) g_api->Notify(g_app, "Mission Board", "Alle laufenden Quests stehen im Log.");
			} else if (target.rfind("q:", 0) == 0) ShowQuest(std::uint32_t(std::strtoul(target.c_str() + 2, nullptr, 16)));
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
