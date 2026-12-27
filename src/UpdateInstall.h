// Обновление по щелчку (1.5.5; форум, Merlin_Cori, 11.10.2026: "что бы программа сама качала обновления и
// устанавливала"; Дмитрий: и временный файл после установки - удалить). Только по щелчку человека: уведомление о новой
// версии или "Обновить" в окне настроек. Скачивается файл последнего выпуска с GitHub - адрес и его SHA-256 из ответа
// проверки (Update::Check: GitHub пишет сумму сам); сумма не сошлась - ничего не ставится.
//   Поставлено установщиком (рядом unins000.exe) - установщик молча (/VERYSILENT): он сам закрывает работающую копию
//     (--quit, FluentSwitcher.iss) и запускает новую с --updated.
//   Портативная - архив распаковывает tar.exe из Windows, FluentSwitcher.exe переименовывается в .old (работающий exe
//     переименовать можно, заменить - нет), новые файлы - поверх (FluentSwitcher.json и свои звуки остаются), новая копия
//     запускается с --updated, эта выходит.
// Новая копия удаляет временную папку и .old (CleanUp) - после обновления не остаётся ни установщика, ни архива.
// Только движок; окно настроек просит его (SettingsIpc.h, SimpleSwitcher.Update).
#pragma once

#include "Update.h"

#include <bcrypt.h>
#include <sddl.h>
#include <filesystem>
#include <functional>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "advapi32.lib")

namespace Update {

inline std::wstring TempRoot() {
	wchar_t tmp[MAX_PATH] = {};
	GetTempPathW(MAX_PATH, tmp);
	std::wstring s(tmp);
	while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
	return s;
}

inline std::wstring TempFolder() {
	return TempRoot() + L"\\FluentSwitcher-update";
}

inline bool IsProcessElevated() {
	HANDLE token = nullptr;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
	TOKEN_ELEVATION elevation{};
	DWORD size = sizeof(elevation);
	const bool elevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) &&
		elevation.TokenIsElevated != 0;
	CloseHandle(token);
	return elevated;
}

inline bool IsReparsePoint(const std::wstring& path) {
	const DWORD attr = GetFileAttributesW(path.c_str());
	return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

// Создать уникальную временную папку FluentSwitcher-update-<PID>-<tick>.
// В повышенном процессе - с ACL только SYSTEM и Administrators (наследование отключено).
// Отказывается, если каталог уже существует или является точкой повторной обработки (junction/symlink).
inline bool CreateSecureTempFolder(std::wstring& outDir, std::string& error) {
	const std::wstring root = TempRoot();
	if (root.empty() || IsReparsePoint(root)) {
		error = "unsafe temp root";
		return false;
	}
	outDir = root + L"\\FluentSwitcher-update-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
		std::to_wstring(GetTickCount64());
	if (GetFileAttributesW(outDir.c_str()) != INVALID_FILE_ATTRIBUTES) {
		error = "temp update folder already exists";
		return false;
	}
	const bool elevated = IsProcessElevated();
	SECURITY_ATTRIBUTES sa{ sizeof(sa) };
	PSECURITY_DESCRIPTOR sd = nullptr;
	if (elevated) {
		if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
				L"D:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)", SDDL_REVISION_1, &sd, nullptr)) {
			error = "can't build update folder ACL: error " + std::to_string(GetLastError());
			return false;
		}
		sa.lpSecurityDescriptor = sd;
	}
	const BOOL created = CreateDirectoryW(outDir.c_str(), sd ? &sa : nullptr);
	const DWORD createErr = created ? 0 : GetLastError();
	if (sd) LocalFree(sd);
	if (!created) {
		error = "can't create update folder: error " + std::to_string(createErr);
		return false;
	}
	if (IsReparsePoint(outDir)) {
		RemoveDirectoryW(outDir.c_str());
		error = "temp update folder is a reparse point";
		return false;
	}
	return true;
}

