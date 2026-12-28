#include "core/board.h"

#include "core/assets.h"
#include "core/util.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>

namespace MB
{
	namespace
	{
		// Entwurf v2 colours
		constexpr Rgb kBg{ 14, 19, 27 }, kBgLow{ 10, 14, 20 }, kGridLine{ 22, 28, 37 }, kTileLabel{ 24, 32, 43 }, kText{ 232, 234, 238 },
			kSoft{ 207, 212, 218 }, kMuted{ 143, 150, 162 }, kFaint{ 107, 116, 130 }, kOff{ 74, 82, 94 }, kGreen{ 79, 194, 122 },
			kGreenDark{ 44, 74, 47 }, kGreenLine{ 52, 150, 88 }, kGold{ 243, 198, 62 }, kSel{ 242, 242, 242 }, kButton{ 20, 27, 36 },
			kButtonLine{ 47, 57, 70 }, kDark{ 14, 19, 27 }, kLabelDark{ 58, 42, 16 };

		// a faction's colours (Michael's design Layout.psd: "no faction" in the phone's amber, UC, Freestar, Ryujin,
		// Crimson Fleet; Trackers Alliance made to fit)
		struct Theme
		{
			Rgb accent;   // date, clock, place, tabs, the panel's edge
			Rgb rule;     // the lines under the header and over the keys
			Rgb frame;    // tile frames
			Rgb icon;     // icons on the tiles
			Rgb inTop;    // a tile's picture part
			Rgb inBot;    // a tile's label part
			Rgb label;    // its name
			Rgb sub;      // the line under it
			Rgb actTop;   // the selected tile (without a picture)
			Rgb actBot;
			Rgb actInk;   // text on the selected tile's label part
			Rgb actIcon;  // its icon
			Rgb globe;
		};
		constexpr Theme kThemes[7] = {
			// no faction: the phone's amber
			{ { 224, 162, 58 }, { 116, 66, 0 }, { 224, 162, 58 }, { 224, 162, 58 }, { 71, 41, 0 }, { 116, 66, 0 }, { 210, 150, 50 }, { 160, 108, 30 },
				{ 204, 127, 0 }, { 224, 162, 58 }, { 20, 16, 10 }, { 20, 16, 10 }, { 224, 162, 58 } },
			// United Colonies
			{ { 118, 155, 177 }, { 70, 91, 118 }, { 129, 149, 162 }, { 151, 172, 199 }, { 13, 22, 32 }, { 25, 37, 53 }, { 129, 149, 161 }, { 104, 122, 136 },
				{ 37, 52, 71 }, { 102, 139, 161 }, { 14, 24, 34 }, { 240, 244, 248 }, { 107, 144, 166 } },
			// Freestar Collective
			{ { 229, 177, 57 }, { 228, 176, 57 }, { 228, 176, 57 }, { 224, 162, 58 }, { 24, 27, 30 }, { 76, 51, 0 }, { 227, 175, 57 }, { 190, 146, 50 },
				{ 98, 72, 24 }, { 230, 171, 34 }, { 30, 22, 5 }, { 229, 177, 57 }, { 178, 131, 51 } },
			// Ryujin Industries
			{ { 229, 32, 39 }, { 229, 32, 39 }, { 229, 32, 39 }, { 201, 20, 8 }, { 25, 8, 12 }, { 66, 6, 1 }, { 229, 31, 39 }, { 200, 40, 44 },
				{ 213, 211, 208 }, { 221, 42, 36 }, { 255, 255, 255 }, { 10, 10, 10 }, { 159, 16, 7 } },
			// Crimson Fleet
			{ { 170, 32, 28 }, { 137, 29, 27 }, { 137, 29, 27 }, { 201, 20, 8 }, { 29, 12, 17 }, { 75, 6, 1 }, { 206, 0, 7 }, { 170, 20, 20 },
				{ 68, 10, 9 }, { 153, 26, 22 }, { 40, 8, 8 }, { 10, 10, 10 }, { 106, 13, 4 } },
			// Trackers Alliance
			{ { 126, 168, 212 }, { 62, 92, 130 }, { 110, 150, 192 }, { 140, 180, 222 }, { 12, 22, 36 }, { 26, 44, 68 }, { 130, 170, 212 }, { 100, 132, 168 },
				{ 40, 60, 90 }, { 96, 136, 182 }, { 12, 20, 32 }, { 240, 244, 248 }, { 110, 150, 192 } },
			// Constellation: night blue and the gold of its line (Layout.psd)
			{ { 216, 171, 97 }, { 96, 78, 50 }, { 150, 132, 96 }, { 210, 176, 112 }, { 12, 25, 43 }, { 26, 42, 70 }, { 216, 171, 97 }, { 168, 138, 92 },
				{ 44, 68, 110 }, { 216, 171, 97 }, { 14, 20, 34 }, { 244, 236, 220 }, { 200, 160, 90 } },
		};
		const Theme* g_th = &kThemes[0];
		bool         g_german = false;

		// the colours that follow the faction filter (set in Draw)
		Rgb kAmber{ 224, 162, 58 }, kRule{ 42, 49, 60 }, kTile{ 18, 25, 34 }, kTileBorder{ 35, 44, 56 }, kRow{ 18, 25, 34 }, kRowSel{ 31, 42, 54 };

		Rgb Mix(Rgb a, Rgb b, float t)
		{
			return { uint8_t(float(a.r) + (float(b.r) - float(a.r)) * t), uint8_t(float(a.g) + (float(b.g) - float(a.g)) * t),
				uint8_t(float(a.b) + (float(b.b) - float(a.b)) * t) };
		}

		void UseTheme(int a_faction)
		{
			g_th = &kThemes[a_faction >= 0 && a_faction < 7 ? a_faction : 0];
			kAmber = g_th->accent;
			kRule = a_faction < 0 ? Rgb{ 116, 66, 0 } : g_th->rule;
			kTile = Mix(kBg, g_th->inTop, 0.45f);
			kTileBorder = Mix(kBg, g_th->frame, 0.35f);
			kRow = Mix(kBg, g_th->inTop, 0.5f);
			kRowSel = Mix(kBg, g_th->inBot, 0.6f);
		}

		long long NowMs()
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		}

		const char* FactionName(int f)
		{
			static const char* n[7] = { "", "United Colonies", "Freestar Collective", "Ryujin Industries", "Crimson Fleet", "Trackers Alliance", "Constellation" };
			return f > 0 && f < 7 ? n[f] : (g_german ? "Alle Fraktionen" : "All factions");
		}

		constexpr int kTileCat[6] = { kAll, 0, 1, 2, 3, kAccepted };
		bool          g_debug = false;

		// the phone's status bar over a canvas page (StarPhone Pro Max src/ui.cpp StatusBar, as Squad Link): the canvas
		// gets the screen under it, so from our height the screen's height and with it the bar's are found
		int StatusBarHeight(int a_h)
		{
			auto bar = [](int a_screenH) {
				const float H = float(a_screenH);
				return int(H * 0.018f) + int(std::max(14.0f, H * 0.04f) * 1.45f) + 1;
			};
			for (int sh = a_h; sh < a_h * 2 + 64; ++sh)
				if (sh - bar(sh) >= a_h) return sh - a_h;
			return 0;
		}

