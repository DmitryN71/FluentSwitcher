// FluentSwitcher.json пишут двое: движок (выученные слова, счёт исправлений раз в минуту) и окно настроек (Применить).
// Запись - по очереди, а прочитать-дополнить-записать - целиком под замком: иначе запись одного могла лечь поверх
// только что сделанной записи другого, и изменения пропадали. Замок не получен за 3 с (или его не открыть: движок
// от администратора, окно без прав) - пишем без него, как раньше.
#pragma once

#include <windows.h>
#include <sddl.h>

#pragma comment(lib, "advapi32.lib")

struct ConfigLock {
	HANDLE mutex = nullptr;
	bool owned = false;
	ConfigLock() {
		SECURITY_ATTRIBUTES sa{ sizeof(sa) };
		PSECURITY_DESCRIPTOR sd = nullptr;
		if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
				L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x00100001;;;AU)", SDDL_REVISION_1, &sd, nullptr)) {
			sa.lpSecurityDescriptor = sd;
		}
		mutex = CreateMutexW(sd ? &sa : nullptr, FALSE, L"Local\\FluentSwitcher.Config");
		if (sd) LocalFree(sd);
		if (!mutex && GetLastError() == ERROR_ACCESS_DENIED)
			mutex = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, L"Local\\FluentSwitcher.Config");
		if (mutex) {
			const DWORD r = WaitForSingleObject(mutex, 3000);
			owned = r == WAIT_OBJECT_0 || r == WAIT_ABANDONED;
		}
	}
	~ConfigLock() {
		if (owned) ReleaseMutex(mutex);
		if (mutex) CloseHandle(mutex);
	}
	ConfigLock(const ConfigLock&) = delete;
	ConfigLock& operator=(const ConfigLock&) = delete;
};