// Поставлено установщиком: его unins000.exe рядом (в архиве его нет). Запись в "Приложениях" не годится: у Дмитрия её
// не оказалось, хотя ставил установщиком (11.10.2026).
inline bool Installed(const std::wstring& folder) {
	std::error_code ec;
	return std::filesystem::is_regular_file(std::filesystem::path(folder) / L"unins000.exe", ec);
}

// Только файлы выпусков FluentSwitcher на GitHub: строго <tag>/<filename> без path traversal (WinINet канонизирует /../),
// запрещены .., \, ?, #, %, @, пробелы и управляющие символы.
inline bool OurReleaseFile(const std::string& url) {
	static constexpr std::string_view kPrefix = "https://github.com/DmitryN71/FluentSwitcher/releases/download/";
	if (!url.starts_with(kPrefix)) return false;
	const std::string_view tail(url.data() + kPrefix.size(), url.size() - kPrefix.size());
	const size_t slash = tail.find('/');
	if (slash == std::string_view::npos || tail.find('/', slash + 1) != std::string_view::npos) return false;
	const std::string_view tag = tail.substr(0, slash);
	const std::string_view file = tail.substr(slash + 1);
	auto validChars = [](std::string_view s) {
		if (s.empty() || s.find("..") != std::string_view::npos) return false;
		for (unsigned char c : s) {
			const bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
				c == '.' || c == '_' || c == '-';
			if (!ok) return false;
		}
		return true;
	};
	if (tag.size() < 2 || tag[0] != 'v' || !validChars(tag)) return false;
	if (!validChars(file) || !file.starts_with("FluentSwitcher-")) return false;
	return file.ends_with("-setup.exe") || file.ends_with(".zip");
}

// Скачать url в path, сверяя SHA-256 (строчными). false - error.
inline bool Download(const std::string& url, const std::wstring& path, const std::string& sha256, std::string& error) {
	if (url.empty() || sha256.size() != 64) {
		error = "no file or no checksum in the release";
		return false;
	}
	if (!OurReleaseFile(url)) {
		error = "not a file of a FluentSwitcher release on GitHub";
		return false;
	}
	const std::string agent = std::string("FluentSwitcher/") + FS_VERSION;
	HINTERNET net = InternetOpenA(agent.c_str(), INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
	if (!net) {
		error = "InternetOpen: error " + std::to_string(GetLastError());
		return false;
	}
	DWORD timeout = 30000;
	InternetSetOptionW(net, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
	InternetSetOptionW(net, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));
	DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_UI;
	if (url.starts_with("https:")) flags |= INTERNET_FLAG_SECURE;
	HINTERNET file = InternetOpenUrlA(net, url.c_str(), nullptr, 0, flags, 0); // GitHub отправляет дальше - WinINet идёт сам
	if (!file) {
		error = "InternetOpenUrl: error " + std::to_string(GetLastError());
		InternetCloseHandle(net);
		return false;
	}
	DWORD status = 0, size = sizeof(status);
	HttpQueryInfoW(file, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &size, nullptr);
	bool ok = status == 200;
	if (!ok) error = "the server answered " + std::to_string(status);

	BCRYPT_ALG_HANDLE alg = nullptr;
	BCRYPT_HASH_HANDLE hash = nullptr;
	ok = ok && BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) &&
		BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0));
	HANDLE out = INVALID_HANDLE_VALUE;
	if (ok) {
		out = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (out == INVALID_HANDLE_VALUE) {
			ok = false;
			error = "can't write the file: error " + std::to_string(GetLastError());
		}
	}
	size_t total = 0;
	char buffer[64 * 1024];
	DWORD got = 0;
	while (ok) {
		const BOOL readOk = InternetReadFile(file, buffer, sizeof(buffer), &got);
		if (!readOk) {
			ok = false;
			error = "InternetReadFile: error " + std::to_string(GetLastError());
			break;
		}
		if (got == 0) break;
		total += got;
		DWORD written = 0;
		ok = total < (100u << 20) && WriteFile(out, buffer, got, &written, nullptr) && written == got &&
			BCRYPT_SUCCESS(BCryptHashData(hash, (PUCHAR)buffer, got, 0));
		if (!ok) error = "the download broke off";
	}
	if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
	InternetCloseHandle(file);
	InternetCloseHandle(net);
	unsigned char digest[32] = {};
	if (ok && (total == 0 || !BCRYPT_SUCCESS(BCryptFinishHash(hash, digest, sizeof(digest), 0)))) {
		ok = false;
		error = "nothing downloaded";
	}
	if (hash) BCryptDestroyHash(hash);
	if (alg) BCryptCloseAlgorithmProvider(alg, 0);
	if (ok) {
		std::string hex;
		for (unsigned char b : digest) hex += std::format("{:02x}", b);
		if (hex != sha256) {
			ok = false;
			error = "the checksum does not match";
		}
	}
	if (!ok) DeleteFileW(path.c_str());
	return ok;
}

