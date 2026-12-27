// Проверка новой версии, как у FluentClipper: программа спрашивает у GitHub номер последнего выпуска и больше
// ничего не отправляет. Сама ничего не скачивает и не ставит - только сообщает и открывает страницу выпуска.
// Движок проверяет раз в день и показывает уведомление у часов (gui2/main.cpp), окно настроек - по кнопке
// "Проверить сейчас" (settings/src/pages.cpp). Что нашла последняя проверка - в update.json рядом с программой.
// Без wxWidgets: нужен и движку, и окну настроек.
#pragma once

#include <windows.h>
#include <wininet.h>
#include <sddl.h>

#include <chrono>
#include <fstream>
#include <string>

#include "json.hpp"
#include "fs_version.h"
#include "OpenAsUser.h"

#pragma comment(lib, "wininet.lib")
#pragma comment(lib, "advapi32.lib")

namespace Update {

inline const wchar_t kReleasesPage[] = L"https://github.com/DmitryN71/FluentSwitcher/releases";
inline const wchar_t kLatestApi[] = L"https://api.github.com/repos/DmitryN71/FluentSwitcher/releases/latest";
inline const long long kDayMs = 24LL * 60 * 60 * 1000;

// Файл выпуска на GitHub: откуда скачать и его SHA-256 (GitHub пишет его сам, "digest").
struct Asset {
	std::string url;    // https://github.com/.../releases/download/v1.5.5/FluentSwitcher-1.5.5-setup.exe
	std::string sha256; // строчными
};

struct Result {
	bool ok = false;
	std::string latest; // "1.2.0"
	std::wstring page;  // страница этого выпуска
	Asset setup, zip;   // установщик и архив (обновление по щелчку - Install)
	std::string error;  // для журнала, когда не ok
};

// "1.0.10" новее "1.0.9". Стадии суффиксов: test/alpha (1) < beta (2) < rc (3) < выпуск без суффикса (4);
// внутри одной стадии сравниваются числа ("1.5.0-beta10" новее "1.5.0-beta2", "1.6.0-rc1" новее "1.6.0-beta2").
inline bool IsNewer(const std::string& latestFull, const std::string& currentFull) {
	auto number = [](const std::string& v) { return v.substr(0, v.find('-')); };
	auto suffix = [](const std::string& v) { return v.find('-') == std::string::npos ? std::string() : v.substr(v.find('-') + 1); };
	// Числа через точку; в суффиксе ("beta2") - его число.
	auto compare = [](const std::string& latest, const std::string& current) {
		size_t a = 0, b = 0;
		while (a < latest.size() || b < current.size()) {
			long x = 0, y = 0;
			while (a < latest.size() && latest[a] != '.') {
				if (latest[a] >= '0' && latest[a] <= '9') x = x * 10 + (latest[a] - '0');
				a++;
			}
			while (b < current.size() && current[b] != '.') {
				if (current[b] >= '0' && current[b] <= '9') y = y * 10 + (current[b] - '0');
				b++;
			}
			if (x != y) return x > y ? 1 : -1;
			a++;
			b++;
		}
		return 0;
	};
	auto lower = [](std::string s) {
		for (char& c : s) c = (char)tolower((unsigned char)c);
		return s;
	};
	auto stage = [&](const std::string& s) {
		if (s.empty()) return 4;
		const std::string l = lower(s);
		if (l.starts_with("rc")) return 3;
		if (l.starts_with("beta")) return 2;
		if (l.starts_with("alpha") || l.starts_with("test")) return 1;
		return 0;
	};
	const int numbers = compare(number(latestFull), number(currentFull));
	if (numbers != 0) return numbers > 0;
	const std::string latestSuffix = suffix(latestFull), currentSuffix = suffix(currentFull);
	const int ls = stage(latestSuffix), cs = stage(currentSuffix);
	if (ls != cs) return ls > cs;
	if (ls == 0) {
		const std::string ll = lower(latestSuffix), cl = lower(currentSuffix);
		auto prefix = [](const std::string& s) {
			size_t i = 0;
			while (i < s.size() && !(s[i] >= '0' && s[i] <= '9')) i++;
			return s.substr(0, i);
		};
		const std::string lp = prefix(ll), cp = prefix(cl);
		if (lp != cp) return lp > cp;
	}
	return compare(latestSuffix, currentSuffix) > 0;
}

// Один запрос GET: ответ (до 1 МБ) - в body, код ответа - в status; false - не дозвались (error - почему). Ждёт до ~10 с
// на каждый шаг (нет сети, медленный прокси). Ничего не отправляет, кроме имени программы с версией; https - только
// по https (http - для тестов на этом компьютере). И для файла правил (RulesFile.h).
inline bool Fetch(const wchar_t* address, const wchar_t* headers, std::string& body, DWORD& status, std::string& error) {
	body.clear();
	status = 0;
	const std::string agent = std::string("FluentSwitcher/") + FS_VERSION;
	// Настройки прокси - системные, как у браузера.
	HINTERNET net = InternetOpenA(agent.c_str(), INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
	if (!net) {
		error = "InternetOpen: error " + std::to_string(GetLastError());
		return false;
	}
	DWORD timeout = 10000;
	InternetSetOptionW(net, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
	InternetSetOptionW(net, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));
	InternetSetOptionW(net, INTERNET_OPTION_SEND_TIMEOUT, &timeout, sizeof(timeout));
	const bool secure = wcsncmp(address, L"https://", 8) == 0;
	HINTERNET url = InternetOpenUrlW(net, address, headers, headers ? (DWORD)-1 : 0,
		INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_UI |
		(secure ? INTERNET_FLAG_SECURE : 0), 0);
	if (!url) {
		error = "InternetOpenUrl: error " + std::to_string(GetLastError());
		InternetCloseHandle(net);
		return false;
	}
	DWORD size = sizeof(status);
	HttpQueryInfoW(url, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &size, nullptr);
	char buffer[8192];
	DWORD got = 0;
	BOOL readOk = TRUE;
	while (body.size() < (1u << 20)) {
		readOk = InternetReadFile(url, buffer, sizeof(buffer), &got);
		if (!readOk || got == 0) break;
		body.append(buffer, got);
	}
	const DWORD readErr = readOk ? 0 : GetLastError();
	InternetCloseHandle(url);
	InternetCloseHandle(net);
	if (!readOk) {
		body.clear();
		error = "InternetReadFile: error " + std::to_string(readErr);
		return false;
	}
	return true;
}

// Один выпуск из ответа GitHub - номер, страница, установщик и архив.
inline Result FromRelease(const nlohmann::json& json) {
	Result r;
	std::string tag;
	if (json.is_object()) {
		auto it = json.find("tag_name");
		if (it != json.end() && it->is_string())
			tag = it->get<std::string>();
	}
	r.latest = !tag.empty() && (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag;
	r.page = std::wstring(kReleasesPage) + L"/tag/" + std::wstring(tag.begin(), tag.end()); // метки - ASCII
	// Установщик и архив этого выпуска - с их суммами; без суммы файл не годится для обновления по щелчку.
	// Поле может быть и null (у GitHub "digest" бывает пустым, пока файл загружается): value() на нём бросал исключение
	// из потока проверки - и движок падал раз в минуту после каждого запуска (ревью 11.10.2026).
	auto text = [](const nlohmann::json& o, const char* key) {
		const auto it = o.find(key);
		return it != o.end() && it->is_string() ? it->get<std::string>() : std::string();
	};
	if (json.is_object() && json.contains("assets") && json["assets"].is_array())
		for (const auto& a : json["assets"]) {
			if (!a.is_object()) continue;
			const std::string name = text(a, "name"), url = text(a, "browser_download_url");
			std::string digest = text(a, "digest");
			if (url.empty() || !digest.starts_with("sha256:")) continue;
			digest = digest.substr(7);
			for (auto& c : digest) c = (char)tolower((unsigned char)c);
			if (name.ends_with("-setup.exe")) r.setup = { url, digest };
			else if (name.ends_with(".zip")) r.zip = { url, digest };
		}
	r.ok = !r.latest.empty();
	if (!r.ok)
		r.error = "no tag_name in the answer";
	return r;
}

// Ответ GitHub: без бет - последний выпуск (releases/latest, беты GitHub туда не берёт); с бетами - самый новый из
// списка выпусков, и предварительных тоже (черновики - нет).
inline Result FromAnswer(const std::string& body, bool beta) {
	const auto json = nlohmann::json::parse(body, nullptr, false);
	if (!beta)
		return FromRelease(json);
	Result best;
	best.error = "no releases in the answer";
	if (!json.is_array())
		return best;
	for (const auto& release : json) {
		if (!release.is_object()) continue;
		if (const auto draft = release.find("draft"); draft != release.end() && draft->is_boolean() && draft->get<bool>())
			continue;
		Result r = FromRelease(release);
		if (r.ok && (!best.ok || IsNewer(r.latest, best.latest)))
			best = std::move(r);
	}
	return best;
}

inline const wchar_t kReleasesApi[] = L"https://api.github.com/repos/DmitryN71/FluentSwitcher/releases?per_page=30";

// Спрашивает GitHub сейчас; beta - "Обновляться до бета-версий".
inline Result Check(bool beta = false) {
	Result r;
	std::string body;
	DWORD status = 0;
	if (!Fetch(beta ? kReleasesApi : kLatestApi, L"Accept: application/vnd.github+json\r\n", body, status, r.error))
		return r;
	if (status != 200) {
		r.error = "GitHub answered " + std::to_string(status);
		return r;
	}
	return FromAnswer(body, beta);
}

inline long long NowMs() {
	using namespace std::chrono;
	return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

// Что нашла последняя проверка (update.json рядом с программой).
struct State {
	long long checkedAt = 0; // когда GitHub ответил, мс от 1970
	std::string latest;      // номер последней версии
	std::wstring page;       // её страница
	bool failed = false;     // "Проверить сейчас" не дозвалась GitHub
	std::string notified;    // о какой версии уже было уведомление у часов
	long long notifiedAt = 0; // когда было последнее из них, мс от 1970
	int notifiedTimes = 0;   // сколько их было об этой версии (с напоминаниями, RemindDue)
	Asset setup, zip;        // её установщик и архив
};

inline std::wstring StatePath(const std::wstring& folder) { return folder + L"\\update.json"; }

inline State Load(const std::wstring& folder) {
	State s;
	std::ifstream f(StatePath(folder), std::ios::binary);
	if (!f)
		return s;
	const auto json = nlohmann::json::parse(f, nullptr, false);
	if (!json.is_object())
		return s;
	try {
		s.checkedAt = json.value("checked_at", 0LL);
		s.latest = json.value("latest", std::string());
		const std::string page = json.value("page", std::string());
		s.page.assign(page.begin(), page.end()); // адрес - ASCII
		s.failed = json.value("failed", false);
		s.notified = json.value("notified", std::string());
		s.notifiedAt = json.value("notified_at", 0LL);
		// update.json до 1.6.5 этих полей не знал: уведомление уже было - одно.
		s.notifiedTimes = json.value("notified_times", s.notified.empty() ? 0 : 1);
		s.setup = { json.value("setup_url", std::string()), json.value("setup_sha256", std::string()) };
		s.zip = { json.value("zip_url", std::string()), json.value("zip_sha256", std::string()) };
	}
	catch (const std::exception&) {
		return State{};
	}
	return s;
}

inline bool Save(const std::wstring& folder, const State& s) {
	struct UpdateLock {
		HANDLE h = nullptr;
		bool held = false;
		UpdateLock() {
			SECURITY_ATTRIBUTES sa{ sizeof(sa) };
			PSECURITY_DESCRIPTOR sd = nullptr;
			if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
					L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;0x00100001;;;AU)", SDDL_REVISION_1, &sd, nullptr)) {
				sa.lpSecurityDescriptor = sd;
			}
			h = CreateMutexW(sd ? &sa : nullptr, FALSE, L"Local\\FluentSwitcher.Update");
			if (sd) LocalFree(sd);
			if (!h && GetLastError() == ERROR_ACCESS_DENIED)
				h = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, L"Local\\FluentSwitcher.Update");
			if (h) {
				const DWORD r = WaitForSingleObject(h, 3000);
				held = r == WAIT_OBJECT_0 || r == WAIT_ABANDONED;
			}
		}
		~UpdateLock() {
			if (held) ReleaseMutex(h);
			if (h) CloseHandle(h);
		}
	};
	UpdateLock lock;
	std::string page;
	for (wchar_t c : s.page) page += (char)c; // адрес - ASCII
	nlohmann::json json = {
		{ "checked_at", s.checkedAt },
		{ "latest", s.latest },
		{ "page", page },
		{ "failed", s.failed },
		{ "notified", s.notified },
		{ "notified_at", s.notifiedAt },
		{ "notified_times", s.notifiedTimes },
		{ "setup_url", s.setup.url },
		{ "setup_sha256", s.setup.sha256 },
		{ "zip_url", s.zip.url },
		{ "zip_sha256", s.zip.sha256 },
	};
	const std::wstring target = StatePath(folder);
	const std::wstring temp = target + L".tmp." + std::to_wstring(GetCurrentProcessId());
	{
		std::ofstream f(temp, std::ios::binary | std::ios::trunc);
		if (!f) return false;
		f << json.dump(2);
		f.flush();
		if (!f) {
			DeleteFileW(temp.c_str());
			return false;
		}
	}
	if (!MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
		DeleteFileW(temp.c_str());
		return false;
	}
	return true;
}

// Ответ проверки - в State. Неудачная автоматическая проверка ничего не меняет (повторится позже),
// неудачная "Проверить сейчас" запоминается: окно настроек предложит открыть страницу в браузере.
inline void Apply(State& s, const Result& r, bool manual) {
	if (r.ok) {
		s.checkedAt = NowMs();
		s.latest = r.latest;
		s.page = r.page;
		s.failed = false;
		s.setup = r.setup;
		s.zip = r.zip;
	}
	else if (manual) {
		s.failed = true;
	}
}

inline bool NewerKnown(const State& s) { return !s.latest.empty() && IsNewer(s.latest, FS_VERSION); }

// Уведомление о новой версии - одно, а Windows прячет его в Центр уведомлений, и его легко смахнуть вместе с другими
// (Дмитрий, 21.11.2026: 1.6.4 вышла, дома так и стояла 1.6.3). Не обновились - напомнить: через 3 дня после прошлого,
// всего не больше 3 уведомлений на версию.
inline const long long kRemindMs = 3 * kDayMs;
inline const int kNotifyTimes = 3;
inline bool RemindDue(const State& s, long long now) {
	return NewerKnown(s) && s.notified == s.latest && s.notifiedTimes < kNotifyTimes && now - s.notifiedAt >= kRemindMs;
}
// Уведомление о версии latest показано (первое или напоминание).
inline void Notified(State& s, long long now) {
	s.notifiedTimes = s.notified == s.latest ? s.notifiedTimes + 1 : 1;
	s.notified = s.latest;
	s.notifiedAt = now;
}

}
