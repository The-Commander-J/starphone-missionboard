// A stand-in for PhoneTest.dll in the mouse test: its window procedure and cursor work as in StarPhone Pro Max
// (src/textin.cpp, src/mousein.cpp, Ui::PointerMove): packets it takes end in DefWindowProc, the others go on to the game.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>

namespace
{
	WNDPROC g_game = nullptr;
	int     g_mode = 0, g_dx = 0, g_dy = 0;  // 0 off, 1 buttons only, 2 the cursor
	USHORT  g_flags = 0;  // the buttons and wheels that came in
	float   g_x = -1, g_y = -1, g_w = 1, g_h = 1, g_speed = 1;

	bool Take(LPARAM a_l)
	{
		RAWINPUT raw{};
		UINT     size = sizeof(raw);
		if (GetRawInputData(reinterpret_cast<HRAWINPUT>(a_l), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) == UINT(-1) || raw.header.dwType != RIM_TYPEMOUSE) return false;
		g_flags |= raw.data.mouse.usButtonFlags;
		if (g_mode == 0) return false;
		if (g_mode == 2) g_dx += raw.data.mouse.lLastX, g_dy += raw.data.mouse.lLastY;
		return g_mode == 2 || raw.data.mouse.usButtonFlags != 0;
	}

	LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l)
	{
		if (m == WM_INPUT && Take(l)) return DefWindowProcW(h, m, w, l);
		return CallWindowProcW(g_game, h, m, w, l);
	}
}

extern "C" __declspec(dllexport) void FakeHook(HWND a_hwnd, float a_w, float a_h, float a_speed)
{
	g_w = a_w, g_h = a_h, g_speed = a_speed;
	g_game = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(a_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Proc)));
}
extern "C" __declspec(dllexport) void FakeMode(int a_mode) { g_mode = a_mode; }
extern "C" __declspec(dllexport) int  FakeFlags() { return g_flags; }
extern "C" __declspec(dllexport) void FakePut(float a_x, float a_y) { g_x = a_x, g_y = a_y; }
// a frame of the game: the moves since the last one
extern "C" __declspec(dllexport) void FakeFrame(float* a_x, float* a_y)
{
	if (g_x < 0) g_x = g_w * 0.5f, g_y = g_h * 0.5f;
	g_x = std::clamp(g_x + float(g_dx) * g_speed, 0.0f, g_w - 1), g_y = std::clamp(g_y + float(g_dy) * g_speed, 0.0f, g_h - 1);
	g_dx = g_dy = 0;
	*a_x = g_x, *a_y = g_y;
}
