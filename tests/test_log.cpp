// Checks the debug log (src\libtools\core\Logger.h): lines are queued by the threads that write them and written to the
// file by a thread of its own, so a slow disk never holds the keyboard and mouse hooks. A child copy ("--write") logs
// from four threads at once and exits; this copy then reads log\test_log.exe.log and checks every line.
// Built and run by tools\test_log.cmd against the engine's own headers and object files.
#include "precompl.h"
#include <cstdio>
#include <fstream>

namespace {
constexpr int kThreads = 4, kLines = 5000;

int Write() {
	setlocale(LC_ALL, "en_US.utf8"); // as WinMain
	SetLogLevel(LOG_LEVEL_3);
	std::vector<std::thread> threads;
	for (int t = 0; t < kThreads; t++) {
		threads.emplace_back([t] {
			for (int i = 0; i < kLines; i++) {
				if (i % 2) {
					LOG_ANY("narrow {} {} привет", t, i);
				}
				else {
					LOG_ANY(L"wide {} {} мир", t, i);
				}
			}
		});
	}
	for (auto& th : threads) th.join();
	LOG_WARN("last line");
	return 0; // the queue is written on exit (atexit)
}

// The safe log of the report to the developer (1.5.2): typed text in no form - strings of the values closed ("<9>"),
// the program's own constants and LogPlain open; a line made before the switch never in the report's file.
int WriteSafe() {
	setlocale(LC_ALL, "en_US.utf8");
	SetLogLevel(LOG_LEVEL_3);
	LOG_ANY("FULL-{}", std::string("визит"));
	std::atomic<bool> stop = false;
	std::thread noise([&stop] { // full lines made all along, some of them just before the switch
		for (int i = 0; !stop; i++) LOG_ANY("noise {}", std::string("LEAK") + std::to_string(i));
	});
	Sleep(30);
	SetLogSafe(true);
	const std::wstring typed = L"пароль123";
	const std::string narrow = "secretword";
	const wchar_t* lit = L"not a letter";
	const std::wstring heap = L"heapsecret";
	LOG_ANY(L"typed {}", typed);
	LOG_ANY("narrow {}", narrow);
	LOG_ANY(L"pointer {}", heap.c_str());
	LOG_ANY(L"view {}", std::wstring_view(heap));
	LOG_ANY("reason {}", "a word as typed");
	LOG_ANY(L"literal pointer {}", lit);
	LOG_ANY(L"literal view {}", std::wstring_view(L"from the image"));
	LOG_ANY(L"plain {}", LogPlain(std::wstring(L"notepad.exe")));
	LOG_ANY(L"char {}", L'я');
	LOG_ANY("key {}", LogKey('A'));
	LOG_ANY("key {}", LogKey(VK_RCONTROL));
	LOG_ANY("hotkey {}", LogHotKey(CHotKey(VK_LCONTROL, 'C')));
	LOG_ANY("hotkey {}", LogHotKey(CHotKey(VK_LSHIFT, 'Z')));
	LOG_ANY("hotkey {}", LogHotKey(CHotKey(VK_LCONTROL, VK_LMENU, 'Q')));
	LOG_ANY("hotkey {}", LogHotKey(CHotKey(VK_RMENU, 'W')));
	LOG_ANY("width {:<12}|", std::string("abc"));
	stop = true;
	noise.join();
	SetLogSafe(false);
	SetLogLevel(LOG_LEVEL_3);
	LOG_ANY("AFTER-{}", std::string("секрет"));
	return 0;
}
}

