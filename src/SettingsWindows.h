#pragma once

#include "FinalPath.h"
#include "shared/PathNorm.h"

// Окна настроек этого же exe (FluentSwitcher.exe --settings - свой процесс): их ищут --quit (WinMain.cpp) и "Выход" в
// трее (TrayIcon.h).
namespace SettingsWindows {
using SharedPath::ProcessPath;

// Открытые окна настроек этого же exe (заголовок "FluentSwitcher") - закрыть (WM_CLOSE: окно запоминает место,
// несохранённое не пишет). pids - их процессы, чтобы дождаться. Выход из трея оставлял окно настроек открытым без
// движка (форум, Maz, 08.11.2026).
inline void CloseAll(std::vector<DWORD>* pids = nullptr) {
	std::wstring self;
	IFS_LOG(PathUtils::GetPath_exe_noLower(self));
	self = FinalPath::Resolve(self);
	std::function<void(HWND)> close = [&](HWND window) {
		wchar_t title[64] = {};
		GetWindowTextW(window, title, (int)std::size(title));
		DWORD pid = 0;
		GetWindowThreadProcessId(window, &pid);
		if (wcscmp(title, L"FluentSwitcher") == 0 && IsWindowVisible(window) && pid != GetCurrentProcessId() &&
			FinalPath::Same(ProcessPath(pid), self)) {
			if (pids) pids->push_back(pid);
			PostMessageW(window, WM_CLOSE, 0, 0);
		}
	};
	EnumWindows([](HWND window, LPARAM param) -> BOOL {
		(*reinterpret_cast<std::function<void(HWND)>*>(param))(window);
		return TRUE;
	}, reinterpret_cast<LPARAM>(&close));
}
}
