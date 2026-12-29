#pragma once

#include "startup/scheduler.h"
#include "startup/reguser.h"

#include <sddl.h>
#pragma comment(lib, "advapi32.lib")

// SID текущего пользователя: для задачи Планировщика на пользователя (FluentSwitcherTask-<SID>),
// чтобы два администратора на одном ПК не перетирали автозапуск друг друга (План 10, Code Review #9).
inline std::wstring CurrentUserSidString()
{
	HANDLE token = nullptr;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
		return {};
	BYTE buf[256];
	DWORD size = 0;
	std::wstring res;
	if (GetTokenInformation(token, TokenUser, buf, sizeof(buf), &size)) {
		LPWSTR sidStr = nullptr;
		if (ConvertSidToStringSidW(((TOKEN_USER*)buf)->User.Sid, &sidStr) && sidStr) {
			res = sidStr;
			LocalFree(sidStr);
		}
	}
	CloseHandle(token);
	return res;
}

inline std::wstring UserTaskName()
{
	const std::wstring sid = CurrentUserSidString();
	return sid.empty() ? std::wstring(c_wszTaskName) : (std::wstring(c_wszTaskName) + L"-" + sid);
}

inline TStatus SetRegRun()
{
	std::wstring sPath;
    IFS_RET(PathUtils::GetPath_exe_noLower(sPath));
	IFS_RET(Startup::AddWindowsRun(c_sRegRunValue, sPath.c_str(), c_sArgAutostart));

	RETURN_SUCCESS;
}
inline TStatus CheckRegRun(bool& isAllOk, bool& isHasTask)
{
	std::wstring sPath;
    IFS_RET(PathUtils::GetPath_exe_noLower(sPath));
	IFS_RET(Startup::CheckAutoStartUser(isAllOk, isHasTask, c_sRegRunValue, sPath.c_str(), c_sArgAutostart));

	RETURN_SUCCESS;
}
inline TStatus DelRegRun() {
	bool isUserAllOk = false;
	bool isUserHasTask = false;
	IFS_RET(CheckRegRun(isUserAllOk, isUserHasTask));
	if (isUserHasTask) {
		IFS_RET(Startup::RemoveWindowsRun(c_sRegRunValue));
	}
	RETURN_SUCCESS;
}

inline TStatus SetSchedule()
{

	std::wstring sPath;
    IFS_RET(PathUtils::GetPath_exe_noLower(sPath));
	const std::wstring taskName = UserTaskName();

	Startup::CreateTaskSheduleParm parm;
	parm.fAsAdmin = true;
	parm.sPath = sPath.c_str();
	parm.taskName = taskName.c_str();
	parm.sArgs = c_sArgAutostart;
	parm.removeOld = true;

	IFS_RET(Startup::CreateTaskShedule2(parm));

	// Мягкая очистка старой общей задачи \FluentSwitcherTask, только если она ведёт к нашему exe.
	if (taskName != c_wszTaskName) {
		Startup::CheckTaskSheduleParm legacy;
		legacy.taskName = c_wszTaskName;
		legacy.sPath = sPath.c_str();
		legacy.sArgs = c_sArgAutostart;
		if (Startup::CheckTaskShedule(legacy) == TStatus::SW_ERR_SUCCESS && legacy.isTaskExists && legacy.isPathEqual) {
			IFS_LOG(Startup::RemoveTaskShedule(c_wszTaskName));
		}
	}

	RETURN_SUCCESS;

}

