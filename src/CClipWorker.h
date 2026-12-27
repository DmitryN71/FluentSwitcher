#pragma once

#include <sddl.h>

enum EClipRequest
{
	CLRMY_NONE = 0,

	CLRMY_GET_FROM_CLIP,
	CLRMY_hk_COPY,
	CLRMY_hk_INSERT,
    CLRMY_hk_RESTORE,
};

// "Буфер занят": пока SimpleSwitcher сам работает с буфером (Ctrl+C выделенного текста, свой текст,
// восстановление старого содержимого), взведено именованное событие. Менеджеры буфера (FluentClipper)
// такие изменения в историю не записывают. Договорённость - INTEROP.md, раздел 3, п. 2.
class ClipboardBusySignal {
	HANDLE m_event = nullptr;
	int m_generation = 0;
public:
	ClipboardBusySignal() {
		// Открыть на ожидание может любой процесс сеанса, в том числе обычный, когда SimpleSwitcher
		// запущен от администратора. Менять состояние - только SYSTEM и администраторы (и мы: у создателя полный доступ).
		PSECURITY_DESCRIPTOR sd = nullptr;
		ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x00100000;;;AU)",
			SDDL_REVISION_1, &sd, nullptr);
		SECURITY_ATTRIBUTES sa = { sizeof(sa), sd, FALSE };
		m_event = CreateEventW(sd ? &sa : nullptr, TRUE, FALSE, L"Local\\SimpleSwitcher.ClipboardBusy");
		IFW_LOG(m_event != nullptr);
		if (sd) LocalFree(sd);
	}
	~ClipboardBusySignal() { if (m_event) CloseHandle(m_event); }
	ClipboardBusySignal(const ClipboardBusySignal&) = delete;
	ClipboardBusySignal& operator=(const ClipboardBusySignal&) = delete;

	// Взводит сигнал; возвращает номер этой работы с буфером.
	int Set() {
		if (m_event) SetEvent(m_event);
		return ++m_generation;
	}
	int Current() const { return m_generation; }
	// Снимает сигнал, если после Set() с этим номером не началась новая работа с буфером.
	void Reset(int generation) {
		if (generation == m_generation && m_event) ResetEvent(m_event);
	}
};


class CClipWorker
{
	static HWND ClipOwner() {
		return g_guiHandle.load(std::memory_order_acquire);
	}
	bool Open(CAutoClipBoard& clip) {
		auto res = clip.Open(ClipOwner());
		IFS_LOG(res);
		return res == TStatus::SW_ERR_SUCCESS;
	}
	TStatus Open2(CAutoClipBoard& clip) {
		return clip.Open(ClipOwner());
	}

// ----------------- Backup и восстановление

private:
	// Форматы и их данные в том порядке, в каком их положила программа-источник: многие программы
	// при вставке берут первый подходящий, так что порядок тоже надо вернуть.
	std::vector<std::pair<UINT, std::vector<std::uint8_t>>> m_backup;
	// Оформление (HTML, RTF) и картинки - в пределах этого объёма; текст - до 16 МБ.
	const size_t MAX_RICH_SIZE = 32 * 1024 * 1024;
	const size_t MAX_TEXT_BACKUP_SIZE = 16 * 1024 * 1024;

