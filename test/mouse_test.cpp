// src/win/phonemouse.cpp against a stand-in for the phone (test/fakephone.cpp) with real raw input: does it know where the
// phone's cursor is, and what came from the mouse?
#include "win/phonemouse.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <fstream>

namespace
{
	int g_seen = 0, g_wheel = 0, g_bad = 0;
	void (*g_frame)(float*, float*) = nullptr;
	float g_x = 0, g_y = 0;  // the phone's cursor

	LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l)
	{
		if (m == WM_INPUT) ++g_seen;
		if (m == WM_MOUSEWHEEL) ++g_wheel;
		return DefWindowProcW(h, m, w, l);
	}

	void Frames(int a_n)
	{
		for (int i = 0; i < a_n; ++i) {
			Sleep(15);
			MSG m;
			while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
			g_frame(&g_x, &g_y);
			PhoneMouse::Frame();
		}
	}

	void Send(DWORD a_flags, int a_dx = 0, int a_dy = 0, int a_data = 0)
	{
		INPUT in{};
		in.type = INPUT_MOUSE;
		in.mi.dwFlags = a_flags | (a_dx || a_dy ? MOUSEEVENTF_MOVE | MOUSEEVENTF_MOVE_NOCOALESCE : 0);
		in.mi.dx = a_dx, in.mi.dy = a_dy, in.mi.mouseData = DWORD(a_data);
		SendInput(1, &in, sizeof(in));
	}

	void Check(bool a_ok, const char* a_what)
	{
		std::printf("%s %s\n", a_ok ? "ok  " : "FAIL", a_what);
		if (!a_ok) ++g_bad;
	}

	constexpr float kTop = 57;  // the status bar of the ini below: int(756 * .018) + int(max(14, 756 * .04) * 1.45) + 1

	void Same(const char* a_what)
	{
		Sleep(40);
		float      x = -1, y = -1;
		const bool moved = PhoneMouse::Moved(x, y);
		std::printf("     phone %.1f %.1f, followed %.1f %.1f\n", g_x, g_y, x, y + kTop);
		Check(moved && std::fabs(x - g_x) < 1.5f && std::fabs(y + kTop - g_y) < 1.5f, a_what);
	}
}

int main()
{
	const HMODULE phone = LoadLibraryW(L"PhoneTest.dll");
	if (!phone) return std::printf("no PhoneTest.dll\n"), 1;
	const auto hook = reinterpret_cast<void (*)(HWND, float, float, float)>(GetProcAddress(phone, "FakeHook"));
	const auto mode = reinterpret_cast<void (*)(int)>(GetProcAddress(phone, "FakeMode"));
	const auto flags = reinterpret_cast<int (*)()>(GetProcAddress(phone, "FakeFlags"));
	const auto put = reinterpret_cast<void (*)(float, float)>(GetProcAddress(phone, "FakePut"));
	g_frame = reinterpret_cast<void (*)(float*, float*)>(GetProcAddress(phone, "FakeFrame"));

	WNDCLASSW wc{};
	wc.lpfnWndProc = Proc;
	wc.hInstance = GetModuleHandleW(nullptr);
	wc.lpszClassName = L"MouseTest";
	RegisterClassW(&wc);
	const HWND w = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"", WS_POPUP | WS_VISIBLE, 0, 0, 600, 400, nullptr, nullptr, wc.hInstance, nullptr);
	SetForegroundWindow(w);
	RAWINPUTDEVICE d{ 1, 2, 0, nullptr };
	RegisterRawInputDevices(&d, 1, sizeof(d));
	std::ofstream("PhoneTest.ini") << "mouse=1\r\nmouse_speed=2\r\nscreen_rotate=0\r\nscreen_aspect=1.0\r\n";

	hook(w, 756, 756, 0.45f);
	Frames(3);
	Send(0, 5, 5), Send(0, -5, -5);
	Frames(3);
	if (!g_seen) return std::printf("no raw input in this session: nothing to test\n"), 0;

	PhoneMouse::Install([](const std::string& a) { std::printf("%s\n", a.c_str()); });
	float x = 0, y = 0;
	mode(2);
	put(500, 300);  // we do not know
	PhoneMouse::PhoneOut();
	PhoneMouse::Opened("PhoneTest.ini");
	Check(PhoneMouse::Prompts(), "the phone just came out: mouse prompts");
	Frames(10);  // corner and back without the player
	Check(!PhoneMouse::Moved(x, y), "our own moves are not the player's");
	Check(g_x > 1 && g_y > 1, "the cursor is not left in the corner");
	for (int i = 0; i < 20; ++i) Send(0, 10, -4), Frames(1);
	Same("where the cursor is after opening");

	PhoneMouse::Closed();
	put(20, 700);
	PhoneMouse::Opened("PhoneTest.ini");
	for (int i = 0; i < 60; ++i) Send(0, -7, 5), Frames(i % 3 == 0);  // the player moves all the while
	Frames(8);
	Send(0, 40, -60);
	Frames(2);
	Same("moving while it opens");
	for (int i = 0; i < 40; ++i) Send(0, 90, 90), Frames(1);
	Send(0, -100, -200);
	Frames(2);
	Same("after the edge");

	// the view has the moves
	mode(1);
	g_seen = 0;
	for (int i = 0; i < 20; ++i) Send(0, -20, 0);
	Frames(3);
	Check(g_seen == 20, "the game gets its moves");
	Check(!PhoneMouse::Moved(x, y), "the view's moves are not the cursor's");
	Send(MOUSEEVENTF_LEFTDOWN), Send(MOUSEEVENTF_LEFTUP);
	Frames(2);
	Check(PhoneMouse::KeyCause(true, x, y) == PhoneMouse::Cause::kMouse, "a click without the cursor: what is selected");
	mode(0);  // a menu over the game
	for (int i = 0; i < 20; ++i) Send(0, 0, 20);
	Frames(3);
	mode(2);
	Send(0, 4, 4);
	Frames(2);
	Same("after the view and a menu");

	Send(MOUSEEVENTF_LEFTDOWN), Send(MOUSEEVENTF_LEFTUP);
	Frames(2);
	x = y = -1;
	Check(PhoneMouse::KeyCause(true, x, y) == PhoneMouse::Cause::kClick && std::fabs(x - g_x) < 1.5f, "a click where the cursor is");
	Sleep(500);
	Check(PhoneMouse::KeyCause(true, x, y) == PhoneMouse::Cause::kKeys && !PhoneMouse::Prompts(), "Enter is not a click");
	SetCursorPos(100, 100);  // the wheel goes to the window under the pointer
	Frames(2);
	Sleep(500);
	PhoneMouse::KeyCause(false, x, y);
	Send(MOUSEEVENTF_WHEEL, 0, 0, -120);
	Frames(4);
	// (not every session has the wheel as raw input)
	std::printf("     wheel: %d messages, buttons and wheels as raw input %x\n", g_wheel, flags());
	if (!(flags() & RI_MOUSE_WHEEL)) std::printf("no wheel as raw input in this session\n");
	else Check(PhoneMouse::KeyCause(false, x, y) == PhoneMouse::Cause::kMouse && PhoneMouse::Prompts(), "the wheel");
	std::printf("%d failed\n", g_bad);
	std::fflush(stdout);
	return g_bad ? 1 : 0;
}