int main(int argc, char** argv) {
	if (argc > 1 && strcmp(argv[1], "--write") == 0) return Write();
	if (argc > 1 && strcmp(argv[1], "--safe") == 0) return WriteSafe();

	wchar_t exe[MAX_PATH];
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	std::wstring dir = exe;
	dir.resize(dir.rfind(L'\\'));
	const std::wstring log = dir + L"\\log\\test_log.exe.log";
	DeleteFileW(log.c_str());

	STARTUPINFOW si{ sizeof(si) };
	PROCESS_INFORMATION pi{};
	std::wstring cmd = std::format(L"\"{}\" --write", exe);
	const ULONGLONG start = GetTickCount64();
	if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
		std::printf("FAIL cannot start the child\n");
		return 1;
	}
	WaitForSingleObject(pi.hProcess, 30000);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	const ULONGLONG took = GetTickCount64() - start;

	std::ifstream in(log, std::ios::binary);
	std::string all((std::istreambuf_iterator<char>(in)), {});
	int failed = 0;
	auto check = [&](const char* what, bool ok, const std::string& note = {}) {
		if (!ok) failed++;
		std::printf("%s %s%s%s\n", ok ? "ok  " : "FAIL", what, note.empty() ? "" : ": ", note.c_str());
	};
	int narrow = 0, wide = 0, bad = 0, last = 0;
	size_t pos = 0;
	while (pos < all.size()) {
		size_t end = all.find('\n', pos);
		if (end == std::string::npos) end = all.size();
		std::string line = all.substr(pos, end - pos);
		pos = end + 1;
		if (!line.empty() && line.back() == '\r') line.pop_back();
		if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
		if (line.empty()) continue;
		// "dd.mm|hh:mm:ss.mmm|ttttt text"
		const bool prefix = line.size() > 25 && line[2] == '.' && line[5] == '|' && line[8] == ':' && line[14] == '.' && line[18] == '|';
		if (!prefix) {
			bad++;
			continue;
		}
		if (line.find("narrow ") != std::string::npos && line.ends_with(" привет")) narrow++;
		else if (line.find("wide ") != std::string::npos && line.ends_with(" мир")) wide++;
		else if (line.ends_with("[WARN] last line")) last++;
		else bad++;
	}
	check("the child wrote and exited", took < 20000, std::format("{} ms", took));
	check("every narrow line, UTF-8 intact", narrow == kThreads * kLines / 2, std::format("{} of {}", narrow, kThreads * kLines / 2));
	check("every wide line", wide == kThreads * kLines / 2, std::format("{} of {}", wide, kThreads * kLines / 2));
	check("the last line, written on exit", last == 1);
	check("no broken or mixed lines", bad == 0, std::format("{}", bad));

	// The safe log.
	const std::wstring report = dir + L"\\log\\FluentSwitcher-report.log";
	DeleteFileW(log.c_str());
	DeleteFileW(report.c_str());
	cmd = std::format(L"\"{}\" --safe", exe);
	if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
		std::printf("FAIL cannot start the child\n");
		return 1;
	}
	WaitForSingleObject(pi.hProcess, 30000);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	auto read = [](const std::wstring& path) {
		std::ifstream f(path, std::ios::binary);
		return std::string((std::istreambuf_iterator<char>(f)), {});
	};
	const std::string safe = read(report), main = read(log);
	auto has = [](const std::string& text, const char* what) { return text.find(what) != std::string::npos; };
	check("safe: the report file is there", !safe.empty());
	check("safe: a typed word closed, its length shown", has(safe, "typed <9>") && !has(safe, "пароль"));
	check("safe: a narrow string closed", has(safe, "narrow <10>") && !has(safe, "secretword"));
	check("safe: a pointer and a view into the heap closed", !has(safe, "heapsecret"));
	check("safe: the program's literals open", has(safe, "reason a word as typed") && has(safe, "literal pointer not a letter") &&
		has(safe, "literal view from the image"));
	check("safe: LogPlain open", has(safe, "plain notepad.exe"));
	check("safe: a char closed", has(safe, "char *") && !has(safe, "char я"));
	check("safe: a letter key closed", has(safe, "key <key>"));
	check("safe: a control key by name", has(safe, "key RCtrl") || has(safe, "key RControl"), "RCtrl");
	check("safe: Ctrl + C shown", has(safe, "hotkey LCtrl + C"));
	check("safe: Shift + a letter closed", has(safe, "hotkey LShift + <key>"));
	check("safe: Ctrl + Alt + a letter (AltGr) closed", has(safe, "+ <key>") && !has(safe, "+ Q"));
	check("safe: right Alt + a letter closed", !has(safe, "+ W"));
	check("safe: a width spec still works", has(safe, "width <3>         |"));
	check("safe: no line made before the switch", !has(safe, "LEAK") && !has(safe, "FULL-"));
	check("safe: nothing after it", !has(safe, "AFTER-"));
	check("safe: the full log before and after it", has(main, "FULL-визит") && has(main, "AFTER-секрет"));

	// The folder next to the exe closed for writing (bdvrt's portable copy, 07.11.2026): a copy of this exe in a folder
	// of its own where "log" is a file, not a folder - both logs go to %LOCALAPPDATA%\FluentSwitcher\log (here a
	// LOCALAPPDATA of the test's own).
	const std::wstring blocked = dir + L"\\blocked", logDir = blocked + L"\\log", local = dir + L"\\local-test";
	CreateDirectoryW(blocked.c_str(), nullptr);
	CopyFileW(exe, (blocked + L"\\test_log.exe").c_str(), FALSE);
	cmd = std::format(L"\"{}\\test_log.exe\" --safe", blocked);
	const std::wstring fallback = local + L"\\FluentSwitcher\\log";
	DeleteFileW((fallback + L"\\FluentSwitcher-report.log").c_str());
	DeleteFileW((fallback + L"\\test_log.exe.log").c_str());
	RemoveDirectoryW(fallback.c_str());
	RemoveDirectoryW((local + L"\\FluentSwitcher").c_str());
	RemoveDirectoryW(local.c_str());
	CreateDirectoryW(local.c_str(), nullptr);
	{
		std::ofstream block(logDir, std::ios::binary);
		block << "not a folder";
	}
	SetEnvironmentVariableW(L"LOCALAPPDATA", local.c_str());
	if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
		std::printf("FAIL cannot start the child\n");
		return 1;
	}
	WaitForSingleObject(pi.hProcess, 30000);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	const std::string moved = read(fallback + L"\\FluentSwitcher-report.log"),
	                  movedMain = read(fallback + L"\\test_log.exe.log");
	check("fallback: the report in %LOCALAPPDATA%\\FluentSwitcher\\log", has(moved, "typed <9>") && !has(moved, "пароль"));
	check("fallback: the full log there too", has(movedMain, "FULL-визит") && has(movedMain, "AFTER-секрет"));
	DeleteFileW(logDir.c_str());
	std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
	return failed ? 1 : 0;
}