		const char* TileName(int i)
		{
			static const char* en[6] = { "ALL", "COMBAT", "TRANSPORT", "EXPLORATION", "COVERT", "ACCEPTED" };
			static const char* de[6] = { "ALLE", "KAMPF", "TRANSPORT", "ERKUNDUNG", "VERDECKT", "ANGENOMMEN" };
			return (g_german ? de : en)[i];
		}
		const char* TileSub(int i)
		{
			static const char* en[6] = { "", "Bounties · Ships · Clear-outs", "Cargo · Passengers · Supply", "Surveys", "Hacking · Sabotage · Smuggling", "" };
			static const char* de[6] = { "", "Kopfgeld · Schiffe · Säubern", "Fracht · Passagiere · Versorgung", "Vermessung", "Hacken · Sabotage · Schmuggel", "" };
			return (g_german ? de : en)[i];
		}
		const char* CatName(int i)
		{
			static const char* en[5] = { "COMBAT", "TRANSPORT", "EXPLORATION", "COVERT", "OTHER" };
			static const char* de[5] = { "KAMPF", "TRANSPORT", "ERKUNDUNG", "VERDECKT", "SONSTIGE" };
			const int k = i < 0 ? 0 : i > 4 ? 4 : i;
			return (g_german ? de : en)[k];
		}

		std::string Upper(std::string a_s)
		{
			for (auto& ch : a_s)
				if (ch >= 'a' && ch <= 'z') ch = char(ch - 32);
			// the umlauts the board uses
			for (auto [lo, up] : { std::pair{ "ä", "Ä" }, { "ö", "Ö" }, { "ü", "Ü" } })
				for (std::size_t p; (p = a_s.find(lo)) != std::string::npos;) a_s.replace(p, 2, up);
			return a_s;
		}

		// ---- strokes: anti-aliased by the distance to the line ----

		struct Pen
		{
			Canvas& c;
			float   ox, oy, k;  // icon origin and scale (icon units -> pixels)
			float   w;          // stroke width in pixels
			Rgb     col;

			void Seg(float x0, float y0, float x1, float y1) const
			{
				x0 = ox + x0 * k, y0 = oy + y0 * k, x1 = ox + x1 * k, y1 = oy + y1 * k;
				const float r = w * 0.5f;
				const int   minx = int(std::floor(std::min(x0, x1) - r - 1)), maxx = int(std::ceil(std::max(x0, x1) + r + 1));
				const int   miny = int(std::floor(std::min(y0, y1) - r - 1)), maxy = int(std::ceil(std::max(y0, y1) + r + 1));
				const float dx = x1 - x0, dy = y1 - y0, len2 = std::max(dx * dx + dy * dy, 1e-6f);
				for (int y = miny; y <= maxy; ++y)
					for (int x = minx; x <= maxx; ++x) {
						const float px = float(x) + 0.5f, py = float(y) + 0.5f;
						const float t = std::clamp(((px - x0) * dx + (py - y0) * dy) / len2, 0.0f, 1.0f);
						const float ex = px - (x0 + t * dx), ey = py - (y0 + t * dy);
						const float a = std::clamp(r + 0.5f - std::sqrt(ex * ex + ey * ey), 0.0f, 1.0f);
						if (a > 0) c.Blend(x, y, col, a);
					}
			}
			// an ellipse outline (a circle when rx == ry)
			void Ellipse(float cx, float cy, float rx, float ry) const
			{
				const int n = 48;
				for (int i = 0; i < n; ++i) {
					const float a0 = 6.2831853f * float(i) / n, a1 = 6.2831853f * float(i + 1) / n;
					Seg(cx + rx * std::cos(a0), cy + ry * std::sin(a0), cx + rx * std::cos(a1), cy + ry * std::sin(a1));
				}
			}
			void Rect(float x, float y, float w_, float h_) const
			{
				Seg(x, y, x + w_, y), Seg(x + w_, y, x + w_, y + h_), Seg(x + w_, y + h_, x, y + h_), Seg(x, y + h_, x, y);
			}
			// a quadratic curve
			void Quad(float x0, float y0, float cx, float cy, float x1, float y1) const
			{
				float px = x0, py = y0;
				for (int i = 1; i <= 16; ++i) {
					const float t = float(i) / 16, u = 1 - t;
					const float x = u * u * x0 + 2 * u * t * cx + t * t * x1, y = u * u * y0 + 2 * u * t * cy + t * t * y1;
					Seg(px, py, x, y);
					px = x, py = y;
				}
			}
		};

		// the tile icons, drawn in a 56 x 56 box (as the SVG symbols of Entwurf v2)
		void DrawIcon(Canvas& c, int a_icon, float x, float y, float a_size, Rgb col)
		{
			const float k = a_size / 56.0f;
			Pen         p{ c, x, y, k, std::max(1.5f, 2.2f * k), col };
			switch (a_icon) {
			case 0:  // all: four squares
				p.Rect(8, 8, 16, 16), p.Rect(32, 8, 16, 16), p.Rect(8, 32, 16, 16), p.Rect(32, 32, 16, 16);
				break;
			case 1:  // combat: crosshair
				p.Ellipse(28, 28, 17, 17), p.Ellipse(28, 28, 8, 8);
				p.Seg(28, 4, 28, 18), p.Seg(28, 38, 28, 52), p.Seg(4, 28, 18, 28), p.Seg(38, 28, 52, 28);
				break;
			case 2:  // transport: a suitcase (Michael: Koffer statt LKW)
				p.Rect(7, 18, 42, 28);
				p.Seg(21, 18, 21, 11), p.Seg(21, 11, 35, 11), p.Seg(35, 11, 35, 18);
				p.Seg(16, 18, 16, 46), p.Seg(40, 18, 40, 46);
				p.Seg(25, 30, 31, 30);
				break;
			case 3:  // exploration: compass
				p.Ellipse(28, 28, 20, 20);
				p.Seg(28, 8, 28, 14), p.Seg(28, 42, 28, 48), p.Seg(8, 28, 14, 28), p.Seg(42, 28, 48, 28);
				p.Seg(22, 34, 26, 24), p.Seg(26, 24, 36, 20), p.Seg(36, 20, 32, 30), p.Seg(32, 30, 22, 34);
				break;
			case 4:  // covert: crossed-out eye
				p.Quad(10, 30, 28, 12, 46, 30), p.Quad(10, 30, 28, 48, 46, 30);
				p.Ellipse(28, 30, 6, 6), p.Seg(8, 12, 48, 48);
				break;
			case 5:  // accepted: clipboard with a tick
				p.Rect(12, 8, 32, 40);
				p.Seg(20, 20, 36, 20), p.Seg(20, 28, 36, 28), p.Seg(20, 36, 28, 36);
				p.Seg(30, 38, 34, 42), p.Seg(34, 42, 42, 32);
				break;
			default:  // globe
				p.Ellipse(28, 28, 24, 24), p.Ellipse(28, 28, 11, 24);
				p.Seg(4, 28, 52, 28), p.Seg(8, 16, 48, 16), p.Seg(8, 40, 48, 40);
				break;
			}
		}

