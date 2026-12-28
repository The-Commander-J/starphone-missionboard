// The Mission Board as a drawn page (Entwurf v2): a start page of category tiles, and per category a list of missions
// with filter tabs and a detail panel. Plain C++ without game or Windows headers, so the test draws it on Linux.
#pragma once

#include "core/canvas.h"
#include "core/pointer.h"

#include <cstdint>
#include <utility>
#include <string>
#include <vector>

namespace MB
{
	// one mission as the plugin read it from the game
	struct Mission
	{
		uint32_t    id = 0;
		std::string title, kind, edid;  // kind: "bounty", "cargo" ... (KindName; the filter tabs)
		int         category = 4;       // 0 Kampf, 1 Transport, 2 Erkundung, 3 Verdeckt, 4 Sonstige
		int         state = 0;          // 0 on the board, 1 accepted, 3 only at a pickup place
		int         stage = 0;
		std::string description;  // a short text under the title
		std::vector<std::pair<std::string, std::string>> details;  // label, value: shown first in the panel
		int         faction = 0;  // 0 none, 1 UC (SysDef, Vanguard), 2 Freestar, 3 Ryujin, 4 Crimson Fleet, 5 Trackers Alliance, 6 Constellation
		std::string pickup;  // state 3: the nearest pick up location ("Akila City"); also the first detail row
	};

	struct BoardData
	{
		std::string          place, system, date;
		std::string          time;  // the clock under the date ("18:46 UTC")
		std::string          pickupNote;  // under the tiles: where cargo and passengers can be taken here
		bool                 atPickup = false;
		std::vector<Mission> missions;
		std::string          version, fault;
		int                  bottomMargin = 0;   // pixels at the bottom the phone's frame covers (at 566 high)
	};

	// what a key asks the plugin to do
	struct Action
	{
		enum Type { kNone, kAccept, kRefresh, kRawDump, kLanguage, kDebug } type = kNone;  // kLanguage: id 1 German, 0 English; kDebug: id 1 on
		uint32_t id = 0;
	};

	inline constexpr int kAll = 8, kAccepted = 9;

	// the board's language: English unless the player picks German in the options
	void        SetGerman(bool a_on);
	bool        German();
	void        SetDebug(bool a_on);  // test rows (status, form and editor ID) in the detail panel
	bool        Debug();
	inline const char* Tr(const char* a_en, const char* a_de) { return German() ? a_de : a_en; }
	// a mission kind ("bounty", "cargo" ...) in the board's language
	std::string KindName(const std::string& a_key);

	class Board
	{
	public:
		// a key (STARPHONE_KEY_* 1 up, 2 down, 3 left, 4 right, 5 enter, 6 back); false: not used (Back on the start
		// page leaves the app)
		bool Key(int a_key, Action& a_action);

		// the mouse, on the picture drawn last. Point: the cursor moved there; true: the page looks different now.
		// Click: like Key. a_back: the prompt of Back was clicked, which the caller sends as the right mouse button
		bool Point(float a_x, float a_y);
		bool Click(float a_x, float a_y, Action& a_action, bool& a_back);
		bool SetMouse(bool a_on);  // the prompts name the mouse buttons; true: that is a change
		const PhoneMouse::Targets& Targets() const { return m_targets; }

		enum Target
		{
			kTargetFaction = 100,  // + place in the row
			kTargetTile = 200,     // + tile
			kTargetTab = 300,      // + filter tab
			kTargetAccept = 400,
			kTargetOption = 500,   // + row
			kTargetValue = 600,    // + row * 10 + value (language: 1 German, test info: 1 on)
			kTargetRow = 1000,     // + mission of the list
		};

		// the page as a picture of a_w x a_h
		Image Draw(const BoardData& a_data, int a_w, int a_h);

		void Home() { m_view = 0; }
		// the opening animation (the tiles come in); later Draw calls show its frames
		void StartOpen();
		bool Animating() const { return m_anim != 0; }
		void Options() { m_view = 2, m_opt = 0; }
		bool AtHome() const { return m_view == 0; }

	private:
		struct Tab
		{
			std::string name;
			int         n = 0;
		};
		std::vector<const Mission*> Rows(const BoardData& a_data) const;  // the category's missions under the tab
		std::vector<Tab>            Tabs(const BoardData& a_data) const;
		void                        Clamp(const BoardData& a_data);

		void DrawHeader(Canvas& c, float s, const BoardData& d, const std::string& a_title, const std::string& a_count);
		void DrawHome(Canvas& c, float s, const BoardData& d);
		void DrawCategory(Canvas& c, float s, const BoardData& d);
		void DrawOptions(Canvas& c, float s, const BoardData& d);
		void DrawFoot(Canvas& c, float s, const std::string& a_left, const std::vector<std::pair<std::string, std::string>>& a_keys);

		void StartFade();    // a cross-fade from the last picture to the next (filter and page changes)
		std::vector<int> Factions(const BoardData& a_data) const;  // the faction row: factions with missions on the board
		bool             Shown(const Mission& m) const { return m_filter < 0 || m.faction == m_filter; }

		int m_h = 0;         // height in use (the picture minus the bottom margin)
		int m_filter = -1;   // the faction filter (-1 none: the globe, 1.. a faction)
		bool m_inRow = false;  // start: the cursor is in the faction row
		int  m_frow = 0;       // its place in the row
		int  m_rowN = 0;       // tiles in the row at the last Draw
		std::vector<int> m_rowFactions;
		int   m_anim = 0;      // 0 none, 1 opening, 2 cross-fade
		long long m_animT0 = 0;  // its start (ms, steady clock)
		Image m_prev, m_last;  // the picture before the fade, the last one drawn
		int m_view = 0;      // 0 start, 1 category, 2 options
		int m_tile = 0;      // start: 0..5 tiles, 6 refresh, 7 options
		int m_opt = 0;       // options: 0 language, 1 raw dump
		int m_cat = kAll;    // the open category
		int m_tab = 0;       // filter tab
		int m_row = 0;       // selected mission
		int m_scroll = 0;    // first row shown
		int m_focus = 0;     // 0 list, 1 "Annehmen" in the panel

		// copied from the last Draw, for Key
		int      m_rowCount = 0, m_tabCount = 1;
		uint32_t m_selId = 0;
		int      m_selState = -1;
		std::vector<std::pair<uint32_t, int>> m_rowInfo;  // id and state of every mission in the list

		bool PointAt(int a_id, bool a_click, Action& a_action);

		PhoneMouse::Targets m_targets;
		int                 m_hover = PhoneMouse::Targets::kNone;
		bool                m_mouse = false;
	};
}