	enum class Keep { No, Always, IfFits };
	// Что сохранять. Только форматы с данными в памяти (HGLOBAL) и только понятные: текст, оформление,
	// картинки, файлы. Внутренние форматы программ не читаем - чтение, например, ShadowWorkbook из Excel
	// ломает в нём вставку вырезанных строк. Поэтому ячейки Excel вернутся таблицей значений (HTML/RTF/текст),
	// без формул. CF_TEXT, CF_OEMTEXT, CF_BITMAP, CF_DIBV5 Windows восстановит сама из сохранённых.
	static Keep WhatToKeep(UINT format) {
		static const UINT dropEffect = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
		static const UINT idList = RegisterClipboardFormatW(CFSTR_SHELLIDLIST);
		static const UINT fileNameW = RegisterClipboardFormatW(CFSTR_FILENAMEW);
		static const UINT html = RegisterClipboardFormatW(L"HTML Format");
		static const UINT rtf = RegisterClipboardFormatW(L"Rich Text Format");
		static const UINT png = RegisterClipboardFormatW(L"PNG");
		if (Utils::is_in(format, CF_UNICODETEXT, CF_LOCALE, CF_HDROP, dropEffect, idList, fileNameW))
			return Keep::Always;
		if (Utils::is_in(format, html, rtf, png, CF_DIB))
			return Keep::IfFits;
		return Keep::No;
	}

public:
	bool HasBackup() {
		return !m_backup.empty();
	}
	void ClearBackup() {
		m_backup.clear();
	}
	bool BackupCurrent() {
		ClearBackup();

		CAutoClipBoard clip;
		if (!Open(clip)) return false;

		size_t richSize = 0;
		UINT format = 0;
		while ((format = EnumClipboardFormats(format)) != 0) {
			Keep keep = WhatToKeep(format);
			if (keep == Keep::No) continue;

			HANDLE hData = GetClipboardData(format);
			if (!hData) continue;

			size_t dataSize = GlobalSize(hData);
			if (dataSize == 0) continue;
			if (format == CF_UNICODETEXT && dataSize > MAX_TEXT_BACKUP_SIZE) {
				LOG_ANY(L"backup: skip CF_UNICODETEXT of {} bytes, too big", dataSize);
				continue;
			}
			if (keep == Keep::IfFits) {
				if (richSize + dataSize > MAX_RICH_SIZE) {
					LOG_ANY(L"backup: skip format {} of {} bytes, too big", format, dataSize);
					continue;
				}
				richSize += dataSize;
			}

			if (void* pData = GlobalLock(hData)) {
				auto* p = static_cast<uint8_t*>(pData);
				m_backup.emplace_back(format, std::vector<uint8_t>(p, p + dataSize));
				GlobalUnlock(hData);
			}
		}

		LOG_ANY(L"backup: {} formats", m_backup.size());
		return !m_backup.empty();
	}
	bool Restore() {

		if (m_backup.empty()) return false;

		CAutoClipBoard clip;
		if (!Open(clip)) return false;

		// Очистка обязательна перед записью своих форматов
		if (!EmptyClipboard()) return false;

		bool success = true;
		for (const auto& [format, data] : m_backup) {

			if (data.empty()) continue; // Пропуск пустых данных

			// Выделяем глобальную память для Windows
			HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, data.size());
			if (!hMem) {
				success = false;
				continue;
			}

			// Копируем данные в выделенную память
			if (void* pDest = GlobalLock(hMem)) {
				std::memcpy(pDest, data.data(), data.size());
				GlobalUnlock(hMem);

				// Передаем владение памятью системе
				if (!SetClipboardData(format, hMem)) {
					GlobalFree(hMem); // Освобождаем только если Set failed
					success = false;
				}
			}
			else {
				GlobalFree(hMem);
				success = false;
			}
		}

		ClearBackup();
		return success;
	}

// ------------------ Остальное