		Rgb KindColor(const Mission& m)
		{
			if (m.state == 3) return kOff;
			const std::string& k = m.kind;
			if (k == "bounty") return { 214, 66, 44 };
			if (k == "shipbounty" || k == "piracy") return { 198, 154, 240 };
			if (k == "clear" || k == "rescue") return { 240, 166, 74 };
			switch (m.category) {
			case 1: return kGreen;
			case 2: return { 74, 159, 224 };
			case 3: return kGold;
			default: return kMuted;
			}
		}

		std::string StateText(const Mission& m)
		{
			switch (m.state) {
			case 0: return Tr("On the board", "Auf dem Board");
			case 1: return std::format("{} {})", Tr("Accepted (stage", "Angenommen (Stufe"), m.stage);
			case 3: return Tr("At the pick up location", "Am Abholort");
			default: return "–";
			}
		}
	}

	void SetGerman(bool a_on) { g_german = a_on; }
	bool German() { return g_german; }
	void SetDebug(bool a_on) { g_debug = a_on; }
	bool Debug() { return g_debug; }

	std::string KindName(const std::string& k)
	{
		static const std::pair<const char*, std::pair<const char*, const char*>> names[] = {
			{ "bounty", { "Bounty", "Kopfgeld" } }, { "shipbounty", { "Ship bounty", "Schiffsjagd" } }, { "piracy", { "Piracy", "Piraterie" } },
			{ "clear", { "Clear-out", "Säubern" } }, { "rescue", { "Rescue", "Rettung" } }, { "cargo", { "Cargo", "Fracht" } },
			{ "passenger", { "Passengers", "Passagiere" } }, { "supply", { "Supply", "Versorgung" } }, { "survey", { "Survey", "Vermessung" } },
			{ "hack", { "Hacking", "Hacken" } }, { "sabotage", { "Sabotage", "Sabotage" } }, { "evidence", { "Evidence", "Beweise" } },
			{ "smuggle", { "Smuggling", "Schmuggel" } }, { "steal", { "Theft", "Diebstahl" } },
		};
		for (const auto& [key, n] : names)
			if (k == key) return g_german ? n.second : n.first;
		return g_german ? "Sonstige" : "Other";
	}

	std::vector<Board::Tab> Board::Tabs(const BoardData& d) const
	{
		std::vector<Tab> tabs{ { Tr("ALL", "ALLE"), 0 } };
		for (const auto& m : d.missions) {
			if (!Shown(m)) continue;
			const bool mine = m_cat == kAccepted ? m.state == 1 : (m.state == 0 || m.state == 3) && (m_cat == kAll || m.category == m_cat);
			if (!mine) continue;
			++tabs[0].n;
			if (m_cat == kAll || m_cat == kAccepted) continue;  // no kind tabs on "Alle" and "Angenommen": too many
			const std::string name = Upper(KindName(m.kind));
			auto              it = std::find_if(tabs.begin() + 1, tabs.end(), [&](const Tab& t) { return t.name == name; });
			if (it == tabs.end()) tabs.push_back({ name, 1 });
			else ++it->n;
		}
		if (tabs.size() > 5) tabs.resize(5);
		return tabs;
	}

	std::vector<const Mission*> Board::Rows(const BoardData& d) const
	{
		const auto                  tabs = Tabs(d);
		const std::string           tab = m_tab > 0 && m_tab < int(tabs.size()) ? tabs[m_tab].name : "";
		std::vector<const Mission*> rows;
		for (int pass = 0; pass < 2; ++pass)  // on the board first, then the ones only at a pickup place
			for (const auto& m : d.missions) {
				if (!Shown(m)) continue;
				const bool mine = m_cat == kAccepted ? m.state == 1 : (m_cat == kAll || m.category == m_cat);
				if (!mine) continue;
				if (m_cat != kAccepted && m.state != (pass == 0 ? 0 : 3)) continue;
				if (m_cat == kAccepted && pass == 1) continue;
				if (!tab.empty() && Upper(KindName(m.kind)) != tab) continue;
				rows.push_back(&m);
			}
		return rows;
	}

	void Board::Clamp(const BoardData& d)
	{
		m_tabCount = int(Tabs(d).size());
		m_tab = std::clamp(m_tab, 0, m_tabCount - 1);
		const auto rows = Rows(d);
		m_rowCount = int(rows.size());
		m_row = std::clamp(m_row, 0, std::max(0, m_rowCount - 1));
		m_selId = rows.empty() ? 0 : rows[m_row]->id;
		m_selState = rows.empty() ? -1 : rows[m_row]->state;
		m_rowInfo.clear();
		for (const auto* r : rows) m_rowInfo.emplace_back(r->id, r->state);
		if (m_selState != 0) m_focus = 0;
	}

	bool Board::Key(int a_key, Action& a_action)
	{
		a_action = {};
		enum { kUp = 1, kDown, kLeft, kRight, kEnter, kBack };
		if (m_view == 0) {
			const int rowN = int(m_rowFactions.size());
			if (m_inRow) {
				switch (a_key) {
				case kLeft: m_frow = std::max(0, m_frow - 1); return true;
				case kRight: m_frow = std::min(rowN - 1, m_frow + 1); return true;
				case kDown: m_inRow = false, m_tile = std::min(2, m_frow * 3 / std::max(1, rowN)); return true;
				case kUp: return true;
				case kEnter:
					if (m_frow >= 0 && m_frow < rowN) {
						// Enter on the chosen faction takes the filter away, on another one sets it
						const int f = m_rowFactions[m_frow];
						StartFade();
						m_filter = m_filter == f ? -1 : f;
					}
					return true;
				default: return false;  // Back leaves the app
				}
			}
			switch (a_key) {
			case kUp:
				if (m_tile >= 3) m_tile -= 3;
				else if (rowN > 0) m_inRow = true, m_frow = std::clamp(m_tile * rowN / 3, 0, rowN - 1);
				return true;
			case kDown:
				if (m_tile < 3) m_tile += 3;
				return true;
			case kLeft:
				if (m_tile % 3) --m_tile;
				return true;
			case kRight:
				if (m_tile % 3 != 2) ++m_tile;
				return true;
			case kEnter:
				StartFade();
				m_view = 1, m_cat = kTileCat[m_tile], m_tab = 0, m_row = 0, m_scroll = 0, m_focus = 0;
				return true;
			default:
				return false;  // Back leaves the app
			}
		}
		if (m_view == 2) {
			switch (a_key) {
			case kUp: m_opt = std::max(0, m_opt - 1); return true;
			case kDown: m_opt = std::min(2, m_opt + 1); return true;
			case kLeft:
			case kRight:
			case kEnter:
				if (m_opt == 0) a_action = { Action::kLanguage, g_german ? 0u : 1u };  // the plugin saves it and sets it
				else if (m_opt == 1) a_action = { Action::kDebug, g_debug ? 0u : 1u };
				else if (a_key == kEnter) a_action.type = Action::kRawDump;
				return true;
			case kBack: StartFade(), m_view = 0; return true;
			default: return false;
			}
		}
		switch (a_key) {
		case kUp:
			if (m_focus == 0 && m_row > 0) --m_row;
			return true;
		case kDown:
			if (m_focus == 0 && m_row + 1 < m_rowCount) ++m_row;
			return true;
		case kLeft:
			if (m_focus == 1) m_focus = 0;
			else if (m_tab > 0) --m_tab, m_row = 0, m_scroll = 0;
			return true;
		case kRight:
			if (m_focus == 0 && m_tab + 1 < m_tabCount) ++m_tab, m_row = 0, m_scroll = 0;
			return true;
		case kEnter:
			if (m_selState != 0) return true;
			if (m_focus == 0) m_focus = 1;  // first Enter: the "Annehmen" button, the second one takes the mission
			else a_action = { Action::kAccept, m_selId }, m_focus = 0;
			return true;
		case kBack:
			if (m_focus == 1) m_focus = 0;
			else StartFade(), m_view = 0;
			return true;
		default:
			return false;
		}
	}

	// ---- mouse ----

	bool Board::SetMouse(bool a_on)
	{
		const bool change = m_mouse != a_on;
		m_mouse = a_on;
		return change;
	}

	bool Board::Point(float a_x, float a_y)
	{
		const int at = m_targets.At(a_x, a_y);
		if (at == m_hover) return false;
		m_hover = at;
		Action none;
		return PointAt(at, false, none);
	}

	bool Board::Click(float a_x, float a_y, Action& a_action, bool& a_back)
	{
		using PM = PhoneMouse::Targets;
		a_action = {};
		const int at = m_targets.At(a_x, a_y);
		a_back = at == PM::kBack;
		if (at == PM::kNone || at == PM::kIdle || at == PM::kEscape || at == PM::kBack) return false;
		if (at == PM::kLeft || at == PM::kRight) return Key(at == PM::kLeft ? 3 : 4, a_action);
		if (at == PM::kEnter || PointAt(at, true, a_action)) return Key(5, a_action);
		return true;
	}

	// As in the phone's own apps: the cursor passing over a tile or a row selects it, over a tab or a value it does nothing; a
	// click takes it at once. True: selected (a click goes on with Enter).
	bool Board::PointAt(int a_id, bool a_click, Action& a_action)
	{
		const auto in = [&](int a_first, int a_n) { return a_id >= a_first && a_id < a_first + a_n; };
		if (m_view == 0) {
			if (in(kTargetFaction, int(m_rowFactions.size()))) {
				m_inRow = true, m_frow = a_id - kTargetFaction;
				return true;
			}
			if (!in(kTargetTile, 6)) return false;
			m_inRow = false, m_tile = a_id - kTargetTile;
			return true;
		}
		if (m_view == 2) {
			if (in(kTargetValue, 20)) {
				const int row = (a_id - kTargetValue) / 10, value = (a_id - kTargetValue) % 10;
				m_opt = row;
				if (!a_click) return true;
				if (value != int(row == 0 ? g_german : g_debug)) a_action = { row == 0 ? Action::kLanguage : Action::kDebug, uint32_t(value) };
				return false;
			}
			if (!in(kTargetOption, 3)) return false;
			m_opt = a_id - kTargetOption;
			return true;
		}
		if (in(kTargetTab, m_tabCount)) {
			if (a_click && m_tab != a_id - kTargetTab) m_tab = a_id - kTargetTab, m_row = 0, m_scroll = 0, m_focus = 0;
			return false;
		}
		if (a_id == kTargetAccept) {
			if (!a_click || m_selState != 0) return false;
			m_focus = 1;
			return true;
		}
		if (!in(kTargetRow, int(m_rowInfo.size()))) return false;
		// a mission that was clicked stays while the way leads to its button
		if (m_focus == 1 && !a_click) return false;
		m_focus = 0;
		m_row = a_id - kTargetRow;
		m_selId = m_rowInfo[std::size_t(m_row)].first, m_selState = m_rowInfo[std::size_t(m_row)].second;
		return true;
	}

	void Board::DrawHeader(Canvas& c, float s, const BoardData& d, const std::string& a_title, const std::string& a_count)
	{
		const int pad = int(30 * s), W = c.W();
		DrawIcon(c, 9, float(pad), 16 * s, 39 * s, g_th->globe);
		const int   tx = pad + int(51 * s);
		std::string place = Upper(d.place.empty() ? "?" : d.place);
		const int   pw = c.Text(tx, int(16 * s), c.Fit(place, 11 * s, int(260 * s)), 11 * s, g_th->accent);
		if (!d.system.empty() && Upper(d.system) != place)
			c.Text(tx + pw, int(16 * s), c.Fit("  |  " + Upper(d.system), 11 * s, int(200 * s)), 11 * s, Mix(kBg, g_th->accent, 0.55f));
		const int hw = c.Text(tx, int(32 * s), a_title, 23 * s, kText);
		if (!a_count.empty()) c.Text(tx + hw + int(10 * s), int(40 * s), a_count, 15 * s, kMuted);
		if (!d.date.empty()) {
			const std::string date = c.Fit(Upper(d.date), 11 * s, int(150 * s));
			c.Text(W - pad - c.TextWidth(date, 11 * s), int(22 * s), date, 11 * s, g_th->accent);
		}
		if (!d.time.empty()) c.Text(W - pad - c.TextWidth(d.time, 13 * s), int(39 * s), d.time, 13 * s, g_th->accent);
		c.Fill(pad, int(66 * s), W - 2 * pad, std::max(1, int(s)), kRule);
	}

	std::vector<int> Board::Factions(const BoardData& d) const
	{
		// the design's order: Constellation, UC, Freestar, Ryujin, Trackers Alliance, Crimson Fleet (no tile for "all":
		// unfiltered is the start, a faction filters, the same one again takes the filter away; Michael)
		static constexpr int kOrder[6] = { 6, 1, 2, 3, 5, 4 };
		bool has[7] = {};
		for (const auto& m : d.missions)
			if ((m.state == 0 || m.state == 3) && m.faction >= 0 && m.faction < 7) has[m.faction] = true;
		std::vector<int> out;
		for (int f : kOrder)
			if (has[f] || f == m_filter) out.push_back(f);
		// only missions without a faction: no row
		return out;
	}

	// the key bar as the phone draws its own (StarPhone Pro Max prompts, the geometry Fleet Link took over): a rule,
	// then framed keys with their labels from the right
	void Board::DrawFoot(Canvas& c, float, const std::string& a_left, const std::vector<std::pair<std::string, std::string>>& a_prompts)
	{
		auto a_keys = a_prompts;
		for (auto& [key, label] : a_keys) key = PhoneMouse::PromptName(key, m_mouse, g_german);
		const int   W = c.W(), H = m_h;
		const float ref = W > H ? std::min(float(H) * 1.07f, float(W) * 737.0f / 775.0f) : float(std::min(W, H));
		const float gs = ref / 737.0f;
		const int   pad = int(ref * 0.05f);
		const float full = float(H) / 0.9235f;
		const int   promptH = int(full * 0.08f), promptTop = H - promptH - int(full * 0.015f);
		float       pf = std::max(12.0f, std::min(full * 0.034f, 25.0f * gs));
		// arrows are drawn (the game's font has them only tiny): their width in a key box
		auto arrowsOf = [](const std::string& key) {
			std::vector<int> arrows;
			for (std::size_t i = 0; i + 2 < key.size() && key.compare(i, 2, "\xE2\x86") == 0; i += 3) arrows.push_back((unsigned char)key[i + 2] - 0x90);  // 0 left, 1 up, 2 right, 3 down
			return arrows;
		};
		auto keyW = [&](const std::string& key, float f) {
			const auto arrows = arrowsOf(key);
			return arrows.empty() ? c.TextWidth(key, f * 0.85f) + int(f * 0.8f) : int(float(arrows.size()) * f * 0.75f + f * 0.5f);
		};
		auto width = [&](float f) {
			int w = 0;
			for (const auto& [key, label] : a_keys) w += c.TextWidth(label, f) + keyW(key, f) + int(f * 0.4f) + int(f * 1.1f);
			return w;
		};
		while (pf > 8.0f && width(pf) > W - 2 * pad) pf *= 0.94f;
		// the note stands above the bar: the bottom edge of the phone is hard to read
		if (!a_left.empty()) {
			const float lf = std::max(10.0f, 13.0f * gs);
			c.Text(pad, promptTop - int(lf * 1.7f), c.Fit(a_left, lf, W - 2 * pad), lf, kMuted);
		}
		c.Fill(pad, promptTop, W - 2 * pad, 1, kRule);
		const int boxH = int(pf * 1.45f), by = promptTop + (promptH - boxH) / 2;
		int       x = W - pad;
		for (auto it = a_keys.rbegin(); it != a_keys.rend(); ++it) {
			x -= c.TextWidth(it->second, pf);
			c.Text(x, by + int(pf * 0.2f), it->second, pf, kText);
			const int kw = keyW(it->first, pf);
			x -= kw + int(pf * 0.4f);
			c.Frame(x, by, kw, boxH, 2, kText);
			PhoneMouse::AddPrompt(m_targets, it->first, x, by, kw, kw + int(pf * 0.4f) + c.TextWidth(it->second, pf), boxH);
			const auto arrows = arrowsOf(it->first);
			if (arrows.empty()) c.Text(x + int(pf * 0.4f), by + int(pf * 0.28f), it->first, pf * 0.85f, kText);
			else {
				Pen p{ c, 0, 0, 1, std::max(1.5f, pf * 0.09f), kText };
				for (std::size_t i = 0; i < arrows.size(); ++i) {
					const float cx = float(x) + pf * 0.25f + pf * 0.75f * (float(i) + 0.5f), cy = float(by) + float(boxH) / 2, r = pf * 0.27f, h = pf * 0.16f;
					switch (arrows[i]) {
					case 0: p.Seg(cx + r, cy, cx - r, cy), p.Seg(cx - r, cy, cx - r + h, cy - h), p.Seg(cx - r, cy, cx - r + h, cy + h); break;
					case 1: p.Seg(cx, cy + r, cx, cy - r), p.Seg(cx, cy - r, cx - h, cy - r + h), p.Seg(cx, cy - r, cx + h, cy - r + h); break;
					case 2: p.Seg(cx - r, cy, cx + r, cy), p.Seg(cx + r, cy, cx + r - h, cy - h), p.Seg(cx + r, cy, cx + r - h, cy + h); break;
					default: p.Seg(cx, cy - r, cx, cy + r), p.Seg(cx, cy + r, cx - h, cy + r - h), p.Seg(cx, cy + r, cx + h, cy + r - h); break;
					}
				}
			}
			x -= int(pf * 1.1f);
		}
	}

	void Board::DrawHome(Canvas& c, float s, const BoardData& d)
	{
		DrawHeader(c, s, d, "MISSION BOARD", "");
		int board = 0, accepted = 0, later = 0, cat[5] = {}, catLater[5] = {};
		for (const auto& m : d.missions) {
			if (!Shown(m)) continue;
			if (m.state == 0) ++board, ++cat[m.category];
			if (m.state == 3) ++later, ++catLater[m.category];
			if (m.state == 1) ++accepted;
		}
		auto X = [&](float v) { return int(std::lround(v * s)); };

		// the faction row (left-aligned; the ones not chosen half transparent while a filter is on)
		m_rowFactions = Factions(d);
		const int rowN = int(m_rowFactions.size());
		if (rowN == 0) m_inRow = false;
		m_frow = std::clamp(m_frow, 0, std::max(0, rowN - 1));
		// the design's size; only if all six are there at once a little smaller
		const float k = std::min(1.0f, 582.0f / (97.0f * float(std::max(1, rowN)) - 8.0f));
		const int   fy = X(78), fh = X(93.0f * k), fw = X(89.0f * k);
		for (int i = 0; i < rowN && i < 7; ++i) {
			const int   f = m_rowFactions[i];
			const int   fx = X(30.0f + 97.0f * k * float(i));
			m_targets.Add(kTargetFaction + i, fx, fy, fw, fh);
			// filtered out: half transparent and less colourful
			const bool  off = m_filter > 0 && f != m_filter;
			const float a = off ? 0.5f : 0.96f;
			if (f > 0 && !Assets::Row(f).Empty()) c.Cover(Assets::Row(f), fx, fy, fw, fh, a, off ? 0.3f : 1.0f);
			else {
				// the globe: all missions, in the phone's amber
				c.Fill(fx, fy, fw, fh, { 16, 22, 32 }, a);
				const float is = 50 * s;
				DrawIcon(c, 9, float(fx) + (float(fw) - is) / 2, float(fy) + (float(fh) - X(3) - is) / 2, is, Mix({ 16, 22, 32 }, kThemes[0].accent, a));
				c.Fill(fx, fy + fh - X(3), fw, X(3), kThemes[0].accent, a);
			}
			if (m_inRow && m_frow == i) c.Frame(fx - X(3), fy - X(3), fw + X(6), fh + X(6), std::max(2, X(2)), kSel);
		}

		// the tiles: two rows of three
		const int tw = X(184), top = X(107), bot = X(41);
		for (int i = 0; i < 6; ++i) {
			const int  x = X(31.0f + 194.0f * float(i % 3)), y = X(i < 3 ? 180.0f : 338.0f), th = top + bot;
			const int  catI = kTileCat[i];
			m_targets.Add(kTargetTile + i, x, y, tw, th);
			const int  n = catI == kAll ? board : catI == kAccepted ? accepted : cat[catI];
			const int  nl = catI == kAll ? later : catI == kAccepted ? 0 : catLater[catI];
			const bool act = !m_inRow && m_tile == i, acc = catI == kAccepted, empty = n == 0 && nl == 0;
			const float is = 46 * s;
			Rgb topC, botC, frameC, iconC, labelC, subC;
			if (acc) {
				topC = act ? Rgb{ 26, 58, 40 } : Rgb{ 17, 24, 33 }, botC = act ? kGreen : Rgb{ 22, 30, 41 };
				frameC = kGreen, iconC = kGreen, labelC = act ? kDark : kGreen, subC = labelC;
			} else if (act) {
				topC = g_th->actTop, botC = g_th->actBot, frameC = g_th->frame, iconC = g_th->actIcon, labelC = g_th->actInk;
				subC = Mix(g_th->actBot, g_th->actInk, 0.7f);
			} else {
				topC = g_th->inTop, botC = g_th->inBot, frameC = g_th->frame, iconC = g_th->icon, labelC = g_th->label, subC = g_th->sub;
			}
			if (empty && !acc) {
				// nothing in it: grey (Michael)
				topC = act ? Rgb{ 52, 56, 62 } : Rgb{ 20, 23, 28 }, botC = act ? Rgb{ 120, 124, 130 } : Rgb{ 30, 33, 39 };
				frameC = act ? Rgb{ 140, 144, 150 } : Rgb{ 64, 68, 75 }, iconC = act ? Rgb{ 170, 174, 180 } : Rgb{ 84, 88, 95 };
				labelC = act ? Rgb{ 20, 22, 26 } : Rgb{ 104, 108, 115 }, subC = act ? Rgb{ 40, 42, 46 } : Rgb{ 84, 88, 95 };
			}
			c.Frame(x - 1, y - 1, tw + 2, th + 2, std::max(1, X(1)), frameC);
			const int fac = m_filter > 0 ? m_filter : 0;
			// a faction chosen: its picture on the "all" tile, selected or not (Michael)
			if (!acc && i == 0 && fac > 0 && !Assets::Active(fac).Empty()) c.Cover(Assets::Active(fac), x, y, tw, top);
			else {
				c.Fill(x, y, tw, top, topC, act ? 1.0f : 0.9f);
				const int icon = i;
				const Rgb ic = iconC;
				DrawIcon(c, icon, float(x) + (float(tw) - is) / 2, float(y) + (float(top) - is) / 2, is, ic);
			}
			c.Fill(x, y + top, tw, bot, botC, act ? 1.0f : 0.92f);
			// the count at the bottom right of the picture part
			if (n > 0 || nl > 0) {
				const std::string num = nl > 0 && n == 0 ? std::format("+{}", nl) : std::to_string(n);
				const Rgb         nc = acc ? (act ? kText : kGreen) : (act ? g_th->actIcon : g_th->icon);
				c.Text(x + tw - X(9) - c.TextWidth(num, 12 * s), y + top - X(20), num, 12 * s, nc);
			}
			std::string sub = TileSub(i);
			if (nl) sub = std::format("{} {}", nl, Tr("only at the pick up location", "nur am Abholort"));
			const int ly = y + top + (sub.empty() ? X(15) : X(8));
			c.TextCentered(x + tw / 2, ly, TileName(i), 10.5f * s, labelC);
			if (!sub.empty()) c.TextCentered(x + tw / 2, ly + X(15), c.Fit(sub, 8.5f * s, tw - X(10)), 8.5f * s, subC);
		}
		if (!d.fault.empty()) c.Text(X(30), X(492), c.Fit(Tr("Read error: ", "Lesefehler: ") + d.fault, 9 * s, c.W() - X(60)), 9 * s, kFaint);

		std::vector<std::pair<std::string, std::string>> keys{ { "↑↓←→", Tr("Select", "Wählen") } };
		if (m_inRow && m_frow < rowN)
			keys.push_back({ "Enter", (m_rowFactions[m_frow] == 0 || m_filter == m_rowFactions[m_frow]) ? Tr("Show all", "Alle zeigen") : Tr("Filter", "Filtern") });
		else keys.push_back({ "Enter", Tr("Open", "Öffnen") });
		keys.push_back({ Tr("Backspace", "Rücktaste"), Tr("Back", "Zurück") });
		DrawFoot(c, s, m_inRow && m_frow < rowN ? FactionName(m_rowFactions[m_frow]) : "", keys);
	}

	void Board::DrawCategory(Canvas& c, float s, const BoardData& d)
	{
		const auto  tabs = Tabs(d);
		const auto  rows = Rows(d);
		std::string title = m_cat == kAll ? Tr("ALL MISSIONS", "ALLE MISSIONEN") : m_cat == kAccepted ? Tr("ACCEPTED", "ANGENOMMEN") : CatName(m_cat);
		DrawHeader(c, s, d, title, std::to_string(tabs[0].n));
		const int pad = int(30 * s), W = c.W();

		// filter tabs
		int tx = pad, ty = int(76 * s);
		for (int i = 0; i < int(tabs.size()); ++i) {
			const std::string label = std::format("{} {}", tabs[i].name, tabs[i].n);
			const int         w = c.TextWidth(label, 11 * s) + int(18 * s), h = int(22 * s);
			if (tx + w > W - pad) break;
			m_targets.Add(kTargetTab + i, tx, ty - int(4 * s), w + int(6 * s), h + int(8 * s));
			if (i == m_tab) c.Fill(tx, ty, w, h, kAmber);
			c.Frame(tx, ty, w, h, std::max(1, int(s)), i == m_tab ? kAmber : kRule);
			c.Text(tx + int(9 * s), ty + int(4 * s), label, 11 * s, i == m_tab ? kDark : kMuted);
			tx += w + int(6 * s);
		}

		// the list
		const int lx = pad, ly = int(108 * s), lw = int(262 * s), rh = int(44 * s), rg = int(3 * s);
		const int listBottom = m_h - int(float(m_h) / 0.9235f * 0.095f) - int(14 * s);
		const int visible = std::max(1, (listBottom - ly) / (rh + rg));
		if (m_row < m_scroll) m_scroll = m_row;
		if (m_row >= m_scroll + visible) m_scroll = m_row - visible + 1;
		m_scroll = std::clamp(m_scroll, 0, std::max(0, int(rows.size()) - visible));
		if (rows.empty())
			c.Text(lx, ly + int(8 * s), m_cat == kAccepted ? Tr("No accepted missions.", "Keine angenommenen Missionen.") : Tr("No missions here.", "Keine Missionen hier."), 13 * s, kMuted);
		for (int i = m_scroll; i < int(rows.size()) && i < m_scroll + visible; ++i) {
			const Mission& m = *rows[i];
			const int      y = ly + (i - m_scroll) * (rh + rg);
			const bool     sel = i == m_row, later = m.state == 3;
			m_targets.Add(kTargetRow + i, lx, y, lw, rh + rg);
			c.Fill(lx, y, lw, rh, sel ? kRowSel : kRow, 0.85f);
			c.Fill(lx, y, int(4 * s), rh, KindColor(m));
			if (sel) c.Frame(lx - int(2 * s), y - int(2 * s), lw + int(4 * s), rh + int(4 * s), std::max(2, int(2 * s)), m_focus == 0 ? kSel : kFaint);
			const Rgb   ink = later ? kFaint : kText;
			std::string sub = KindName(m.kind);
			if (later) sub += m.pickup.empty() ? std::string(Tr(" · at the pick up location", " · am Abholort")) : std::string(Tr(" · pick up at ", " · Abholung in ")) + m.pickup;
			else if (m.state == 1) sub += std::format(" · {} {}", Tr("stage", "Stufe"), m.stage);
			{
				float tf = 13 * s;
				while (tf > 10.5f * s && c.TextWidth(m.title, tf) > lw - int(20 * s)) tf -= 0.5f * s;
				c.Text(lx + int(12 * s), y + int(7 * s) + int((13 * s - tf) / 2), c.Fit(m.title, tf, lw - int(20 * s)), tf, ink);
			}
			c.Text(lx + int(12 * s), y + int(26 * s), c.Fit(sub, 10 * s, lw - int(20 * s)), 10 * s, kMuted);
		}
		if (int(rows.size()) > visible) {
			const std::string more = std::format("{}–{} von {}", m_scroll + 1, std::min(int(rows.size()), m_scroll + visible), rows.size());
			c.Text(lx, listBottom - int(2 * s), more, 10 * s, kFaint);
		}

		// the detail panel
		const int px = lx + lw + int(14 * s), py = ly, pw = W - pad - px, ph = listBottom - ly;
		if (pw > 40 && !rows.empty()) {
			const Mission& m = *rows[m_row];
			const Rgb      edge = m.state == 3 ? kOff : m.state == 1 ? kGreen : kAmber;
			c.Fill(px, py, pw, ph, kTile, 0.92f);
			c.Fill(px, py, int(3 * s), ph, edge);
			const int ix = px + int(14 * s), iw = pw - int(24 * s);
			int       y = py + int(10 * s);
			c.Text(ix, y, Upper(KindName(m.kind)) + (m.category < 4 ? " · " + std::string(CatName(m.category)) : ""), 10 * s, kMuted);
			y += int(18 * s);
			for (const auto& line : c.Wrap(m.title, 17 * s, iw, 3)) {
				c.Text(ix, y, line, 17 * s, kText);
				y += int(22 * s);
			}
			y += int(8 * s);
			// the label column is as wide as the widest label (game labels like "Your Passenger Space" are long), at most 45 %
			std::vector<std::string> labels;
			for (const auto& kvp : m.details) labels.push_back(kvp.first);
			if (g_debug) labels.insert(labels.end(), { Tr("Status", "Status"), "Form-ID", "Editor-ID" });
			int lw = int(60 * s);
			for (const auto& l : labels) lw = std::max(lw, c.TextWidth(l, 11 * s));
			lw = std::min(lw + int(12 * s), iw * 45 / 100);
			auto kv = [&](const char* a_k, const std::string& a_v, Rgb a_c) {
				c.Text(ix, y + int(1 * s), c.Fit(a_k, 11 * s, lw - int(8 * s)), 11 * s, kMuted);
				c.Text(ix + lw, y, c.Fit(a_v, 12 * s, iw - lw), 12 * s, a_c);
				y += int(20 * s);
			};
			if (!m.description.empty()) {
				// as many lines as fit above the rows and the button; paragraphs of the game's text kept
				const int rows = int(labels.size());
				const int below = rows * int(20 * s) + (m.state == 3 ? 7 * int(16 * s) : 0) + int(28 * s) + int(10 * s) + int(16 * s);
				int       left = std::max(1, (py + ph - below - y) / int(17 * s));
				std::vector<std::string> paras;
				for (auto& para : Split(m.description, '\n'))
					if (!Trim(para).empty()) paras.push_back(para);
				for (std::size_t pi = 0; pi < paras.size() && left > 0; ++pi) {
					const auto lines = c.Wrap(paras[pi], 12 * s, iw, left);
					for (const auto& line : lines) {
						c.Text(ix, y, line, 12 * s, { 181, 188, 198 });
						y += int(17 * s);
					}
					left -= int(lines.size());
					if (pi + 1 < paras.size()) y += int(5 * s);
				}
				y += int(8 * s);
			}
			for (const auto& [k, v] : m.details) kv(k.c_str(), v, kText);
			if (g_debug) {
				kv(Tr("Status", "Status"), StateText(m), m.state == 1 ? kGreen : m.state == 3 ? kFaint : kSoft);
				kv("Form-ID", std::format("{:08X}", m.id), kSoft);
				kv("Editor-ID", m.edid, kSoft);
			}
			if (m.state == 3) {
				y += int(6 * s);
				const std::string note = Tr("Land or dock at the pick up location to accept this mission.", "Lande oder docke am Abholort an, um diese Mission anzunehmen.");
				for (const auto& line : c.Wrap(note, 11 * s, iw, 6)) {
					c.Text(ix, y, line, 11 * s, { 181, 188, 198 });
					y += int(16 * s);
				}
			}
			// the button
			const int   bh = int(28 * s), by = py + ph - bh - int(10 * s);
			std::string label = m.state == 0 ? Tr("Accept", "Annehmen") : m.state == 3 ? Tr("Accept at the pick up location", "Annehmen am Abholort") : Tr("Accepted", "Angenommen");
			const int   bw = std::min(iw, c.TextWidth(label, 12 * s) + int(20 * s));
			const bool  focus = m_focus == 1 && m.state == 0;
			if (m.state == 0) m_targets.Add(kTargetAccept, ix, by, bw, bh);
			c.Fill(ix, by, bw, bh, focus ? kGreenDark : kButton);
			c.Frame(ix, by, bw, bh, std::max(1, int(s)), focus ? kGreenLine : kButtonLine);
			if (focus) c.Frame(ix - int(3 * s), by - int(3 * s), bw + int(6 * s), bh + int(6 * s), std::max(2, int(2 * s)), kSel);
			c.Text(ix + int(10 * s), by + int(7 * s), label, 12 * s, m.state == 0 ? kText : m.state == 1 ? kGreen : kFaint);
		}

		std::vector<std::pair<std::string, std::string>> keys;
		if (m_focus == 1) keys = { { "Enter", Tr("Accept", "Annehmen") }, { Tr("Backspace", "Rücktaste"), Tr("Cancel", "Abbrechen") } };
		else {
			if (tabs.size() > 1) keys.push_back({ "←→", "Filter" });
			keys.push_back({ "↑↓", "Mission" });
			if (m_selState == 0) keys.push_back({ "Enter", Tr("Accept", "Annehmen") });
			keys.push_back({ Tr("Backspace", "Rücktaste"), Tr("Overview", "Übersicht") });
		}
		DrawFoot(c, s, "", keys);
	}

	void Board::DrawOptions(Canvas& c, float s, const BoardData& d)
	{
		DrawHeader(c, s, d, Tr("OPTIONS", "OPTIONEN"), "");
		const int pad = int(30 * s), W = c.W(), rh = int(54 * s);
		int       y = int(86 * s);
		for (int i = 0; i < 3; ++i) {
			const bool sel = m_opt == i;
			m_targets.Add(kTargetOption + i, pad, y, W - 2 * pad, rh + int(10 * s));
			c.Fill(pad, y, W - 2 * pad, rh, sel ? kRowSel : kRow, 0.9f);
			if (sel) c.Frame(pad - int(2 * s), y - int(2 * s), W - 2 * pad + int(4 * s), rh + int(4 * s), std::max(2, int(2 * s)), kSel);
			if (i == 0) {
				c.Text(pad + int(14 * s), y + int(9 * s), Tr("Language", "Sprache"), 15 * s, kText);
				c.Text(pad + int(14 * s), y + int(31 * s), Tr("Language of the mission board", "Sprache des Mission Boards"), 10 * s, kMuted);
				// two choices at the right, the current one filled
				int x = W - pad - int(14 * s);
				for (int k = 1; k >= 0; --k) {
					const char* label = k == 0 ? "English" : "Deutsch";
					const bool  on = (k == 1) == g_german;
					const int   w = c.TextWidth(label, 12 * s) + int(20 * s), h = int(26 * s);
					x -= w;
					m_targets.Add(kTargetValue + i * 10 + k, x, y, w, rh);
					if (on) c.Fill(x, y + (rh - h) / 2, w, h, kAmber);
					c.Frame(x, y + (rh - h) / 2, w, h, std::max(1, int(s)), on ? kAmber : kRule);
					c.Text(x + int(10 * s), y + (rh - h) / 2 + int(6 * s), label, 12 * s, on ? kDark : kMuted);
					x -= int(8 * s);
				}
			} else if (i == 1) {
				c.Text(pad + int(14 * s), y + int(9 * s), Tr("Show test info", "Testinfos anzeigen"), 15 * s, kText);
				c.Text(pad + int(14 * s), y + int(31 * s), Tr("Status, form ID and editor ID in the mission details", "Status, Form-ID und Editor-ID in den Missionsdetails"), 10 * s, kMuted);
				int x = W - pad - int(14 * s);
				for (int k = 1; k >= 0; --k) {
					const char* label = k == 0 ? Tr("Off", "Aus") : Tr("On", "An");
					const bool  on = (k == 1) == g_debug;
					const int   w = c.TextWidth(label, 12 * s) + int(20 * s), h = int(26 * s);
					x -= w;
					m_targets.Add(kTargetValue + i * 10 + k, x, y, w, rh);
					if (on) c.Fill(x, y + (rh - h) / 2, w, h, kAmber);
					c.Frame(x, y + (rh - h) / 2, w, h, std::max(1, int(s)), on ? kAmber : kRule);
					c.Text(x + int(10 * s), y + (rh - h) / 2 + int(6 * s), label, 12 * s, on ? kDark : kMuted);
					x -= int(8 * s);
				}
			} else {
				c.Text(pad + int(14 * s), y + int(9 * s), Tr("Raw data to the log", "Rohdaten ins Log"), 15 * s, kText);
				c.Text(pad + int(14 * s), y + int(31 * s), Tr("For testing: the quests' bytes and stages go to StarPhoneMissionBoard.log", "Zum Testen: Bytes und Stufen der Quests kommen in StarPhoneMissionBoard.log"), 10 * s, kMuted);
			}
			y += rh + int(10 * s);
		}
		c.Text(pad, y + int(4 * s), Tr("Prototype ", "Prototyp ") + d.version, 10 * s, kFaint);
		DrawFoot(c, s, "", m_opt <= 1 ? std::vector<std::pair<std::string, std::string>>{ { "←→", Tr("Change", "Ändern") }, { Tr("Backspace", "Rücktaste"), Tr("Overview", "Übersicht") } }
		                               : std::vector<std::pair<std::string, std::string>>{ { "Enter", Tr("Write", "Schreiben") }, { Tr("Backspace", "Rücktaste"), Tr("Overview", "Übersicht") } });
	}

	void Board::StartOpen()
	{
		m_anim = 1, m_animT0 = NowMs();
	}

	void Board::StartFade()
	{
		if (m_last.Empty()) return;
		m_prev = m_last;
		m_anim = 2, m_animT0 = NowMs();
	}

	Image Board::Draw(const BoardData& d, int a_w, int a_h)
	{
		Canvas c(std::max(16, a_w), std::max(16, a_h));
		const float k = float(c.H()) / 566.0f;
		m_h = std::max(16, c.H() - int(float(std::clamp(d.bottomMargin, 0, 200)) * k));
		const float s = std::min(float(c.W()) / 636.0f, float(c.H()) / 566.0f);
		// a filter that has no missions any more is dropped
		if (m_filter >= 0) {
			bool any = false;
			for (const auto& m : d.missions) any = any || (m.faction == m_filter && m.state != 2);
			if (!any) m_filter = -1;
		}
		UseTheme(m_filter);
		// background: dark blue with a faint 40 px grid
		c.VGradient(0, 0, c.W(), c.H(), kBg, kBgLow);
		const int step = std::max(8, int(40 * s));
		for (int x = 0; x < c.W(); x += step) c.Fill(x, 0, 1, c.H(), kGridLine, 0.6f);
		for (int y = 0; y < c.H(); y += step) c.Fill(0, y, c.W(), 1, kGridLine, 0.6f);
		// the phone's scan lines (StarPhone Pro Max FillBackground, as Squad Link): every fourth screen row a little
		// lighter, counted on the screen, so shifted by the status bar above the canvas
		const int top = StatusBarHeight(c.H());
		for (int y = 0; y < c.H(); ++y)
			if ((y + top) % 4 == 0) c.Fill(0, y, c.W(), 1, kInk, 0.025f);
		Image bg;
		if (m_anim == 1) bg = c.Pixels();
		if (m_view == 1) Clamp(d);
		m_targets.Clear();
		if (m_view == 0) DrawHome(c, s, d);
		else if (m_view == 2) DrawOptions(c, s, d);
		else DrawCategory(c, s, d);
		Image out = c.Take();

		// the animations: opening (the page rises a little and comes in) and the cross-fade (filter, page changes)
		if (m_anim != 0) {
			const float dur = m_anim == 1 ? 420.0f : 240.0f;
			const float p = std::clamp(float(NowMs() - m_animT0) / dur, 0.0f, 1.0f);
			const float e = 1.0f - (1.0f - p) * (1.0f - p) * (1.0f - p);  // ease out
			if (p >= 1.0f) m_anim = 0, m_prev = {};
			else if (m_anim == 1 && bg.w == out.w && bg.h == out.h) {
				const int dy = int((1.0f - e) * 18.0f * s);
				Image     mix = bg;
				for (int y = 0; y < out.h; ++y) {
					const int sy = y - dy;
					if (sy < 0) continue;
					for (int x = 0; x < out.w; ++x) {
						const std::size_t o = (std::size_t(y) * std::size_t(out.w) + std::size_t(x)) * 4, i = (std::size_t(sy) * std::size_t(out.w) + std::size_t(x)) * 4;
						for (int ch = 0; ch < 3; ++ch) mix.rgba[o + ch] = uint8_t(float(bg.rgba[o + ch]) + (float(out.rgba[i + ch]) - float(bg.rgba[o + ch])) * e);
					}
				}
				out = std::move(mix);
			} else if (m_anim == 2 && m_prev.w == out.w && m_prev.h == out.h) {
				for (std::size_t i = 0; i < out.rgba.size(); ++i)
					if ((i & 3) != 3) out.rgba[i] = uint8_t(float(m_prev.rgba[i]) + (float(out.rgba[i]) - float(m_prev.rgba[i])) * e);
			}
		}
		m_last = out;
		return out;
	}
}
