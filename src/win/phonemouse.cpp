#include "win/phonemouse.h"

#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#	define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>

namespace PhoneMouse
{
	namespace
	{
		using Read_t = UINT(WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
		using Def_t = LRESULT(WINAPI*)(HWND, UINT, WPARAM, LPARAM);
		using Call_t = LRESULT(WINAPI*)(WNDPROC, HWND, UINT, WPARAM, LPARAM);

		Read_t g_read = nullptr;  // what PhoneTest.dll called before
		Def_t  g_def = nullptr;
		Call_t g_call = nullptr;

		// the cursor is put where we think it is: into the corner, some frames later (the phone adds up the moves of a
		// frame) back to its place
		enum class Sync
		{
			kDone,
			kCorner,   // the next move is a long one to the top left
			kWait,
			kRestore,  // the next move leads back
		};
		constexpr int       kSyncFrames = 3;
		constexpr LONG      kFar = 30000;       // counts; at the slowest speed still 6000 pixels
		constexpr ULONGLONG kKeyMs = 400;       // a key this soon after the wheel or a button came from it
		constexpr ULONGLONG kClickMs = 700;
		constexpr ULONG     kOurs = 0x53504D4E;  // moves made here (Nudge)
		constexpr ULONGLONG kMovedMs = 30;      // the page follows the cursor at most this often

		std::mutex g_lock;  // everything below
		bool       g_on = false, g_shown = false, g_prompts = false;
		bool       g_cursor = true;  // the moves are the cursor's, not the view's
		float      g_speed = 0.45f, g_w = 756, g_h = 756, g_top = 0;  // pixels per count, the phone's screen, the canvas's top on it
		float      g_x = -1, g_y = -1;
		bool       g_moved = false;
		ULONGLONG  g_movedAt = 0, g_usedAt = 0, g_outAt = 0, g_clickAt = 0;
		float      g_clickX = 0, g_clickY = 0;
		bool       g_clickCursor = false;
		Sync       g_sync = Sync::kDone;
		int        g_frames = 0;
		bool       g_nudge = false;

		// the packet the phone reads now
		struct Packet
		{
			HRAWINPUT h = nullptr;
			RAWMOUSE  m{};
			Sync      sync = Sync::kDone;  // what it was turned into
			LONG      dx = 0, dy = 0;      // what the phone got
		};
		Packet g_packet;

		void Place(float a_x, float a_y)
		{
			g_x = std::clamp(a_x, 0.0f, std::max(0.0f, g_w - 1));
			g_y = std::clamp(a_y, 0.0f, std::max(0.0f, g_h - 1));
		}

		// a_taken: the phone kept the packet from the game
		void Commit(bool a_taken)
		{
			std::lock_guard lk(g_lock);
			const Packet    p = g_packet;
			g_packet = {};
			if (!p.h) return;
			const USHORT b = p.m.usButtonFlags;
			const bool   relative = !(p.m.usFlags & MOUSE_MOVE_ABSOLUTE);
			if (!b) g_cursor = a_taken;  // nothing but a move: the phone keeps it only for its cursor
			if (!a_taken) return;
			const ULONGLONG now = GetTickCount64();
			if (g_x < 0) Place(g_w * 0.5f, g_h * 0.5f);  // where the phone puts it the first time
			if (g_cursor && relative) {
				if (p.sync == Sync::kDone || p.sync == Sync::kRestore) {
					if (p.sync == Sync::kRestore) Place(float(p.dx) * g_speed, float(p.dy) * g_speed), g_sync = Sync::kDone;
					else Place(g_x + float(p.dx) * g_speed, g_y + float(p.dy) * g_speed);
				} else {
					Place(g_x + float(p.m.lLastX) * g_speed, g_y + float(p.m.lLastY) * g_speed);  // made up for with the way back
					if (p.sync == Sync::kCorner) g_sync = Sync::kWait, g_frames = 0;
				}
				if ((p.m.lLastX || p.m.lLastY) && p.m.ulExtraInformation != kOurs) g_moved = g_prompts = true;
			}
			constexpr USHORT kDown = RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_RIGHT_BUTTON_DOWN | RI_MOUSE_MIDDLE_BUTTON_DOWN | RI_MOUSE_BUTTON_4_DOWN | RI_MOUSE_BUTTON_5_DOWN;
			if (b & (kDown | RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)) g_usedAt = now, g_prompts = true;
			if (b & RI_MOUSE_LEFT_BUTTON_DOWN) g_clickAt = now, g_clickX = g_x, g_clickY = g_y - g_top, g_clickCursor = g_cursor;
			if (b & RI_MOUSE_MIDDLE_BUTTON_DOWN) g_cursor = !g_cursor;  // the next move tells for sure
		}

		UINT WINAPI Read(HRAWINPUT a_h, UINT a_command, LPVOID a_data, PUINT a_size, UINT a_header)
		{
			const UINT got = g_read(a_h, a_command, a_data, a_size, a_header);
			if (a_command != RID_INPUT || !a_data || got == UINT(-1)) return got;
			auto* raw = static_cast<RAWINPUT*>(a_data);
			if (raw->header.dwType != RIM_TYPEMOUSE) return got;
			auto& m = raw->data.mouse;
			{
				std::lock_guard lk(g_lock);
				if (g_packet.h != a_h) {  // else read a second time
					g_packet = { a_h, m, g_on && g_shown ? g_sync : Sync::kDone, m.lLastX, m.lLastY };
					auto& p = g_packet;
					if (p.sync != Sync::kDone && (m.usFlags & MOUSE_MOVE_ABSOLUTE)) p.sync = Sync::kDone;
					// a packet with buttons waits for its turn: whether its move counts is not sure
					if (p.sync != Sync::kDone && (m.usButtonFlags || p.sync == Sync::kWait)) {
						p.sync = Sync::kWait;
						p.dx = p.dy = 0;
					} else if (p.sync == Sync::kCorner) {
						p.dx = p.dy = -kFar;
					} else if (p.sync == Sync::kRestore) {
						const float x = std::clamp(g_x + float(m.lLastX) * g_speed, 0.0f, std::max(0.0f, g_w - 1));
						const float y = std::clamp(g_y + float(m.lLastY) * g_speed, 0.0f, std::max(0.0f, g_h - 1));
						p.dx = LONG(std::lround(x / g_speed)), p.dy = LONG(std::lround(y / g_speed));
					}
				}
				m.lLastX = g_packet.dx, m.lLastY = g_packet.dy;
			}
			if (!g_def || !g_call) Commit(true);  // no way to tell
			return got;
		}

		bool Current(UINT a_msg, LPARAM a_l)
		{
			if (a_msg != WM_INPUT) return false;
			std::lock_guard lk(g_lock);
			return g_packet.h && g_packet.h == reinterpret_cast<HRAWINPUT>(a_l);
		}

		LRESULT WINAPI Def(HWND a_hwnd, UINT a_msg, WPARAM a_w, LPARAM a_l)
		{
			if (Current(a_msg, a_l)) Commit(true);
			return g_def(a_hwnd, a_msg, a_w, a_l);
		}

		LRESULT WINAPI Call(WNDPROC a_proc, HWND a_hwnd, UINT a_msg, WPARAM a_w, LPARAM a_l)
		{
			if (Current(a_msg, a_l)) Commit(false);
			return g_call(a_proc, a_hwnd, a_msg, a_w, a_l);
		}

		// replaces a function PhoneTest.dll imports by name; a_old is set before the first call can come
		template <class T>
		bool Patch(HMODULE a_module, const char* a_fn, T a_new, T& a_old)
		{
			auto*       base = reinterpret_cast<BYTE*>(a_module);
			const auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
			if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
			const auto& dir = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew)->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
			if (!dir.VirtualAddress) return false;
			for (auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp) {
				if (_stricmp(reinterpret_cast<const char*>(base + imp->Name), "USER32.dll") != 0 || !imp->OriginalFirstThunk) continue;
				const auto* names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->OriginalFirstThunk);
				auto*       addrs = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->FirstThunk);
				for (; names->u1.AddressOfData; ++names, ++addrs) {
					if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
					if (std::strcmp(reinterpret_cast<const char*>(reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData)->Name), a_fn) != 0) continue;
					DWORD old = 0;
					if (!VirtualProtect(&addrs->u1.Function, sizeof(addrs->u1.Function), PAGE_READWRITE, &old)) return false;
					a_old = reinterpret_cast<T>(addrs->u1.Function);
					addrs->u1.Function = reinterpret_cast<ULONG_PTR>(a_new);
					VirtualProtect(&addrs->u1.Function, sizeof(addrs->u1.Function), old, &old);
					return true;
				}
			}
			return false;
		}

		bool OurWindow()
		{
			DWORD pid = 0;
			GetWindowThreadProcessId(GetForegroundWindow(), &pid);
			return pid == GetCurrentProcessId();
		}

		// a move of nothing (there and back), so that the cursor does not wait in the corner for the player's next one
		void Nudge()
		{
			if (!OurWindow()) return;
			INPUT in[2] = {};
			in[0].type = in[1].type = INPUT_MOUSE;
			in[0].mi.dwFlags = in[1].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_MOVE_NOCOALESCE;
			in[0].mi.dx = 1, in[1].mi.dx = -1;
			in[0].mi.dwExtraInfo = in[1].mi.dwExtraInfo = kOurs;
			SendInput(2, in, sizeof(INPUT));
		}

		// PhoneTest.ini: the mouse, and the screen as the phone works it out (Ui::Render / StatusBar of StarPhone Pro Max)
		void ReadIni(const char* a_file)
		{
			static constexpr float kSpeeds[] = { 0.2f, 0.3f, 0.45f, 0.7f, 1.0f };  // Svc::Settings::kMouseSpeeds
			int                    mouse = 0, speed = 2, rotate = 0;
			float                  aspect = 1.0f, inset[4] = { 0, 0, 0, 0 };  // left, top, right, bottom
			std::ifstream          f(a_file);
			for (std::string line; std::getline(f, line);) {
				const auto from = line.find_first_not_of(" \t"), eq = line.find('=');
				if (from == std::string::npos || eq == std::string::npos || eq < from) continue;
				const auto  key = line.substr(from, eq - from);
				const char* v = line.c_str() + eq + 1;
				if (key == "mouse") mouse = std::atoi(v);
				else if (key == "mouse_speed") speed = std::atoi(v);
				else if (key == "screen_rotate") rotate = std::atoi(v);
				else if (key == "screen_aspect") aspect = float(std::atof(v));
				else if (key == "screen_inset_left") inset[0] = float(std::atof(v));
				else if (key == "screen_inset_top") inset[1] = float(std::atof(v));
				else if (key == "screen_inset_right") inset[2] = float(std::atof(v));
				else if (key == "screen_inset_bottom") inset[3] = float(std::atof(v));
			}
			for (auto& i : inset) i = std::clamp(i, 0.0f, 0.45f);
			aspect = std::clamp(aspect, 0.2f, 5.0f);
			rotate = ((rotate % 360) + 360) % 360 / 90 * 90;
			const int cw = rotate == 90 || rotate == 270 ? 1332 : 756;
			const int ch = std::max(16, int(std::lround(float(cw) * aspect)));
			const int ix = std::clamp(int(float(cw) * inset[0]), 0, cw - 16), iy = std::clamp(int(float(ch) * inset[1]), 0, ch - 16);
			g_on = mouse != 0;
			g_speed = kSpeeds[std::clamp(speed, 0, 4)];
			g_w = float(std::max(16, cw - ix - int(float(cw) * inset[2])));
			g_h = float(std::max(16, ch - iy - int(float(ch) * inset[3])));
			g_top = float(int(g_h * 0.018f) + int(std::max(14.0f, g_h * 0.04f) * 1.45f) + 1);
		}
	}

	void Install(const std::function<void(const std::string&)>& a_log)
	{
		const HMODULE phone = GetModuleHandleW(L"PhoneTest.dll");
		if (g_read || !phone) return;
		const bool taken = Patch<Def_t>(phone, "DefWindowProcW", &Def, g_def) && Patch<Call_t>(phone, "CallWindowProcW", &Call, g_call);
		const bool read = Patch<Read_t>(phone, "GetRawInputData", &Read, g_read);
		a_log(!read ? "mouse: this StarPhone has none" : taken ? "mouse: following the phone's cursor" : "mouse: following the phone's cursor, not sure when it is put away");
	}

	void PhoneOut()
	{
		std::lock_guard lk(g_lock);
		g_cursor = true;  // each time the phone comes out
		g_outAt = GetTickCount64();
	}

	void Opened(const char* a_ini)
	{
		std::lock_guard lk(g_lock);
		ReadIni(a_ini);
		if (!g_read) g_on = false;
		if (g_x >= 0) Place(g_x, g_y);
		else Place(g_w * 0.5f, g_h * 0.5f);
		const ULONGLONG now = GetTickCount64();
		g_shown = true;
		g_moved = false;
		g_clickAt = 0;  // the click that opened the app
		g_prompts = g_on && ((g_usedAt && now - g_usedAt < 1500) || (g_outAt && now - g_outAt < 3000));
		g_sync = g_on ? Sync::kCorner : Sync::kDone;
		g_nudge = g_prompts;  // else with the first move: the phone would take ours for a mouse in use
	}

	void Closed()
	{
		std::lock_guard lk(g_lock);
		// in the corner: the way back must still come (the packets go on being read)
		g_shown = g_sync == Sync::kWait || g_sync == Sync::kRestore;
		if (!g_shown) g_sync = Sync::kDone;
		g_moved = false;
	}

	void Frame()
	{
		bool nudge = false;
		{
			std::lock_guard lk(g_lock);
			if (g_sync == Sync::kWait && ++g_frames >= kSyncFrames) g_sync = Sync::kRestore, g_nudge = true;
			if (g_nudge && g_sync != Sync::kDone && g_cursor) nudge = true;
			g_nudge = false;
		}
		if (nudge) Nudge();
	}

	bool Moved(float& a_x, float& a_y)
	{
		std::lock_guard lk(g_lock);
		const ULONGLONG now = GetTickCount64();
		if (!g_on || !g_moved || !g_cursor || now - g_movedAt < kMovedMs) return false;
		g_moved = false;
		g_movedAt = now;
		a_x = g_x, a_y = g_y - g_top;
		return true;
	}

	Cause KeyCause(bool a_enter, float& a_x, float& a_y)
	{
		std::lock_guard lk(g_lock);
		const ULONGLONG now = GetTickCount64();
		if (a_enter && g_clickAt && now - g_clickAt < kClickMs) {
			g_clickAt = 0;
			if (!g_on || !g_clickCursor) return Cause::kMouse;
			a_x = g_clickX, a_y = g_clickY;
			return Cause::kClick;
		}
		if (g_on && g_usedAt && now - g_usedAt < kKeyMs) return Cause::kMouse;
		g_prompts = false;
		return Cause::kKeys;
	}

	void Back()
	{
		INPUT in[2] = {};
		in[0].type = in[1].type = INPUT_MOUSE;
		in[0].mi.dwFlags = MOUSEEVENTF_RIGHTDOWN, in[1].mi.dwFlags = MOUSEEVENTF_RIGHTUP;
		in[0].mi.dwExtraInfo = in[1].mi.dwExtraInfo = kOurs;
		if (OurWindow()) SendInput(2, in, sizeof(INPUT));
	}

	bool Prompts()
	{
		std::lock_guard lk(g_lock);
		return g_on && g_prompts;
	}
}