private:
	TStatus GetFromClipBoardOur(std::wstring& data)
	{
		LOG_ANY(L"1..");

		HANDLE hData = GetClipboardData(CF_UNICODETEXT);
		IFW_RET(hData != NULL);

		LOG_ANY(L"2..");

		LPVOID lockSrc = GlobalLock(hData);
		IFW_RET(lockSrc != NULL);

		TCHAR* sTextSrc = (TCHAR*)lockSrc;
		data = sTextSrc;

		// Снимается блокировка памяти по её описателю, не по указателю (ревью 11.10.2026: с указателем снятие не удавалось,
		// и блокировка оставалась).
		GlobalUnlock(hData);
		LOG_ANY_4(L"getted data. text='{}'", data);

		RETURN_SUCCESS;

	}
	TStatus OpenAndGetFromClipBoardOur(std::wstring& data)
	{
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) {
			LOG_ANY(L"skip no unicodetext");
            RETURN_SUCCESS;
        }
		CAutoClipBoard clip;
		IFS_RET(Open2(clip));
		IFS_RET(GetFromClipBoardOur(data));

		RETURN_SUCCESS;
	}

	TStatus PutToClipBoardOur(std::wstring& data)
	{
		IFW_RET(EmptyClipboard());

		HGLOBAL hglbCopy = GlobalAlloc(GMEM_MOVEABLE, (data.length() + 1) * sizeof(TCHAR));
		IFW_RET(hglbCopy != NULL);

		LPVOID lock = GlobalLock(hglbCopy);
		if (lock == NULL) {
			GlobalFree(hglbCopy);
			IFW_RET(FALSE);
		}

		TCHAR* sTextDst = (TCHAR*)lock;
		memcpy(sTextDst, data.c_str(), data.length() * sizeof(TCHAR));
		sTextDst[data.length()] = 0;

		// По описателю (как выше): Windows получает память уже без блокировки.
		GlobalUnlock(hglbCopy);
		LOG_ANY_4(L"putted text data='{}'", data);

		if (SetClipboardData(CF_UNICODETEXT, hglbCopy) == NULL) {
			GlobalFree(hglbCopy);
			IFW_RET(FALSE);
		}

		RETURN_SUCCESS;
	}

	    TStatus OpenAndPutToClipBoardOur(std::wstring& data) {
        if (data.empty())
            RETURN_SUCCESS;

        CAutoClipBoard clip;
        IFS_RET(Open2(clip));
        IFS_RET(PutToClipBoardOur(data));
        MarkTemporary();

        RETURN_SUCCESS;
    }

	// Метки "не записывать в историю" на временном тексте SimpleSwitcher (верхний регистр выделенного и т. п.).
	// Их соблюдают менеджеры буфера (FluentClipper, Ditto) и журнал буфера Windows (Win+V). INTEROP.md, п. 1.
	// Восстановленное старое содержимое так не метится: его прикрывает ClipboardBusySignal.
	static void MarkTemporary() {
		static const UINT formats[] = {
			RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"),
			RegisterClipboardFormatW(L"CanIncludeInClipboardHistory"), // DWORD 0 - нельзя
			RegisterClipboardFormatW(L"CanUploadToCloudClipboard"),    // DWORD 0 - нельзя
		};
		for (UINT f : formats) {
			HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
			if (h && !SetClipboardData(f, h)) GlobalFree(h);
		}
	}

public:
	ClipboardBusySignal busy;

    std::wstring getCurString() {
        std::wstring data;
        IFS_LOG(OpenAndGetFromClipBoardOur(data));

        LOG_ANY(L"buf: ????, len: {}", data.length());

        if (data.length() == 0) {
			LOG_ANY(L"Skip empty buffer");
        } else if (data.length() > 65536) {
			LOG_ANY(L"Skip length > 65536");
            data.clear();
        } else {
        }

        return data;
    }
    void setString(std::wstring& data) {
        IFS_LOG(OpenAndPutToClipBoardOur(data));
	}

    TStatus ClipboardClearFormat() {
		LOG_ANY(L"ClipboardClearFormat");

        if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) {
            RETURN_SUCCESS;
        }

        CAutoClipBoard clip;
        IFS_RET(Open2(clip));

        UINT format = 0;
        bool fFound = false;

        while (1) {
            format = EnumClipboardFormats(format);
			LOG_ANY(L"Found format {}", format);
            if (format == 0) {
                if (GetLastError() != ERROR_SUCCESS) {
                    IFW_LOG(FALSE);
                }
                break;
            }
            if (format >= 40000) {
                fFound = true;
                break;
            }
        }

		LOG_ANY(L"fFound={}", fFound);

        if (!fFound) {
			LOG_ANY(L"Skip clear format because format not found");
            RETURN_SUCCESS;
        }

        std::wstring data;
        IFS_RET(GetFromClipBoardOur(data));

        if (data.length() == 0) {
			LOG_ANY(L"skip empty data");
            RETURN_SUCCESS;
        }

        IFS_RET(PutToClipBoardOur(data));

        RETURN_SUCCESS;
    }

};