// Запустить программу и (wait) дождаться её, код выхода - в exitCode. Ждём - это консольная (tar): без окна. Иначе -
// как обычно: скрытый запуск (SW_HIDE) Windows применила бы к первому окну новой копии.
inline bool Run(const std::wstring& exe, std::wstring line, const std::wstring& dir, bool wait, DWORD* exitCode = nullptr) {
	STARTUPINFOW si{ sizeof(si) };
	PROCESS_INFORMATION pi{};
	if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, wait ? CREATE_NO_WINDOW : 0, nullptr, dir.c_str(),
		&si, &pi))
		return false;
	bool ok = true;
	if (wait) {
		ok = WaitForSingleObject(pi.hProcess, 120000) == WAIT_OBJECT_0;
		DWORD code = 1;
		GetExitCodeProcess(pi.hProcess, &code);
		if (exitCode) *exitCode = code;
	}
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return ok;
}

struct Installing {
	bool ok = false;   // новая версия ставится: установщик запущен - или новая портативная уже запущена
	bool quit = false; // этой копии - выйти (портативная; установщик закроет её сам)
	std::string error;
};

// Поставить версию из state (state.latest) в folder. В своём потоке: скачивание - секунды и больше.
// beforeReplace вызывается перед заменой файлов в портативном режиме (закрыть окна --settings).
inline Installing Install(const State& state, const std::wstring& folder, const std::function<void()>& beforeReplace = nullptr) {
	namespace fs = std::filesystem;
	Installing r;
	std::wstring tmp;
	if (!CreateSecureTempFolder(tmp, r.error)) return r;
	std::error_code ec;
	auto cleanTmpOnError = [&] {
		if (!IsReparsePoint(tmp)) fs::remove_all(tmp, ec);
	};
	if (Installed(folder)) {
		// Подпапка FluentSwitcher-update нужна для UpdateByClick в FluentSwitcher.iss (\fluentswitcher-update\fluentswitcher-setup.exe);
		// родительская папка уникальна и защищена ACL (наследуется внутрь).
		const std::wstring setupDir = tmp + L"\\FluentSwitcher-update";
		if (!CreateDirectoryW(setupDir.c_str(), nullptr) || IsReparsePoint(setupDir)) {
			r.error = "can't create installer folder: error " + std::to_string(GetLastError());
			cleanTmpOnError();
			return r;
		}
		const std::wstring setup = setupDir + L"\\FluentSwitcher-setup.exe";
		if (!Download(state.setup.url, setup, state.setup.sha256, r.error)) {
			cleanTmpOnError();
			return r;
		}
		// Держим read-only хэндл без права записи на время CreateProcessW (закрывает TOCTOU).
		HANDLE pin = CreateFileW(setup.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
			FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (pin == INVALID_HANDLE_VALUE || IsReparsePoint(setup)) {
			if (pin != INVALID_HANDLE_VALUE) CloseHandle(pin);
			r.error = "can't pin the installer file";
			cleanTmpOnError();
			return r;
		}
		const bool started = Run(setup, L"\"" + setup + L"\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-", setupDir, false);
		const DWORD startErr = started ? 0 : GetLastError();
		CloseHandle(pin);
		if (!started) {
			r.error = "can't start the installer: error " + std::to_string(startErr);
			cleanTmpOnError();
			return r;
		}
		r.ok = true;
		return r;
	}
	const std::wstring zip = tmp + L"\\FluentSwitcher.zip", unpacked = tmp + L"\\files";
	if (!Download(state.zip.url, zip, state.zip.sha256, r.error)) {
		cleanTmpOnError();
		return r;
	}
	if (!CreateDirectoryW(unpacked.c_str(), nullptr) || IsReparsePoint(unpacked)) {
		r.error = "can't create unpack folder: error " + std::to_string(GetLastError());
		cleanTmpOnError();
		return r;
	}
	wchar_t system[MAX_PATH] = {};
	GetSystemDirectoryW(system, MAX_PATH);
	const std::wstring tar = std::wstring(system) + L"\\tar.exe";
	DWORD code = 1;
	if (!Run(tar, L"\"" + tar + L"\" -xf \"" + zip + L"\" -C \"" + unpacked + L"\"", tmp, true, &code) || code != 0) {
		r.error = "can't unpack the archive (tar.exe, code " + std::to_string(code) + ")";
		cleanTmpOnError();
		return r;
	}
	const fs::path from = fs::path(unpacked) / L"FluentSwitcher", dir = folder;
	const fs::path exe = dir / L"FluentSwitcher.exe", old = dir / L"FluentSwitcher.exe.old";
	if (!fs::is_regular_file(from / L"FluentSwitcher.exe", ec)) {
		r.error = "no FluentSwitcher.exe in the archive";
		cleanTmpOnError();
		return r;
	}
	if (beforeReplace) beforeReplace();
	fs::remove(old, ec);
	if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
		r.error = "can't rename FluentSwitcher.exe: error " + std::to_string(GetLastError());
		cleanTmpOnError();
		return r;
	}
	auto restore = [&] {
		fs::remove(exe, ec);
		MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);
	};
	fs::directory_iterator it(from, ec);
	if (ec) {
		r.error = "can't list unpacked files: " + ec.message();
		restore();
		cleanTmpOnError();
		return r;
	}
	for (const auto& entry : it) {
		fs::copy(entry.path(), dir / entry.path().filename(),
			fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
		if (ec) {
			r.error = "can't copy " + entry.path().filename().string() + ": " + ec.message();
			restore();
			cleanTmpOnError();
			return r;
		}
	}
	if (!Run(exe.wstring(), L"\"" + exe.wstring() + L"\" --updated", dir.wstring(), false)) {
		r.error = "can't start the new FluentSwitcher.exe: error " + std::to_string(GetLastError());
		restore();
		cleanTmpOnError();
		return r;
	}
	r.ok = r.quit = true;
	return r;
}

// Временные папки обновления (FluentSwitcher-update*) и FluentSwitcher.exe.old - удалить. При каждом запуске и потом
// раз в минуту: установщик или прежняя копия могут ещё работать - тогда занятая папка удалится в следующий раз.
inline void CleanUp(const std::wstring& folder) {
	namespace fs = std::filesystem;
	std::error_code ec;
	const std::wstring root = TempRoot();
	if (!root.empty() && !IsReparsePoint(root)) {
		WIN32_FIND_DATAW fd{};
		HANDLE find = FindFirstFileW((root + L"\\FluentSwitcher-update*").c_str(), &fd);
		if (find != INVALID_HANDLE_VALUE) {
			do {
				if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
				const std::wstring path = root + L"\\" + fd.cFileName;
				if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue; // не удаляем рекурсивно junction/symlink
				fs::remove_all(path, ec);
			} while (FindNextFileW(find, &fd));
			FindClose(find);
		}
	}
	fs::remove(fs::path(folder) / L"FluentSwitcher.exe.old", ec);
}

}
