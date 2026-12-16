#pragma once

#include <windows.h>
#include <string>

// Нормализация пути к файлу с раскрытием символических ссылок, соединений (junction) и subst-дисков.
// QueryFullProcessImageNameW отдает реальный путь образа, а GetModuleFileNameW и путь из папки запуска -
// путь через символическую ссылку, поэтому прямое сравнение строк не находило запущенный движок (GitHub #7).
namespace FinalPath {

inline std::wstring Resolve(const std::wstring& path) {
	if (path.empty()) return {};
	HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
	                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE) return path;
	wchar_t buf[MAX_PATH * 2] = {};
	DWORD n = GetFinalPathNameByHandleW(h, buf, (DWORD)std::size(buf), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
	std::wstring out;
	if (n > 0 && n < std::size(buf)) {
		out.assign(buf, n);
	}
	else if (n >= std::size(buf)) {
		out.resize(n);
		DWORD n2 = GetFinalPathNameByHandleW(h, out.data(), n, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
		if (n2 > 0 && n2 < n) out.resize(n2);
		else out.clear();
	}
	CloseHandle(h);
	if (out.empty()) return path;
	// GetFinalPathNameByHandleW с VOLUME_NAME_DOS возвращает префикс "\\?\" (или "\\?\UNC\"): убираем его,
	// чтобы путь совпадал с обычным видом даже если для второй стороны файл уже не открыть.
	if (out.starts_with(L"\\\\?\\UNC\\")) {
		out.erase(0, 8);
		out.insert(0, L"\\\\");
	}
	else if (out.starts_with(L"\\\\?\\")) {
		out.erase(0, 4);
	}
	return out;
}

inline bool Same(const std::wstring& a, const std::wstring& b) {
	if (a.empty() || b.empty()) return false;
	if (_wcsicmp(a.c_str(), b.c_str()) == 0) return true;
	const std::wstring ra = Resolve(a);
	const std::wstring rb = Resolve(b);
	return _wcsicmp(ra.c_str(), rb.c_str()) == 0;
}

}
