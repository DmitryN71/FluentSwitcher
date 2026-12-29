// Главный поток движка: служебное окно (таймеры, команды окна настроек - SettingsIpc.h), значок у часов,
// флажок у текстового курсора и проверка обновлений (Update.h). Окно настроек - этот же exe с --settings, своим процессом (settings/).

#include "globals.h"
#include "AutoSwitch.h"
#include "KeyHold.h"
#include "TwoCaps.h"
#include "TrayIcon.h"
#include "CaretFlag.h"
#include "MouseFlag.h"
#include "LayoutSound.h"
#include "SettingsIpc.h"
#include "SettingsWindows.h"
#include "Update.h"
#include "UpdateInstall.h"
#include "RulesFile.h"
#include "ConfigLock.h"
#include "utils/WinTimer.h"

void WriteJournalLine(const std::string& utf8); // WorkerImplement.cpp: строка журнала автопереключения - в файл

void StartGui(std::function<void()> onExit = {}) {

	// Служебное окно + таймеры
	WinTimer timer;
	const HWND guiHwnd = timer.GetHandler();
	g_guiHandle.store(guiHwnd, std::memory_order_release);
	struct ClearGuiHandle {
		~ClearGuiHandle() { g_guiHandle.store(nullptr, std::memory_order_release); }
	} clearGuiHandle;

	// Команды окна настроек (SettingsIpc.h).
	SettingsIpc::AllowFromNormalPrograms(guiHwnd);
	SettingsIpc::CapsLockOffNow(); // CapsLock выключен в настройках, а горит с прошлого раза
	timer.AnswerHandler([](UINT msg, WPARAM wParam, LPARAM) { return SettingsIpc::Handle(msg, wParam); });

	TrayIcon trayIcon;
	CaretFlag caretFlag;
	MouseFlag mouseFlag; // уходит при выходе из цикла сообщений - указатель Windows возвращается
	LayoutSound layoutSound;

	// Счёт до трёх - отмены ДВух ЗАглавных и автопереключения, исправления вручную: на третий раз слово уходит в список
	// (исключения или "Переключать всегда"), о чём говорит уведомление у флага. true - ушло.
	// name - имя списка в настройках: слово отмечается выученным (learned), окно настроек так его и показывает.
	// warnTitle, warnText - уведомление на второй раз: слово не уходит в список молча (Дмитрий, 12.10.2026: "FluentSwitcher
	// это помнит и не переключает, когда нужно").
	struct Learned {
		std::string word;
		ULONGLONG at = 0;
		// Слово ушло в исключения - записи "Переключать всегда", ушедшие оттуда с ним, и была ли у каждой отметка "выучено":
		// взяли это назад (uncount - 2) - они возвращаются. Новое слово в списке - новая запись Learned, старое не тянется.
		std::vector<std::pair<std::string, bool>> forced;
	};
	std::map<std::string, Learned> lastLearned; // по имени списка: слово, которое только что ушло туда (uncount)
	std::unordered_map<std::string, uint64_t> countLastSeen;
	uint64_t countSeq = 0;
	auto countToList = [&](std::map<std::string, int>& counts, std::vector<std::string>& list, const char* name,
	                       const std::wstring& word, const char* title, const char* text, const char* warnTitle = nullptr,
	                       const char* warnText = nullptr) {
		const std::string utf8 = StrUtils::Convert(word);
		const std::string seenKey = std::string(name) + '\t' + utf8;
		countLastSeen[seenKey] = ++countSeq;
		if (const int count = ++counts[utf8]; count < 3) {
			if (count == 2 && warnTitle)
				trayIcon.Notify(StrUtils::Convert(std::vformat(LOC(warnTitle), std::make_format_args(utf8))),
				                StrUtils::Convert(std::string(LOC(warnText))), [] { show_main_wind(); });
			// Не больше 300 слов в счёте: при переполнении удаляем только 50 самых старых записей с count == 1 (LRU),
			// не стирая свежие кандидаты.
			if (counts.size() > 300) {
				std::vector<std::pair<uint64_t, std::string>> singles;
				singles.reserve(counts.size());
				for (const auto& [k, v] : counts) {
					if (v < 2 && k != utf8) {
						const auto it = countLastSeen.find(std::string(name) + '\t' + k);
						singles.emplace_back(it != countLastSeen.end() ? it->second : 0, k);
					}
				}
				std::sort(singles.begin(), singles.end());
				const size_t drop = (std::min<size_t>)(50, singles.size());
				for (size_t i = 0; i < drop; ++i) {
					counts.erase(singles[i].second);
					countLastSeen.erase(std::string(name) + '\t' + singles[i].second);
				}
			}
			return false;
		}
		counts.erase(utf8);
		countLastSeen.erase(seenKey);
		lastLearned[name] = { utf8, GetTickCount64() };
		if (std::ranges::find(list, utf8) == list.end()) list.push_back(utf8);
		auto& learned = conf_gui()->learned[name];
		if (std::ranges::find(learned, utf8) == learned.end()) learned.push_back(utf8);
		trayIcon.Notify(StrUtils::Convert(std::vformat(LOC(title), std::make_format_args(utf8))),
		                StrUtils::Convert(std::string(LOC(text))), [] { show_main_wind(); });
		return true;
	};
	// Отмену (исправление) тут же взяли назад - она не в счёт. Если она была третьей и слово уже ушло в список - вернуть
	// его оттуда, со счётом два. 0 - нечего снимать, 1 - снят счёт, 2 - слово убрано из списка.
	auto uncount = [&](std::map<std::string, int>& counts, std::vector<std::string>& list, const char* name,
	                   const std::wstring& word) {
		const std::string utf8 = StrUtils::Convert(word);
		if (const auto it = counts.find(utf8); it != counts.end()) {
			if (--it->second <= 0) counts.erase(it);
			return 1;
		}
		Learned& last = lastLearned[name];
		if (last.word != utf8 || GetTickCount64() - last.at > 60000) return 0;
		last = {};
		std::erase(list, utf8);
		std::erase(conf_gui()->learned[name], utf8);
		counts[utf8] = 2;
		LOG_ANY("{}: {} taken back from the list", name, utf8);
		return 2;
	};
	// Выученное в файл - как он есть на диске, со своим: там могут быть новые настройки из окна, которых мы ещё не
	// перечитали (окно сохранило их, пока мы ждали очереди к файлу, ConfigLock, - его ReloadConfig придёт следом), и
	// запись всего из памяти их бы стёрла. change - что поменять в прочитанном с диска. Файла нет - всё из памяти.
	// Прочитать не вышло (занят, испорчен): whole - всё из памяти, как раньше (выученное слово не терять); иначе -
	// ещё раз через минуту (счёт исправлений).
	bool fixCountsChanged = false;
	auto saveMerged = [&](const std::function<void(ProgramConfig&)>& change, bool whole) {
		ConfigLock lock;
		std::error_code ec;
		const bool exists = std::filesystem::is_regular_file(ProgramConfig::GetPath_Conf(), ec);
		ProgramConfig disk;
		const bool read = exists && cfg_details::LoadConfig(disk, false) == TStatus::SW_ERR_SUCCESS;
		if (!read && (exists || ec) && !whole) {
			LOG_WARN("config: can't read the file{}, fix counts wait", LogPlain(ec ? " (" + ec.message() + ")" : std::string()));
			fixCountsChanged = true;
			return;
		}
		fixCountsChanged = false;
		if (!read) {
			cfg_details::SaveGuiConfig();
			return;
		}
		change(disk);
		disk.autoswitch_fix = conf_gui()->autoswitch_fix; // счёт исправлений - движка: окно его не меняет
		IFS_LOG(cfg_details::Save_conf(disk));
	};
	// Счёт исправлений вручную изменился - в файл раз в минуту, а не на каждое исправление.
	auto saveFixCounts = [&] { saveMerged([](ProgramConfig&) {}, false); };
	// Слова ушли в списки (имя списка - слово), вернулись оттуда или изменился их счёт: в памяти - уже; движку - сразу, в
	// файл - только эти слова (их счёт, место в списке и отметка "выучено"), одной записью: слово ушло в исключения, а
	// записи - из "Переключать всегда" - движок видит это сразу целиком (ревью 1.5.19).
	using ListWord = std::pair<const char*, std::wstring>;
	auto saveWords = [&](const std::vector<ListWord>& words) {
		cfg_details::ApplyGuiConfig();
		SettingsIpc::RebuildKeyHoldTablesFromGui();
		auto lists = [](ProgramConfig& c, std::string_view name) -> std::pair<std::map<std::string, int>*, std::vector<std::string>*> {
			if (name == "two_caps_exceptions") return { &c.two_caps_undo, &c.two_caps_exceptions };
			if (name == "autoswitch_exceptions") return { &c.autoswitch_undo, &c.autoswitch_exceptions };
			return { &c.autoswitch_fix, &c.autoswitch_force };
		};
		saveMerged([&](ProgramConfig& disk) {
			for (const auto& [name, word] : words) {
				const std::string utf8 = StrUtils::Convert(word);
				auto [memCounts, memList] = lists(*conf_gui(), name);
				auto [diskCounts, diskList] = lists(disk, name);
				if (const auto it = memCounts->find(utf8); it != memCounts->end())
					(*diskCounts)[utf8] = it->second;
				else
					diskCounts->erase(utf8);
				auto same = [&](const std::vector<std::string>& from, std::vector<std::string>& to) {
					const bool in = std::ranges::find(from, utf8) != from.end();
					if (!in)
						std::erase(to, utf8);
					else if (std::ranges::find(to, utf8) == to.end())
						to.push_back(utf8);
				};
				same(*memList, *diskList);
				same(conf_gui()->learned[name], disk.learned[name]);
			}
		}, true);
	};
	auto saveWord = [&](const char* name, const std::wstring& word) { saveWords({ { name, word } }); };
	timer.CycleTimer([&] {
		if (fixCountsChanged) saveFixCounts();
		// Запись для отчёта (SettingsIpc.h) - не дольше часа: о ней могли забыть. Записанное остаётся в файле.
		if (LogSafe() && GetTickCount64() - SettingsIpc::reportSince > SettingsIpc::kReportMs) {
			LOG_ANY("report: an hour has passed, recording stopped");
			SetLogSafe(false);
		}
	}, 60 * 1000);

	// Стрелка CapsLock у флага (flag_capslock): CapsLock сменился - флаг на указателе собрать заново (флаг у текстового
	// курсора берёт его при каждом показе сам) и показать, и "ненадолго". Отпускание CapsLock приходит из перехвата
	// (WM_CapsLockNotif; флаг у текстового курсора перехват толкнул сам); переключённое иначе и прочитанное в тот миг
	// по-старому - раз в 2 с ниже.
	bool capsShown = IconMgr::CapsShown();
	auto capsChanged = [&](bool pressed) {
		const bool now = IconMgr::CapsShown();
		if (now == capsShown && !pressed) return;
		capsShown = now;
		if (!pressed) CaretFlagPoke(0, CaretFlagDetails::PokeLayoutOrCaps);
		mouseFlag.OnLayout(0, FlagShowReason::Layout);
	};

	// Буквы вместо флага - цвета текста панели задач: сменилась её тема (светлая / тёмная) - перерисовать значок.
	// Смену темы, курсоров и DPI ловит скрытое top-level окно WinTray::listener по WM_SETTINGCHANGE / WM_DISPLAYCHANGE
	// (без 2-секундного опроса реестра в фоне; форум, tehkonst, 24.11.2026).
	bool taskbarDark = FluentMenu::TaskbarDark();
	trayIcon.TrayHandler().OnSettingChange([&] {
		mouseFlag.WatchSettings();
		trayIcon.OnDisplayChange();
		const bool now = FluentMenu::TaskbarDark();
		if (now == taskbarDark) return;
		taskbarDark = now;
		if (LetterIcons::Is(conf_get_unsafe()->flagsSet)) trayIcon.Update();
	});
	timer.CycleTimer([&] {
		mouseFlag.WatchCursor(); // если указатель подменён - проверить в памяти, не вернула ли его чужая программа
		capsChanged(false);
		trayIcon.Retry(); // и значок, который Windows не приняла (Проводник был занят)
	}, 2000);

	// Проверка обновлений: раз в минуту смотрим, не пора ли. Пора - через день после прошлого ответа GitHub
	// (первый раз - через минуту после запуска), после неудачи - не раньше чем через 6 часов. Запрос - в своём
	// потоке, ответ приходит сюда как WM_UpdateResult.
	const std::wstring folder = PathUtils::GetPath_folder_noLower2().wstring();
	struct {
		long long nextLook = 0; // раньше этого update.json даже не читаем
		long long lastTry = 0;
		bool busy = false;
		bool installing = false; // идёт обновление по щелчку (UpdateInstall.h)
		// "Обновляться до бета-версий" включили - проверить в ту же минуту, не дожидаясь суток с прошлой проверки: бета,
		// вышедшая после неё, иначе приходила только на следующий день (форум, jexx85, 09.11.2026).
		bool beta = conf_get_unsafe()->update_beta;
		bool now = false;
	} updates;
	// Обновление по щелчку оставляет установщик или архив во временной папке, портативная - FluentSwitcher.exe.old:
	// удалить при запуске и потом раз в минуту (установщик ещё мог работать, прежняя копия - выходить).
	Update::CleanUp(folder);
	timer.CycleTimer([&] {
		if (!updates.installing) Update::CleanUp(folder);
	}, 60 * 1000);
	// Правила автопереключения (RulesFile.h): свой rules.json рядом с программой, иначе скачанный, иначе встроенные.
	// Скачанный - раз в день (после неудачи - не раньше чем через 6 часов), в своём потоке; ответ - WM_RulesResult.
	// "Обновлять правила" выключили - обратно на встроенные (или свой файл) в ту же минуту; "Проверять обновления"
	// выключили - скачанные остаются, новых не качает.
	struct {
		long long nextLook = 0;
		long long lastTry = 0;
		bool busy = false;
		bool downloaded = true; // update_rules при последней загрузке
	} rules;
	auto loadRules = [&] {
		rules.downloaded = conf_get_unsafe()->update_rules;
		const auto l = RulesFile::Load(folder, rules.downloaded, FS_VERSION);
		SettingsIpc::RebuildKeyHoldTablesFromGui();
		for (const auto& n : l.notes) LOG_WARN("rules: {} - not taken", LogPlain(n));
		LOG_ANY("rules: {}{}{}, {} added, {} removed, {} left out", RulesFile::SourceName(l.source),
		        l.version.empty() ? "" : " ", LogPlain(l.version), l.added, l.removed, l.skipped.size());
		for (const auto& s : l.skipped) LOG_WARN("rules: left out {}", LogPlain(s));
	};
	loadRules();
	auto refreshRules = [&] {
		rules.lastTry = Update::NowMs();
		rules.busy = true;
		// Беты и "Обновляться до бета-версий" - rules-beta.json: новые правила - сначала им.
		const bool beta = conf_get_unsafe()->update_beta || RulesFile::IsBeta(FS_VERSION);
		std::thread([hwnd = g_guiHandle.load(std::memory_order_acquire), folder, beta] {
			auto* result = new RulesFile::Refreshed(RulesFile::Refresh(folder, FS_VERSION, {}, beta, false));
			if (!hwnd || !PostMessageW(hwnd, WM_RulesResult, 0, (LPARAM)result)) delete result;
		}).detach();
	};
	timer.CycleTimer([&] {
		if (rules.busy) return;
		if (conf_get_unsafe()->update_rules != rules.downloaded) {
			loadRules();
			rules.nextLook = 0;
		}
		// Не проверять обновления - и правил не качать: программа к GitHub не обращается совсем.
		if (!rules.downloaded || !conf_get_unsafe()->check_updates || RulesFile::Current() == RulesFile::Source::Local) return;
		const long long now = Update::NowMs();
		if (now < rules.nextLook) return;
		rules.nextLook = now + 60LL * 60 * 1000;
		const long long got = RulesFile::CacheTime(folder);
		if (now - got < Update::kDayMs) {
			rules.nextLook = std::min(rules.nextLook, got + Update::kDayMs);
			return;
		}
		if (now - rules.lastTry < 6LL * 60 * 60 * 1000) return;
		refreshRules();
	}, 60 * 1000);
	// Уведомления - с текстом: без него Windows уведомление не показывает, а убирает (1.5.5-test1: ни одного не было).
	if (g_updatedStart) {
		const std::string version = FS_VERSION;
		const auto state = Update::Load(folder);
		const bool shown = trayIcon.Notify(
			StrUtils::Convert(std::vformat(LOC("FluentSwitcher is updated to {}"), std::make_format_args(version))),
			StrUtils::Convert(std::string(LOC("Click to see what is new"))),
			[page = state.page.empty() ? std::wstring(Update::kReleasesPage) : state.page] { OpenAsUser(page); });
		LOG_ANY("update: started after the update to {}, note shown {}", LogPlain(version), shown);
	}
	timer.CycleTimer([&] {
		const bool beta = conf_get_unsafe()->update_beta;
		if (beta && !updates.beta) {
			LOG_ANY("update: betas turned on, checking now");
			updates.now = true;
		}
		updates.beta = beta;
		if (!conf_get_unsafe()->check_updates || updates.busy) return;
		const long long now = Update::NowMs();
		if (!std::exchange(updates.now, false)) {
			if (now < updates.nextLook) return;
			updates.nextLook = now + 60LL * 60 * 1000; // не позже чем через час: файл могло обновить окно настроек
			const auto state = Update::Load(folder);
			if (now - state.checkedAt < Update::kDayMs) {
				updates.nextLook = std::min(updates.nextLook, state.checkedAt + Update::kDayMs);
				return;
			}
			if (now - updates.lastTry < 6LL * 60 * 60 * 1000) return;
		}
		updates.lastTry = now;
		updates.busy = true;
		std::thread([hwnd = g_guiHandle.load(std::memory_order_acquire), beta = conf_get_unsafe()->update_beta] {
			auto* result = new Update::Result(Update::Check(beta));
			if (!hwnd || !PostMessageW(hwnd, WM_UpdateResult, 0, (LPARAM)result)) delete result;
		}).detach();
	}, 60 * 1000);
	// Уведомление у флага о том, что нашла проверка. Само по себе - только о новой версии, один раз на версию
	// (щелчок открывает её страницу); после "Проверить сейчас" в окне настроек - всегда, с любым ответом, чтобы
	// было видно, что нажатие что-то сделало (как у FluentClipper).
	auto notifyUpdate = [&](Update::State& state, bool manual, bool reminder = false) {
		if (Update::NewerKnown(state)) {
			if (!manual && !reminder && state.notified == state.latest) return;
			const auto title = StrUtils::Convert(std::vformat(LOC("FluentSwitcher {} is out"), std::make_format_args(state.latest)));
			// Щелчок - обновить (UpdateInstall.h); выпуск без нужного файла или его суммы - страница выпуска, как раньше.
			const bool installable = !(Update::Installed(folder) ? state.setup.url : state.zip.url).empty();
			const auto text = StrUtils::Convert(std::string(installable ? LOC("Click to update") : LOC("Click to open the download page")));
			const bool shown = installable
				? trayIcon.Notify(title, text, [] { PostGuiMessage(WM_UpdateStart, 0, 0); })
				: trayIcon.Notify(title, text, [page = state.page] { OpenAsUser(page); });
			LOG_ANY("update: {} about {} shown {}", reminder ? "reminder" : "note", LogPlain(state.latest), shown);
			if (shown)
				Update::Notified(state, Update::NowMs());
		}
		else if (manual) {
			const std::string version = FS_VERSION;
			const bool shown = trayIcon.Notify(L"FluentSwitcher " + std::wstring(version.begin(), version.end()),
				StrUtils::Convert(std::string(state.failed ? LOC("Could not reach GitHub") : LOC("You have the latest version"))),
				nullptr);
			LOG_ANY("update: note after the check (failed {}) shown {}", state.failed, shown);
		}
	};
	// Новая версия - строка "Обновить до …" в меню у часов и в подсказке значка, пока не обновились.
	auto showUpdateHint = [&](const Update::State& state) {
		if (!Update::NewerKnown(state)) return trayIcon.SetUpdate({}, nullptr);
		const bool installable = !(Update::Installed(folder) ? state.setup.url : state.zip.url).empty();
		trayIcon.SetUpdate(state.latest, installable ? std::function<void()>([] { PostGuiMessage(WM_UpdateStart, 0, 0); })
		                                             : std::function<void()>([page = state.page] { OpenAsUser(page); }));
	};
	showUpdateHint(Update::Load(folder));
	// Напоминание (Update::RemindDue): смотрим раз в 10 минут - и update.json мог обновить "Проверить сейчас" в окне
	// настроек. Только когда за компьютером: в последние 2 минуты была клавиатура или мышь, - иначе уведомление опять
	// уйдёт в Центр уведомлений без хозяина.
	long long nextRemind = 0;
	timer.CycleTimer([&] {
		const long long now = Update::NowMs();
		if (now < nextRemind || updates.installing) return;
		nextRemind = now + 10LL * 60 * 1000;
		auto state = Update::Load(folder);
		showUpdateHint(state);
		if (!conf_get_unsafe()->check_updates || !Update::RemindDue(state, now)) return;
		LASTINPUTINFO input{ sizeof(input) };
		if (GetLastInputInfo(&input) && GetTickCount() - input.dwTime > 2 * 60 * 1000) {
			nextRemind = now + 60 * 1000; // вернётся - напомним в ту же минуту
			return;
		}
		notifyUpdate(state, false, true);
		Update::Save(folder, state);
	}, 60 * 1000);

	timer.CustomHandler(
		[&](HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
			if (msg == WM_ShowWindow) {
				// 0 - окно настроек; 1 - "Напоминалка" SimpleSwitcher, её в FluentSwitcher нет.
				if (wParam == 0) {
					std::wstring exe;
					IFS_LOG(PathUtils::GetPath_exe_noLower(exe));
					AllowSetForegroundWindow(ASFW_ANY); // окну настроек можно выйти на передний план
					// Сам процесс, без оболочки Windows (ShellExecute): она подгружала в FluentSwitcher свои библиотеки, и
					// после первого окна настроек он оставался на 12 МБ больше (gutasiho, форум 08.10.2026).
					std::wstring line = L"\"" + exe + L"\" --settings";
					STARTUPINFOW si{ sizeof(si) };
					PROCESS_INFORMATION pi{};
					if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr,
					                   PathUtils::GetPath_folder_noLower2().c_str(), &si, &pi)) {
						CloseHandle(pi.hThread);
						CloseHandle(pi.hProcess);
					}
					else {
						LOG_WARN(L"can't start {} --settings: {}", exe, GetLastError());
					}
				}
				return 0;
			}

			if (msg == WM_UpdateResult) {
				std::unique_ptr<Update::Result> result(reinterpret_cast<Update::Result*>(lParam));
				updates.busy = false;
				if (!result->ok) {
					LOG_WARN("update check: {}", LogPlain(result->error));
					return 0;
				}
				LOG_ANY("update check: latest {}", LogPlain(result->latest));
				auto state = Update::Load(folder);
				Update::Apply(state, *result, false);
				notifyUpdate(state, false);
				Update::Save(folder, state);
				showUpdateHint(state);
				return 0;
			}

			if (msg == WM_UpdateStart) {
				// Обновить сейчас (щелчок по уведомлению, "Обновить" в окне настроек): в своём потоке заново спросить GitHub
				// API (не доверяя URL/SHA-256 из update.json, который может переписать обычный процесс при админ-движке),
				// затем скачать и поставить.
				if (updates.installing) return 0;
				const auto state = Update::Load(folder);
				if (!Update::NewerKnown(state)) return 0;
				updates.installing = true;
				const bool beta = conf_get_unsafe()->update_beta;
				LOG_ANY("update: installing {}, {}", LogPlain(state.latest), Update::Installed(folder) ? "the installer" : "the zip");
				trayIcon.Notify(StrUtils::Convert(std::vformat(LOC("Updating FluentSwitcher to {}"), std::make_format_args(state.latest))),
				                StrUtils::Convert(std::string(LOC("FluentSwitcher will restart by itself"))), nullptr);
				std::thread([hwnd = g_guiHandle.load(std::memory_order_acquire), folder, beta] {
					auto* result = new Update::Installing();
					const Update::Result fresh = Update::Check(beta);
					if (!fresh.ok) {
						result->error = "can't verify the release on GitHub: " + fresh.error;
					}
					else if (!Update::IsNewer(fresh.latest, FS_VERSION)) {
						result->error = "the GitHub release (" + fresh.latest + ") is not newer than " + std::string(FS_VERSION);
					}
					else {
						Update::State verified;
						verified.latest = fresh.latest;
						verified.page = fresh.page;
						verified.setup = fresh.setup;
						verified.zip = fresh.zip;
						*result = Update::Install(verified, folder, [] {
							std::vector<DWORD> pids;
							SettingsWindows::CloseAll(&pids);
							for (DWORD pid : pids) {
								if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid)) {
									WaitForSingleObject(h, 2000);
									CloseHandle(h);
								}
							}
						});
					}
					if (!hwnd || !PostMessageW(hwnd, WM_UpdateDone, 0, (LPARAM)result)) delete result;
				}).detach();
				return 0;
			}

			if (msg == WM_UpdateDone) {
				std::unique_ptr<Update::Installing> result(reinterpret_cast<Update::Installing*>(lParam));
				updates.installing = false;
				if (!result->ok) {
					// Не вышло: сказать и предложить страницу выпуска - там можно скачать самому.
					LOG_WARN("update: failed - {}", LogPlain(result->error));
					const auto state = Update::Load(folder);
					trayIcon.Notify(StrUtils::Convert(std::string(LOC("Could not update FluentSwitcher"))),
					                StrUtils::Convert(std::string(LOC("Click to open the download page"))),
					                [page = state.page.empty() ? std::wstring(Update::kReleasesPage) : state.page] { OpenAsUser(page); });
					return 0;
				}
				// Установщик закроет эту копию сам (--quit); новая портативная уже запущена - выйти.
				LOG_ANY("update: {}", result->quit ? "the new copy is running, quitting" : "the installer is running");
				if (result->quit) PostQuitMessage(0);
				return 0;
			}

			if (msg == WM_TwoCapsLearn) {
				// Слово вернули сразу после исправления ДВух ЗАглавных. Счёт - в настройках (переживает перезапуск);
				// на третий раз слово уходит в исключения.
				std::unique_ptr<std::wstring> word(reinterpret_cast<std::wstring*>(lParam));
				LOG_ANY(L"two caps: {} brought back", *word);
				countToList(conf_gui()->two_caps_undo, conf_gui()->two_caps_exceptions, "two_caps_exceptions", *word,
				            "\"{}\" will not be fixed any more",
				            "It is in the exceptions of TWo INitial CApitals: Settings, Typing");
				saveWord("two_caps_exceptions", *word);
				return 0;
			}

			if (msg == WM_AutoSwitchLearn) {
				// Слово вернули сразу после автопереключения. Как у ДВух ЗАглавных: на третий раз - в исключения
				// автопереключения; на второй - предупредить (вернули по ошибке - исправить снова в 10 с: не в счёт,
				// WorkerImplement::TakeHandFix).
				// "слово\tзапись\tзапись": переключено по записям "Переключать всегда" - слово ушло в исключения, и записи уходят
				// оттуда: одно слово - один список (WinnyS на форуме, 26.10.2026: слово было бы в обоих, и исключение - главнее).
				std::unique_ptr<std::wstring> message(reinterpret_cast<std::wstring*>(lParam));
				std::vector<std::wstring> parts;
				StrUtils::Split2(*message, parts, L"\t");
				const std::wstring word = parts[0];
				LOG_ANY(L"autoswitch: {} switched back", word);
				const bool learned = countToList(conf_gui()->autoswitch_undo, conf_gui()->autoswitch_exceptions,
				                                 "autoswitch_exceptions", word, "\"{}\" will not be switched any more",
				                                 "It is in the exceptions of the layout auto switch: Settings, Auto switch",
				                                 "Once more and \"{}\" will not be switched any more",
				                                 "You switched it back for the second time. By mistake? Fix it again within 10 seconds");
				std::vector<ListWord> changed{ { "autoswitch_exceptions", word } };
				if (learned) {
					auto& left = lastLearned["autoswitch_exceptions"].forced; // countToList только что завёл новую запись
					auto& marks = conf_gui()->learned["autoswitch_force"];
					for (size_t i = 1; i < parts.size(); i++) {
						const std::string entry = StrUtils::Convert(parts[i]);
						const bool marked = std::erase(marks, entry) != 0;
						if (!std::erase(conf_gui()->autoswitch_force, entry)) continue;
						left.push_back({ entry, marked });
						changed.push_back({ "autoswitch_force", parts[i] });
						LOG_ANY(L"autoswitch: {} left Always switch for the exceptions", parts[i]);
					}
				}
				saveWords(changed);
				return 0;
			}

			if (msg == WM_AutoSwitchLearnForce || msg == WM_AutoSwitchUnlearnForce) {
				// Слово исправили вручную ("Исправить последнее слово"), автопереключение его не тронуло: на третий раз - в
				// "Переключать всегда" (в нужном виде). (Maz на форуме, 07.10: "будет ли программа предлагать ... как
				// Пунто?") Исправили обратно сразу после - случайное нажатие: снять. Счёт меняется на каждое исправление:
				// в файл - не чаще раза в минуту (fixCountsChanged), сразу - только когда слово ушло в список; счёт "по разу"
				// при трёхстах словах в нём забывается - он не растёт без конца.
				std::unique_ptr<std::wstring> word(reinterpret_cast<std::wstring*>(lParam));
				auto& counts = conf_gui()->autoswitch_fix;
				if (msg == WM_AutoSwitchUnlearnForce) {
					const int undone = uncount(counts, conf_gui()->autoswitch_force, "autoswitch_force", *word);
					LOG_ANY(L"autoswitch: {} fixed back by hand, not counted", *word);
					if (undone == 2)
						saveWord("autoswitch_force", *word);
					else if (undone == 1)
						fixCountsChanged = true;
					return 0;
				}
				LOG_ANY(L"autoswitch: {} fixed by hand", *word);
				const bool learned = countToList(counts, conf_gui()->autoswitch_force, "autoswitch_force", *word,
				                                 "\"{}\" will always be switched",
				                                 "It is in \"Always switch\" of the layout auto switch: Settings, Auto switch");
				if (learned)
					saveWord("autoswitch_force", *word);
				else
					fixCountsChanged = true;
				return 0;
			}

			if (msg == WM_JournalLine) {
				std::unique_ptr<std::string> line(reinterpret_cast<std::string*>(lParam));
				WriteJournalLine(*line);
				return 0;
			}

			if (msg == WM_LastWordStatus) {
				std::unique_ptr<LastWordStatus> st(reinterpret_cast<LastWordStatus*>(lParam));
				trayIcon.SetLastWord(*st);
				return 0;
			}

			if (msg == WM_AddToNeverSwitch || msg == WM_AddToAlwaysSwitch) {
				std::unique_ptr<std::wstring> payload(reinterpret_cast<std::wstring*>(lParam));
				std::vector<std::wstring> parts;
				StrUtils::Split2(*payload, parts, L"\t");
				if (parts.empty() || parts[0].empty()) return 0;
				const bool always = (msg == WM_AddToAlwaysSwitch);
				const char* targetName = always ? "autoswitch_force" : "autoswitch_exceptions";
				const char* otherName = always ? "autoswitch_exceptions" : "autoswitch_force";
				auto& targetList = always ? conf_gui()->autoswitch_force : conf_gui()->autoswitch_exceptions;
				auto& otherList = always ? conf_gui()->autoswitch_exceptions : conf_gui()->autoswitch_force;
				const std::wstring& word = parts[0];
				const std::string utf8 = StrUtils::Convert(word);

				auto hasAnyForm = [&](const std::vector<std::string>& list, bool checkAllForms) {
					for (const auto& entry : list) {
						const std::wstring low = AutoSwitch::Lower(StrUtils::Convert(entry));
						if (low == AutoSwitch::Lower(word)) return true;
						if (checkAllForms) {
							for (size_t i = 1; i < parts.size(); ++i)
								if (low == AutoSwitch::Lower(parts[i])) return true;
						}
					}
					return false;
				};
				if (hasAnyForm(targetList, !always)) {
					trayIcon.Notify(
						StrUtils::Convert(std::vformat(
							LOC(always ? "\"{}\" is already in \"Always switch\"" : "\"{}\" is already in \"Never switch\""),
							std::make_format_args(utf8))),
						StrUtils::Convert(std::string(LOC(
							always ? "It is in \"Always switch\" of the layout auto switch: Settings, Auto switch"
							       : "It is in the exceptions of the layout auto switch: Settings, Auto switch"))),
						[] { show_main_wind(); });
					return 0;
				}

				targetList.push_back(utf8);
				std::erase(conf_gui()->learned[targetName], utf8);
				for (const auto& f : parts) {
					const std::string fu = StrUtils::Convert(AutoSwitch::Lower(AutoSwitch::Letters(f).core));
					if (!fu.empty()) {
						conf_gui()->autoswitch_undo.erase(fu);
						conf_gui()->autoswitch_fix.erase(fu);
					}
				}
				std::vector<ListWord> changed{ { targetName, word } };
				// Одно слово - один список: убрать конфликтующие записи из противоположного списка.
				std::vector<std::string> dropOther;
				for (const auto& o : otherList) {
					const std::wstring ow = StrUtils::Convert(o);
					bool conflict = false;
					for (const auto& form : parts) {
						if (always ? AutoSwitch::Covers(ow, word, form) : AutoSwitch::Covers(word, ow, form)) {
							conflict = true;
							break;
						}
					}
					if (!conflict && AutoSwitch::Lower(ow) == AutoSwitch::Lower(word)) conflict = true;
					if (conflict) dropOther.push_back(o);
				}
				for (const auto& o : dropOther) {
					std::erase(otherList, o);
					std::erase(conf_gui()->learned[otherName], o);
					changed.push_back({ otherName, StrUtils::Convert(o) });
					LOG_ANY("autoswitch: {} removed from {} by hotkey", o, otherName);
				}
				saveWords(changed);
				trayIcon.Notify(
					StrUtils::Convert(std::vformat(
						LOC(always ? "\"{}\" added to \"Always switch\"" : "\"{}\" added to \"Never switch\""),
						std::make_format_args(utf8))),
					StrUtils::Convert(std::string(LOC(
						always ? "It is in \"Always switch\" of the layout auto switch: Settings, Auto switch"
						       : "It is in the exceptions of the layout auto switch: Settings, Auto switch"))),
					[] { show_main_wind(); });
				return 0;
			}

			if (msg == WM_AutoSwitchUnlearn) {
				// Отмену тут же исправили обратно ("Shift дважды" по привычке после автопереключения, потом ещё раз): переключение
				// было верным - отмена не в счёт.
				std::unique_ptr<std::wstring> word(reinterpret_cast<std::wstring*>(lParam));
				const Learned last = lastLearned["autoswitch_exceptions"]; // uncount его сотрёт
				const int undone = uncount(conf_gui()->autoswitch_undo, conf_gui()->autoswitch_exceptions, "autoswitch_exceptions",
				                           *word);
				if (!undone) return 0;
				LOG_ANY(L"autoswitch: {} fixed again after switching back, not counted", *word);
				std::vector<ListWord> changed{ { "autoswitch_exceptions", *word } };
				// Слово вышло из исключений (третий возврат взяли назад; uncount - 2 только для last.word) - записи
				// "Переключать всегда", ушедшие с ним, - обратно, с отметкой "выучено", если была.
				if (undone == 2) {
					auto& list = conf_gui()->autoswitch_force;
					auto& marks = conf_gui()->learned["autoswitch_force"];
					for (const auto& [entry, marked] : last.forced) {
						if (std::ranges::find(list, entry) == list.end()) list.push_back(entry);
						if (marked && std::ranges::find(marks, entry) == marks.end()) marks.push_back(entry);
						changed.push_back({ "autoswitch_force", StrUtils::Convert(entry) });
						LOG_ANY("autoswitch: {} is back in Always switch", entry);
					}
				}
				saveWords(changed);
				return 0;
			}

			if (msg == WM_TextFixed) {
				layoutSound.OnFix();
				return 0;
			}

			if (msg == WM_ForegroundChanged) {
				mouseFlag.OnWindow();
				return 0;
			}

			constexpr UINT_PTR kCapsOffTimer = 100;
			if (msg == WM_TIMER && wParam == kCapsOffTimer) {
				KillTimer(hwnd, kCapsOffTimer);
				SettingsIpc::CapsLockOffNow(true);
				capsChanged(false);
				return 0;
			}

			if (msg == WM_CapsLockNotif) {
				if (wParam == 1) {
					SetTimer(hwnd, kCapsOffTimer, 200, nullptr);
					return 0;
				}
				capsChanged(true);
				return 0;
			}

			if (msg == WM_ToggleAutoswitch) {
				// Автопереключение вкл./выкл. (форум, 09.10.2026, AlexPORTrb): движку - сразу, в файл - только это поле (как
				// выученные слова - saveMerged). Сочетанием (wParam) - уведомлением у значка, его не видно иначе; из меню у
				// значка - галочка видна и так.
				const bool on = !conf_gui()->autoswitch;
				conf_gui()->autoswitch = on;
				cfg_details::ApplyGuiConfig();
				saveMerged([on](ProgramConfig& disk) { disk.autoswitch = on; }, true);
				LOG_ANY("autoswitch: turned {} {}", on ? "on" : "off", wParam ? "with the hotkey" : "from the menu");
				if (wParam)
					trayIcon.Notify(L"FluentSwitcher", StrUtils::Convert(std::string(LOC(on ? "Auto switch is on" : "Auto switch is off"))),
					                [] { show_main_wind(); });
				return 0;
			}

			if (msg == WM_EnabledChanged) {
				// Включили или выключили сами: в файл только это поле - после перезапуска так же (форум, gutasiho, 10.10.2026).
				const bool on = g_enabled.IsEnabled();
				conf_gui()->enabled = on;
				saveMerged([on](ProgramConfig& disk) { disk.enabled = on; }, true);
				if (on) SettingsIpc::CapsLockOffNow();
				LOG_ANY("enabled {}: kept for the next start", on);
				return 0;
			}

			if (msg == WM_UpdateChecked) {
				auto state = Update::Load(folder);
				notifyUpdate(state, true);
				Update::Save(folder, state);
				showUpdateHint(state);
				// "Проверить сейчас" - и правила: свой файл мог появиться или пропасть, скачанные - забрать заново.
				if (!rules.busy) {
					loadRules();
					if (rules.downloaded && RulesFile::Current() != RulesFile::Source::Local) refreshRules();
				}
				return 0;
			}

			if (msg == WM_RulesResult) {
				std::unique_ptr<RulesFile::Refreshed> result(reinterpret_cast<RulesFile::Refreshed*>(lParam));
				rules.busy = false;
				if (!result->ok) {
					LOG_WARN("rules: {}", LogPlain(result->error));
					return 0;
				}
				const bool applied = RulesFile::ApplyRefreshed(*result, folder, conf_get_unsafe()->update_rules);
				if (applied) SettingsIpc::RebuildKeyHoldTablesFromGui();
				LOG_ANY("rules: got {} from GitHub{}, {} left out", LogPlain(result->version),
				        applied ? ", taken" : ", not changed", result->skipped);
				return 0;
			}

			if (msg == WM_LayNotif) {
				// Раскладку добавили в Windows, пока мы работаем.
				if (wParam && !conf_gui()->layouts_info.HasLayout((HKL)wParam)) {
					SyncLayouts();
					SettingsIpc::RebuildKeyHoldTablesFromGui();
				}
				trayIcon.Update((HKL)wParam);
				caretFlag.OnLayout((HKL)wParam);
				mouseFlag.OnLayout((HKL)wParam, FlagShowReason::Layout, wParam == 0);
				if (wParam)
					layoutSound.OnLayout((HKL)wParam, lParam != 0, conf_get_unsafe()->IsSkipProgramTop());
				else
					layoutSound.Reset(); // настройки перечитаны или FluentSwitcher включили / выключили
				return 0;
			}

			return 1;
		});

	MSG msg;
	while (GetMessage(&msg, NULL, 0, 0) > 0) {
		::TranslateMessage(&msg);
		::DispatchMessage(&msg);
	}
	g_guiHandle.store(nullptr, std::memory_order_release);
	if (onExit) onExit(); // остановить хуки CoreWorker до разрушения локальных объектов StartGui()
	if (fixCountsChanged) saveMerged([](ProgramConfig&) {}, true); // выход: счёт за последнюю минуту не терять
}
