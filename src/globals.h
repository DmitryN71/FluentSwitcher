#pragma once

#include "Settings.h"
#include "EnableHolder.h"
#include "utils/accessibil.h"

// Пишется на старте StartGui() и обнуляется до разрушения WinTimer.
inline std::atomic<HWND> g_guiHandle{ nullptr };

inline bool PostGuiMessage(UINT msg, WPARAM wParam = 0, LPARAM lParam = 0) {
	HWND h = g_guiHandle.load(std::memory_order_acquire);
	return h != nullptr && PostMessageW(h, msg, wParam, lParam) != FALSE;
}

inline EnableHodler g_enabled{};
// Эту копию запустило обновление (--updated, UpdateInstall.h).
inline bool g_updatedStart = false;
// Пользователь сам включал или выключал программу: повторные попытки включиться при запуске (WinMain) его не перебивают.
inline std::atomic<bool> g_enableTouched = false;
inline bool IsAdminOk() { return Utils::IsSelfElevated() || !conf_get_unsafe()->MonitorAdmin(); }
// otherWindow: раскладка другая потому, что впереди другое окно со своей раскладкой (звука переключения нет).
inline void new_layout_request(HKL layout = 0, bool otherWindow = false) { PostGuiMessage(WM_LayNotif, (WPARAM)layout, otherWindow); }
// Включили или выключили сами (сочетание, меню у значка, окно настроек): запомнить до следующего запуска (enabled).
inline void enabled_changed() { PostGuiMessage(WM_EnabledChanged, 0, 0); }
inline void try_toggle_enable() {
	g_enableTouched = true;
	if (g_enabled.TryToggleIfAllowed(IsAdminOk())) {
		new_layout_request();
		enabled_changed();
	}
}
inline void show_main_wind(int mode = 0) {
	PostGuiMessage(WM_ShowWindow, (WPARAM)mode, 0);
}

inline void ApplyAcessebil() { AllowAccessibilityShortcutKeys(!conf_get_unsafe()->disableAccessebility); }


