// The mouse of StarPhone Pro Max (its Settings > Mouse) on a canvas page. The phone draws its cursor over the page and turns
// the wheel and the buttons into keys (wheel = Up / Down, tilted = Left / Right, left = Enter, right = Back), but it does not
// tell where the cursor is. This follows it: the mouse packets the phone reads (GetRawInputData) are read along and summed up
// the way the phone does (src/mousein.cpp, Ui::PointerMove). Which ones it used shows in what it does with them next:
// DefWindowProc (taken) or CallWindowProc (left to the game: the moves turn the view, or a menu is open).
//
// Nothing is taken from the phone or the game. Each time the app opens, the cursor is pushed into the corner for a moment and
// put back, so that both agree on where it is.
//
// The same file in all our phone apps. No game headers.
#pragma once

#include <functional>
#include <string>

namespace PhoneMouse
{
	// after PhoneTest.dll is loaded
	void Install(const std::function<void(const std::string&)>& a_log);

	void PhoneOut();                    // STARPHONE_EVENT_PHONE, value 1
	void Opened(const char* a_ini);     // STARPHONE_EVENT_OPEN; a_ini: PhoneTest.ini
	void Closed();                      // STARPHONE_EVENT_CLOSE
	void Frame();                       // once a frame, on the thread the phone runs on

	// the cursor moved since the last call: where it is on the canvas (y < 0: over the status bar)
	bool Moved(float& a_x, float& a_y);

	enum class Cause
	{
		kKeys,   // keyboard or controller
		kMouse,  // wheel or buttons, on what is selected
		kClick,  // left button with the cursor on the page, at a_x, a_y
	};
	// what a STARPHONE_EVENT_KEY came from
	Cause KeyCause(bool a_enter, float& a_x, float& a_y);

	// presses the right mouse button: the phone's Back, for a click on the prompt of it
	void Back();

	// the mouse was used last: the prompts name its buttons
	bool Prompts();
}