inline TStatus CheckSchedule(bool& isAllOk, bool& isHasTask, std::wstring* matchedTask = nullptr)
{
	std::wstring sPath;
    IFS_RET(PathUtils::GetPath_exe_noLower(sPath));
	const std::wstring taskName = UserTaskName();

	Startup::CheckTaskSheduleParm parm;
	parm.taskName = taskName.c_str();
	parm.sPath = sPath.c_str();
	parm.sArgs = c_sArgAutostart;
	IFS_RET(Startup::CheckTaskShedule(parm));
	if (parm.isTaskExists) {
		isHasTask = true;
		isAllOk = parm.isPathEqual && parm.isSettingsCorrect;
		if (matchedTask) *matchedTask = taskName;
		RETURN_SUCCESS;
	}
	// Совместимость со старой задачей \FluentSwitcherTask (до 1.7.0), если она наша.
	if (taskName != c_wszTaskName) {
		Startup::CheckTaskSheduleParm legacy;
		legacy.taskName = c_wszTaskName;
		legacy.sPath = sPath.c_str();
		legacy.sArgs = c_sArgAutostart;
		IFS_RET(Startup::CheckTaskShedule(legacy));
		if (legacy.isTaskExists && legacy.isPathEqual) {
			isHasTask = true;
			isAllOk = legacy.isSettingsCorrect;
			if (matchedTask) *matchedTask = c_wszTaskName;
			RETURN_SUCCESS;
		}
	}
	isHasTask = false;
	isAllOk = false;
	RETURN_SUCCESS;
}

inline TStatus DelSchedule() {
	std::wstring sPath;
    IFS_RET(PathUtils::GetPath_exe_noLower(sPath));
	const std::wstring taskName = UserTaskName();

	Startup::CheckTaskSheduleParm parm;
	parm.taskName = taskName.c_str();
	parm.sPath = sPath.c_str();
	parm.sArgs = c_sArgAutostart;
	IFS_RET(Startup::CheckTaskShedule(parm));
	if (parm.isTaskExists)
		IFS_RET(Startup::RemoveTaskShedule(taskName.c_str()));

	if (taskName != c_wszTaskName) {
		Startup::CheckTaskSheduleParm legacy;
		legacy.taskName = c_wszTaskName;
		legacy.sPath = sPath.c_str();
		legacy.sArgs = c_sArgAutostart;
		if (Startup::CheckTaskShedule(legacy) == TStatus::SW_ERR_SUCCESS && legacy.isTaskExists && legacy.isPathEqual)
			IFS_RET(Startup::RemoveTaskShedule(c_wszTaskName));
	}
	RETURN_SUCCESS;
}

// FluentSwitcher.exe раньше назывался SimpleSwitcher.exe. Автозапуск под прежним именем, который ведёт
// к SimpleSwitcher.exe в нашей папке, переносится на новое имя и этот exe: иначе после удаления старого
// файла программа перестала бы запускаться с Windows. Чужую установку SimpleSwitcher (другая папка) не трогаем.
inline void MigrateOldAutostart() {
	auto func = []() -> TStatus {
		const auto old_exe = (PathUtils::GetPath_folder_noLower2() / c_sExeNameOld).wstring();
		std::wstring cur_exe;
		IFS_RET(PathUtils::GetPath_exe_noLower(cur_exe));
		const std::wstring taskName = UserTaskName();

		bool oldRunOurs = false;
		bool hasOldRun = false;
		IFS_RET(Startup::CheckAutoStartUser(oldRunOurs, hasOldRun, c_sRegRunValueOld, old_exe.c_str(), c_sArgAutostart));
		if (oldRunOurs) {
			LOG_ANY(L"autostart: Run value {} -> {}", c_sRegRunValueOld, c_sRegRunValue);
			IFS_RET(Startup::RemoveWindowsRun(c_sRegRunValueOld));
			IFS_RET(SetRegRun());
		}

		Startup::CheckTaskSheduleParm parm;
		parm.taskName = c_wszTaskNameOld;
		parm.sPath = old_exe.c_str();
		parm.sArgs = c_sArgAutostart;
		IFS_RET(Startup::CheckTaskShedule(parm));
		if (parm.isTaskExists && parm.isPathEqual) {
			if (!Utils::IsSelfElevated()) {
				LOG_WARN(L"autostart: moving the task {} needs administrator rights", c_wszTaskNameOld);
			} else {
				LOG_ANY(L"autostart: task {} -> {}", c_wszTaskNameOld, taskName);
				IFS_RET(Startup::RemoveTaskShedule(c_wszTaskNameOld));
				IFS_RET(SetSchedule());
			}
		}

		// Перенос общей задачи FluentSwitcherTask -> FluentSwitcherTask-<SID> (1.7.0), если она ведёт к нашему exe.
		if (taskName != c_wszTaskName) {
			Startup::CheckTaskSheduleParm legacy;
			legacy.taskName = c_wszTaskName;
			legacy.sPath = cur_exe.c_str();
			legacy.sArgs = c_sArgAutostart;
			IFS_RET(Startup::CheckTaskShedule(legacy));
			if (legacy.isTaskExists && legacy.isPathEqual && Utils::IsSelfElevated()) {
				LOG_ANY(L"autostart: migrating legacy task {} -> {}", c_wszTaskName, taskName);
				IFS_RET(SetSchedule());
			}
		}
		RETURN_SUCCESS;
	};
	IFS_LOG(func());
}

