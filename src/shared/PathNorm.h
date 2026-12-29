#pragma once

#include <windows.h>
#include <algorithm>
#include <string>

// Shared path normalization and process executable lookup (used by both the engine and SettingsUi).
namespace SharedPath {

inline std::wstring NormalizeDelims(std::wstring s) {
	std::replace(s.begin(), s.end(), L'/', L'\\');
	return s;
}

inline std::wstring LowerInPlace(std::wstring s) {
	if (!s.empty()) CharLowerBuffW(s.data(), (DWORD)s.size());
	return s;
}

inline std::wstring NormalizeProgramEntry(std::wstring s) {
	while (!s.empty() && (s.front() == L' ' || s.front() == L'\t' || s.front() == L'"')) s.erase(s.begin());
	while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'"')) s.pop_back();
	return LowerInPlace(NormalizeDelims(std::move(s)));
}

inline std::wstring ProcessPath(DWORD pid) {
	HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
	if (!process) return {};
	wchar_t path[MAX_PATH * 2] = {};
	DWORD size = (DWORD)(sizeof(path) / sizeof(path[0]));
	const bool ok = QueryFullProcessImageNameW(process, 0, path, &size) != FALSE;
	CloseHandle(process);
	return ok ? std::wstring(path, size) : std::wstring();
}

}
