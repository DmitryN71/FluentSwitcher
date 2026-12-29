// tools\test_console.cmd: ConsolePrograms::Allowed (src\ConsolePrograms.h) on a hidden console of its own - cmd.exe with
// ping.exe running in it: the window's own program, one started in it (the process tree), one that is not there. And
// cmd.exe with ftp.exe waiting at its prompt: a program that asks for passwords keeps the console blocked, unless it is in
// the list itself. Nothing is shown and no keys are sent; the consoles and all started in them close with the test (a job).
#include <windows.h>
#include <cstdio>
#include <set>
#include <string>

#include "ConsolePrograms.h"

static int failed = 0;

static void Expect(HWND w, const std::set<std::wstring>& programs, bool want, const char* what) {
	Sleep(2100); // the answer for a window is kept 2 s
	const bool got = ConsolePrograms::Allowed(w, programs);
	printf("%s %s\n", got == want ? "ok    " : "FAILED", what);
	if (got != want) failed++;
}

// A hidden console with `command`, in the job (closing it ends all started there); its window, or nullptr.
static HWND StartConsole(HANDLE job, const wchar_t* command) {
	STARTUPINFOW si{ sizeof(si) };
	si.dwFlags = STARTF_USESHOWWINDOW;
	si.wShowWindow = SW_HIDE;
	PROCESS_INFORMATION pi{};
	std::wstring line = command;
	if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE | CREATE_SUSPENDED, nullptr,
	                    nullptr, &si, &pi)) {
		printf("FAILED to start %ls\n", command);
		return nullptr;
	}
	AssignProcessToJobObject(job, pi.hProcess);
	ResumeThread(pi.hThread);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	Sleep(1500); // cmd starts the program
	struct Find {
		DWORD pid;
		HWND w;
	} find{ pi.dwProcessId, nullptr };
	EnumWindows([](HWND h, LPARAM l) {
		auto* f = (Find*)l;
		DWORD pid = 0;
		GetWindowThreadProcessId(h, &pid);
		wchar_t cls[64] = {};
		GetClassNameW(h, cls, 64);
		if (pid == f->pid && wcscmp(cls, L"ConsoleWindowClass") == 0) {
			f->w = h;
			return FALSE;
		}
		return TRUE;
	}, (LPARAM)&find);
	if (!find.w) printf("FAILED: no console window of %ls (pid %lu)\n", command, pi.dwProcessId);
	return find.w;
}

int main() {
	HANDLE job = CreateJobObjectW(nullptr, nullptr);
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
	limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
	struct Find {
		HWND w;
	} find{ StartConsole(job, L"cmd.exe /c ping -n 30 127.0.0.1 >nul") };
	if (!find.w) {
		CloseHandle(job);
		return 1;
	}
	Expect(find.w, { L"cmd.exe" }, true, "cmd.exe - the program of the window");
	Expect(find.w, { L"ping.exe" }, true, "ping.exe - started in it (the process tree)");
	Expect(find.w, { L"far.exe" }, false, "far.exe - not there");
	Expect(find.w, {}, false, "an empty list");
	wchar_t system[MAX_PATH] = {};
	GetSystemDirectoryW(system, MAX_PATH);
	Expect(find.w, { ConsolePrograms::Lower(std::wstring(system) + L"\\cmd.exe") }, true, "cmd.exe by its full path");
	// ftp.exe waits at its prompt (no connection): it asks for passwords - the console is blocked even with cmd.exe listed.
	if (HWND ftp = StartConsole(job, L"cmd.exe /c ftp.exe")) {
		Expect(ftp, { L"cmd.exe" }, false, "cmd.exe with ftp.exe in it - a program that asks for passwords");
		Expect(ftp, { L"cmd.exe", L"ftp.exe" }, true, "... and ftp.exe in the list itself");
	}
	else
		failed++;
	CloseHandle(job); // ends the consoles and all started in them
	printf(failed ? "\n%d FAILED\n" : "\nall passed\n", failed);
	return failed ? 1 : 0;
}