// Аргументы этого запуска: командная строка без пути к exe.
inline std::wstring OwnArgs() {
	std::wstring_view cmd = GetCommandLineW();
	size_t end = cmd.starts_with(L'"') ? cmd.find(L'"', 1) : cmd.find(L' ');
	if (end == std::wstring_view::npos) return {};
	cmd.remove_prefix(end + 1);
	while (cmd.starts_with(L' ')) cmd.remove_prefix(1);
	return std::wstring(cmd);
}

// Режим "работать в программах администратора", а запущены без прав: запускаем копию с правами, эта выходит.
// Есть наша задача планировщика (автозапуск в этом режиме) - через неё, без запроса Windows; нет - запрос UAC.
// /no-elevate: не повышать (окно настроек так запускает движок, если в запросе Windows нажали "Нет").
// false - копия не запустилась (в запросе отказали): работаем как есть, только в обычных программах.
inline bool RunElevatedCopy() {
	const auto args = OwnArgs();
	if (args.contains(L"/no-elevate")) {
		return false;
	}
	bool taskOk = false;
	bool hasTask = false;
	std::wstring matchedTask;
	IFS_LOG(CheckSchedule(taskOk, hasTask, &matchedTask));
	// /set-autostart задача не передаст: с ним - через запрос.
	if (taskOk && !matchedTask.empty() && !args.contains(L"/set-autostart")) {
		if (Startup::RunTaskShedule(matchedTask.c_str()) == TStatus::SW_ERR_SUCCESS) {
			LOG_ANY(L"elevated copy started by the task {}", matchedTask);
			return true;
		}
	}
	std::wstring exe;
	IFS_LOG(PathUtils::GetPath_exe_noLower(exe));
	SHELLEXECUTEINFOW sei = { sizeof(sei) };
	sei.lpVerb = L"runas";
	sei.lpFile = exe.c_str();
	sei.lpParameters = args.c_str();
	sei.nShow = SW_SHOWNORMAL;
	if (!ShellExecuteExW(&sei)) {
		LOG_WARN(L"elevated copy not started: {}", GetLastError());
		return false;
	}
	return true;
}

inline bool autostart_get() {
	bool isUserAllOk = false;
	bool isUserHasTask = false;
	IFS_LOG(CheckRegRun(isUserAllOk, isUserHasTask));

	bool isAdminAllOk = false;
	bool isAdminHasTask = false;
	IFS_LOG(CheckSchedule(isAdminAllOk, isAdminHasTask));

	return conf_get_unsafe()->MonitorAdmin() ? isAdminAllOk && !isUserHasTask
		: isUserAllOk && !isAdminHasTask;

}
inline bool autostart_set(bool enable) {
	auto func = [enable]() -> TStatus {
		if (conf_get_unsafe()->MonitorAdmin()) {
			IFS_RET(DelRegRun());
			if (enable) {
				IFS_RET(SetSchedule());
			}
			else {
				IFS_RET(DelSchedule());
			}
		}
		else {
			IFS_RET(DelSchedule());
			if (enable) {
				IFS_RET(SetRegRun());
			}
			else {
				IFS_RET(DelRegRun());
			}
		}
		RETURN_SUCCESS;
	};
	return func() == TStatus::SW_ERR_SUCCESS;
}

// /set-autostart=1 или =0 от окна настроек: включить или выключить автозапуск, когда права уже есть.
inline void ApplyAutostartArg() {
	const auto args = OwnArgs();
	for (bool on : { true, false }) {
		if (args.contains(on ? L"/set-autostart=1" : L"/set-autostart=0")) {
			LOG_ANY(L"autostart from the command line: {}", on);
			autostart_set(on);
		}
	}
}



