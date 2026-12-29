#pragma once

#include <windows.h>
#include <cstdio>
#include <string>

// Shared virtual-key name table used by both the engine (src/libtools/utils/VkNames.h) and SettingsUi
// (settings/src/recorder.cpp). No Win32 globals, no wxWidgets, no logger dependency.
namespace SharedVk {

inline constexpr unsigned kWin = 2047; // matches VKE_WIN (VKE_MAX - 1)

inline bool IsModifier(unsigned vk) {
	switch (vk) {
	case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
	case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
	case VK_MENU: case VK_LMENU: case VK_RMENU:
	case VK_LWIN: case VK_RWIN: case kWin:
		return true;
	}
	return false;
}

// Static literal name for known virtual keys (nullptr for unknown / unmapped keys).
inline const char* KnownName(unsigned vk) {
	switch (vk) {
	case kWin: return "Win";
	case VK_CAPITAL: return "CapsLock";
	case 'A': return "A"; case 'B': return "B"; case 'C': return "C"; case 'D': return "D";
	case 'E': return "E"; case 'F': return "F"; case 'G': return "G"; case 'H': return "H";
	case 'I': return "I"; case 'J': return "J"; case 'K': return "K"; case 'L': return "L";
	case 'M': return "M"; case 'N': return "N"; case 'O': return "O"; case 'P': return "P";
	case 'Q': return "Q"; case 'R': return "R"; case 'S': return "S"; case 'T': return "T";
	case 'U': return "U"; case 'V': return "V"; case 'W': return "W"; case 'X': return "X";
	case 'Y': return "Y"; case 'Z': return "Z";
	case '0': return "0"; case '1': return "1"; case '2': return "2"; case '3': return "3";
	case '4': return "4"; case '5': return "5"; case '6': return "6"; case '7': return "7";
	case '8': return "8"; case '9': return "9";
	case VK_SHIFT: return "Shift";
	case VK_LSHIFT: return "LShift";
	case VK_RSHIFT: return "RShift";
	case VK_CONTROL: return "Ctrl";
	case VK_LCONTROL: return "LCtrl";
	case VK_RCONTROL: return "RCtrl";
	case VK_MENU: return "Alt";
	case VK_LMENU: return "LAlt";
	case VK_RMENU: return "RAlt";
	case VK_LWIN: return "LWin";
	case VK_RWIN: return "RWin";
	case VK_APPS: return "Apps";
	case VK_ESCAPE: return "Esc";
	case VK_NUMPAD0: return "NUMPAD0"; case VK_NUMPAD1: return "NUMPAD1";
	case VK_NUMPAD2: return "NUMPAD2"; case VK_NUMPAD3: return "NUMPAD3";
	case VK_NUMPAD4: return "NUMPAD4"; case VK_NUMPAD5: return "NUMPAD5";
	case VK_NUMPAD6: return "NUMPAD6"; case VK_NUMPAD7: return "NUMPAD7";
	case VK_NUMPAD8: return "NUMPAD8"; case VK_NUMPAD9: return "NUMPAD9";
	case VK_MULTIPLY: return "MULTIPLY";
	case VK_ADD: return "ADD";
	case VK_SEPARATOR: return "SEPARATOR";
	case VK_SUBTRACT: return "SUBTRACT";
	case VK_DECIMAL: return "DECIMAL";
	case VK_DIVIDE: return "DIVIDE";
	case VK_F1: return "F1"; case VK_F2: return "F2"; case VK_F3: return "F3"; case VK_F4: return "F4";
	case VK_F5: return "F5"; case VK_F6: return "F6"; case VK_F7: return "F7"; case VK_F8: return "F8";
	case VK_F9: return "F9"; case VK_F10: return "F10"; case VK_F11: return "F11"; case VK_F12: return "F12";
	case VK_F13: return "F13"; case VK_F14: return "F14"; case VK_F15: return "F15"; case VK_F16: return "F16";
	case VK_F17: return "F17"; case VK_F18: return "F18"; case VK_F19: return "F19"; case VK_F20: return "F20";
	case VK_F21: return "F21"; case VK_F22: return "F22"; case VK_F23: return "F23"; case VK_F24: return "F24";
	case VK_INSERT: return "Insert";
	case VK_DELETE: return "Delete";
	case VK_HOME: return "Home";
	case VK_END: return "End";
	case VK_NEXT: return "PageDown";
	case VK_PRIOR: return "PageUp";
	case VK_PAUSE: return "Break";
	case VK_PRINT: return "PrintScreen";
	case VK_SNAPSHOT: return "PrintScreen";
	case VK_CANCEL: return "Cancel";
	case VK_SCROLL: return "ScrollLock";
	case VK_NUMLOCK: return "NumLock";
	case VK_SPACE: return "Space";
	case VK_BACK: return "Backspace";
	case VK_RETURN: return "Enter";
	case VK_TAB: return "Tab";
	case VK_OEM_1: return "OEM_1";
	case VK_OEM_2: return "OEM_2";
	case VK_OEM_3: return "OEM_3";
	case VK_OEM_4: return "OEM_4";
	case VK_OEM_5: return "OEM_5";
	case VK_OEM_6: return "OEM_6";
	case VK_OEM_7: return "OEM_7";
	case VK_OEM_8: return "OEM_8";
	case VK_OEM_AX: return "OEM_AX";
	case VK_OEM_102: return "OEM_102";
	case VK_OEM_PLUS: return "OEM_PLUS";
	case VK_OEM_COMMA: return "OEM_COMMA";
	case VK_OEM_MINUS: return "OEM_MINUS";
	case VK_OEM_PERIOD: return "OEM_PERIOD";
	case VK_BROWSER_BACK: return "BROWSER_BACK";
	case VK_BROWSER_FORWARD: return "BROWSER_FORWARD";
	case VK_BROWSER_REFRESH: return "BROWSER_REFRESH";
	case VK_BROWSER_STOP: return "BROWSER_STOP";
	case VK_BROWSER_SEARCH: return "BROWSER_SEARCH";
	case VK_BROWSER_FAVORITES: return "BROWSER_FAVORITES";
	case VK_BROWSER_HOME: return "BROWSER_HOME";
	case VK_VOLUME_MUTE: return "VOLUME_MUTE";
	case VK_VOLUME_DOWN: return "VOLUME_DOWN";
	case VK_VOLUME_UP: return "VOLUME_UP";
	case VK_MEDIA_NEXT_TRACK: return "MEDIA_NEXT_TRACK";
	case VK_MEDIA_PREV_TRACK: return "MEDIA_PREV_TRACK";
	case VK_MEDIA_STOP: return "MEDIA_STOP";
	case VK_MEDIA_PLAY_PAUSE: return "MEDIA_PLAY_PAUSE";
	case VK_LAUNCH_MAIL: return "LAUNCH_MAIL";
	case VK_LAUNCH_MEDIA_SELECT: return "LAUNCH_MEDIA_SELECT";
	case VK_LAUNCH_APP1: return "LAUNCH_APP1";
	case VK_LAUNCH_APP2: return "LAUNCH_APP2";
	default: return nullptr;
	}
}

// Display/config name for a recorded key: VK_CANCEL maps to "Break" (Ctrl+Break), unknown keys to "VK_<hex>".
inline std::string RecorderName(unsigned vk) {
	if (vk == VK_CANCEL) return "Break";
	if (const char* name = KnownName(vk)) return name;
	char s[16];
	std::snprintf(s, sizeof(s), "VK_%x", vk);
	return s;
}

}
