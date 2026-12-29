#pragma once

#include "globals.h"
#include "CMainWorker.h"
#include "WorkerImplement.h"
#include "utils/WinTray.h"
#include "IconManager.h"

#include "SettingsWindows.h"

class TrayIcon {
	HKL curlay = 0;
	uint64_t last_lay_cnt = 0;
	WinTray tray;
	HICON app_icon = 0;

	// Щелчки по флагу (tray_click, tray_double_click в настройках).
	enum class Click { Nothing, Menu, NextLayout, Toggle, Settings };
	static Click ClickOf(const std::string& s) {
		if (s == "menu") return Click::Menu;
		if (s == "next_layout") return Click::NextLayout;
		if (s == "toggle") return Click::Toggle;
		if (s == "settings") return Click::Settings;
		return Click::Nothing;
	}
	// Сразу при щелчке, пока он даёт право выводить окна вперёд: меню - на наше окно; раскладка - назад в окно,
	// где печатали (щелчок сделал активной панель задач), чтобы и переключить там, и сразу печатать дальше.
	void PrepareClick(Click c) {
		if (c == Click::Menu) SetForegroundWindow(tray.GetHandler());
		if (c == Click::NextLayout && m_lastApp && IsWindow(m_lastApp)) SetForegroundWindow(m_lastApp);
	}
	void RunClick(Click c, const char* how) {
		LOG_ANY("tray: {} -> action {}", how, (int)c);
		switch (c) {
		case Click::Menu: tray.ShowMenu(); break;
		case Click::NextLayout: Worker()->PostMsg([](auto w) { w->SwitchToNextLayout(); }, 50); break; // окно успело выйти вперёд
		case Click::Toggle: try_toggle_enable(); break;
		case Click::Settings: show_main_wind(); break;
		default: break;
		}
	}

	// Последнее окно, в котором работали: не панель задач и не её всплывающие окна.
	inline static TrayIcon* s_inst = nullptr;
	HWINEVENTHOOK m_fgHook = nullptr;
	HWND m_lastApp = nullptr;
	static bool IsShellWindow(HWND w) {
		wchar_t cls[64] = {};
		GetClassNameW(w, cls, 64);
		for (const wchar_t* name : { L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"NotifyIconOverflowWindow",
			L"TopLevelWindowForOverflowXamlIsland", L"XamlExplorerHostIslandWindow", L"Windows.UI.Core.CoreWindow" }) {
			if (wcscmp(cls, name) == 0) return true;
		}
		return false;
	}
	static void CALLBACK OnForeground(HWINEVENTHOOK, DWORD, HWND w, LONG idObject, LONG, DWORD, DWORD) {
		if (s_inst && w && idObject == OBJID_WINDOW && !IsShellWindow(w)) s_inst->m_lastApp = w;
	}
	Vec_i2 GetSize() {

#ifdef SS_WIN_7_COMPAT
		return { 16,16 };
#else
		HWND trayWnd = FindWindowW(L"Shell_TrayWnd", nullptr);
		UINT dpi = trayWnd ? GetDpiForWindow(trayWnd) : 0;
		if (!dpi) dpi = GetDpiForSystem();
		// Получаем ширину и высоту малой иконки (для трея) с учетом текущего DPI панели задач
		int iconWidth = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
		int iconHeight = GetSystemMetricsForDpi(SM_CYSMICON, dpi);
		return { iconWidth, iconHeight };
#endif

	}
	Vec_i2 m_lastSize{ 0, 0 };
public:
	void OnDisplayChange() {
		const Vec_i2 sz = GetSize();
		if (sz.x != m_lastSize.x || sz.y != m_lastSize.y) {
			m_lastSize = sz;
			Update();
		}
	}
	WinTray& TrayHandler() {
		return tray;
	}
	TrayIcon() {
		app_icon = LoadIcon(GetModuleHandle(0), MAKEINTRESOURCE(101));
		Update();
		s_inst = this;
		if (HWND fg = GetForegroundWindow(); fg && !IsShellWindow(fg)) m_lastApp = fg;
		m_fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnForeground, 0, 0,
			WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
		// Назначены оба щелчка - одиночный ждёт, не будет ли второго (время двойного щелчка из настроек Windows).
		// Фокус на m_lastApp переводим только когда одиночный щелчок действительно сработал (не до ожидания двойного).
		tray.OnLeftClick([this]() {
			const Click single = ClickOf(conf_get_unsafe()->tray_click);
			if (single == Click::Nothing) return;
			if (ClickOf(conf_get_unsafe()->tray_double_click) != Click::Nothing)
				tray.StartTimer(GetDoubleClickTime(), [this, single] {
					PrepareClick(single);
					RunClick(single, "click (no double one came)");
				});
			else {
				PrepareClick(single);
				RunClick(single, "click");
			}
		});
		tray.OnDouble([this]() {
			tray.StopTimer();
			const Click twice = ClickOf(conf_get_unsafe()->tray_double_click);
			PrepareClick(twice);
			RunClick(twice, "double click");
		});
		tray.OnCreateMenu([this]() {
			std::vector<WinTray::TrayItem> res;
			// Тема меню - выбранная в настройках ("Тема": светлая, тёмная), "как в Windows" - как у панели задач.
			const auto& uiTheme = conf_get_unsafe()->ui_theme;
			FluentMenu::theme = uiTheme == "Light" ? FluentMenu::Theme::Light
				: uiTheme == "Dark" ? FluentMenu::Theme::Dark : FluentMenu::Theme::Taskbar;

			// "Напоминалки" SimpleSwitcher в FluentSwitcher нет. Раскладок в меню нет (их настройку SimpleSwitcher,
			// ShowLangsInTrayMenu, убрали в 1.5.16): пока меню открыто, активно оно само,
			// и выбранная раскладка доставалась не тому окну - пункты ничего не делали.

			// menu
			// Вышла новая версия - первой строкой "Обновить до …", пока не обновились (уведомление о ней легко смахнуть).
			if (!m_newer.empty() && m_updateAction) {
				res.push_back({ .name = std::vformat(LOC("Update to {}"), std::make_format_args(m_newer)),
				                .callback = m_updateAction, .icon = 0xE896 }); // стрелка вниз - загрузка
				res.push_back({ .is_separator = true });
			}
			// Серая строка "Последнее слово: причина" при включенном автопереключении (План 10).
			if (conf_get_unsafe()->autoswitch && !m_lastWord.typed.empty()) {
				res.push_back({ .name = FormatLastWord(m_lastWord, conf_get_unsafe()->gui_lang), .is_disabled = true });
				res.push_back({ .is_separator = true });
			}
			// Значки - знаки шрифта Segoe Fluent Icons: шестерёнка, клавиатура, выход.
			res.push_back({ .name = LOC("Settings"), .callback = []() { show_main_wind(); }, .icon = 0xE713 });
			res.push_back({ .name = LOC("Enabled"), .callback = []() { try_toggle_enable(); }, .is_checkbox = true,
			                .edit_val = g_enabled.IsEnabled(), .icon = 0xE765, .state = []() { return g_enabled.IsEnabled(); } });
			// Автопереключение (форум, 09.10.2026, AlexPORTrb: "и в контекстное меню значка в трее"): значок - две стрелки.
			res.push_back({ .name = LOC("Auto switch"), .callback = []() {
				if (HWND h = g_guiHandle.load(std::memory_order_acquire)) SendMessageW(h, WM_ToggleAutoswitch, 0, 0);
			},
			                .is_checkbox = true, .edit_val = conf_get_unsafe()->autoswitch, .icon = 0xE8AB,
			                .state = []() { return conf_get_unsafe()->autoswitch; } });
			res.push_back({ .is_separator = true });
			// Выход - и открытые окна настроек этого exe: без движка им нечего настраивать (форум, Maz, 08.11.2026).
			res.push_back({ .name = LOC("Exit"), .callback = []() {
				SettingsWindows::CloseAll();
				PostQuitMessage(0);
			}, .icon = 0xF3B1 });
			return res;
			});
	}
	~TrayIcon() {
		if (m_fgHook) UnhookWinEvent(m_fgHook);
		s_inst = nullptr;
	}
	// Значок в трее скрыт (tray_icon; до 07.10.2026 - flagsSet "Nothing", Settings.h, NormalizeFlags).
	static bool Hidden() {
		auto cfg = conf_get_unsafe();
		return !cfg->tray_icon || cfg->flagsSet == ProgramConfig::showFlags_Nothing;
	}
	// Уведомление у значка, щелчок по нему - onClick. Значок скрыт - уведомления нет.
	bool Notify(const std::wstring& title, const std::wstring& text, std::function<void()> onClick) {
		if (Hidden())
			return false;
		tray.OnBalloonClick(std::move(onClick));
		return tray.ShowBalloon(title, text);
	}
	// Прошлый значок Windows не приняла (Проводник был занят) - ещё раз; раз в 2 с (gui2/main.cpp).
	void Retry() {
		if (!Hidden()) tray.RetryIcon();
	}
	// Новая версия, о которой знает update.json (пусто - нет): строка в меню и подсказка у значка; action - что
	// делает строка меню (обновить или открыть страницу выпуска, gui2/main.cpp).
	void SetUpdate(const std::string& newer, std::function<void()> action) {
		m_newer = newer;
		m_updateAction = std::move(action);
		std::wstring tip = L"FluentSwitcher ";
		for (const char* p = details::SW_VERSION; *p; ++p) tip += (wchar_t)*p;
		if (!newer.empty())
			tip += L"\n" + StrUtils::Convert(std::vformat(LOC("Version {} is out"), std::make_format_args(m_newer)));
		tray.SetTip(tip);
	}
	void SetLastWord(const LastWordStatus& status) {
		m_lastWord = status;
	}
private:
	static std::string TranslateReason(const std::string& reason, const std::string& lang) {
		struct Entry { const char* raw; const char* ru; const char* uk; const char* en; };
		static constexpr Entry kTable[] = {
			{ "a word as typed", "слово в своей раскладке", "слово у своїй розкладці", "word as typed" },
			{ "not a word in the other layout", "нет слова в другой раскладке", "немає слова в іншій розкладці", "not a word in other layout" },
			{ "looks like a typo", "похоже на опечатку", "схоже на одруківку", "looks like a typo" },
			{ "shifted space typo", "сдвинутый пробел", "зсунутий пробіл", "shifted space typo" },
			{ "exception", "в «Не переключать»", "у «Не перемикати»", "in Never switch" },
			{ "rule exception", "встроенное исключение", "вбудований виняток", "built-in exception" },
			{ "too short", "слишком короткое", "занадто коротке", "too short" },
			{ "too long", "слишком длинное", "занадто довге", "too long" },
			{ "a short word alone", "короткое слово без контекста", "коротке слово без контексту", "short word alone" },
			{ "a frequent short word as typed", "частое слово в своей раскладке", "часте слово у своїй розкладці", "frequent short word" },
			{ "a short word with a sign after it", "короткое слово со знаком", "коротке слово зі знаком", "short word with sign" },
			{ "digits", "содержит цифры", "містить цифри", "contains digits" },
			{ "not letters", "не буквы", "не літери", "not letters" },
			{ "mixed letters", "смешанный алфавит", "змішаний алфавіт", "mixed scripts" },
			{ "abbreviation", "аббревиатура", "абревіатура", "abbreviation" },
			{ "no vowels (an abbreviation)", "нет гласных (аббревиатура)", "немає голосних (абревіатура)", "no vowels (abbreviation)" },
			{ "repeated letters", "повтор букв", "повтор літер", "repeated letters" },
			{ "technical prefix", "технический префикс", "технічний префікс", "technical prefix" },
			{ "not one word in the other layout", "не одно слово там", "не одне слово там", "not one word there" },
			{ "a letter turns into a sign at the start", "буква станет знаком в начале", "літера стане знаком на початку", "letter becomes sign at start" },
			{ "a letter turns into a sign at the end", "буква станет знаком в конце", "літера стане знаком у кінці", "letter becomes sign at end" },
			{ "a letter is a sign after a rare word there", "редкое слово перед знаком", "рідкісне слово перед знаком", "rare word before sign" },
			{ "an abbreviation of its own language before a hyphen", "своя аббревиатура до дефиса", "своя абревіатура до дефіса", "own abbreviation before hyphen" },
			{ "no dictionary of the typed language", "нет словаря текущей раскладки", "немає словника поточної розкладки", "no dictionary for typed layout" },
			{ "no dictionary of the other layout", "нет словаря другой раскладки", "немає словника іншої розкладки", "no dictionary for other layout" },
			{ "same in the other layout", "совпадает в другой раскладке", "збігається в іншій розкладці", "same in other layout" },
			{ "nothing to switch to", "нет подходящей раскладки", "немає підхожої розкладки", "nothing to switch to" },
			{ "Backspace past the word or in what was switched in it", "было стирание Backspace", "було стирання Backspace", "erased with Backspace" },
			{ "fixed or switched back by hand in this word", "исправлено вручную", "виправлено вручну", "fixed by hand" },
			{ "the layout was switched in this word", "раскладка менялась в слове", "розкладка змінювалась у слові", "layout switched mid-word" },
			{ "typed again after the layout was switched back by hand", "пауза после ручного отката", "пауза після ручного відкату", "paused after manual undo" },
			{ "after a backslash: a template, a path or a command", "после «\\» (путь/шаблон)", "після «\\» (шлях/шаблон)", "after backslash" },
			{ "a key that is not one letter", "небуквенная клавиша", "нелітерна клавіша", "non-letter key" },
		};
		const bool isRu = lang == "Russian";
		const bool isUk = lang == "Ukrainian";
		for (const auto& e : kTable) {
			if (reason == e.raw) return isRu ? e.ru : isUk ? e.uk : e.en;
		}
		return reason;
	}
	static std::wstring Ellipsize(std::wstring s, size_t maxLen = 18) {
		if (s.size() > maxLen) {
			s.resize(maxLen - 1);
			s += L'\u2026';
		}
		return s;
	}
	static std::string FormatLastWord(const LastWordStatus& st, const std::string& lang) {
		const bool isRu = lang == "Russian";
		const bool isUk = lang == "Ukrainian";
		const std::string prefix = isRu ? "Последнее: " : isUk ? "Останнє: " : "Last: ";
		const std::string typed = StrUtils::Convert(Ellipsize(st.typed));
		if (st.switched && !st.there.empty()) {
			const std::string there = StrUtils::Convert(Ellipsize(st.there));
			return isRu || isUk ? (prefix + "«" + typed + "» -> «" + there + "»")
			                    : (prefix + "\"" + typed + "\" -> \"" + there + "\"");
		}
		const std::string why = TranslateReason(st.reason, lang);
		if (why.empty()) {
			return isRu || isUk ? (prefix + "«" + typed + "»") : (prefix + "\"" + typed + "\"");
		}
		return isRu || isUk ? (prefix + "«" + typed + "» – " + why)
		                    : (prefix + "\"" + typed + "\" – " + why);
	}
	std::string m_newer;
	std::function<void()> m_updateAction;
	LastWordStatus m_lastWord;
public:
	void Update(HKL lay = 0) {

		if (lay != 0) {
			curlay = lay;
		}
		if (Hidden()) {
			tray.DeleteIcon();
			return;
		}
		if (curlay == 0) {
			curlay = Utils::GetFocusedWndInfo().lay;
		}

		auto id  = Utils::GetNameForHKL_simple(curlay);
		LOG_ANY(L"mainguid new layout: {}, name={}", (void*)lay, LogPlain(id));

		if (!id.empty()) {
			auto icon = IconMgr::Inst().GetIcon(id.c_str(), GetSize(), !g_enabled.IsEnabled(), curlay);
			if (icon->IsOk()) {
				tray.SetIcon(icon->hicon);
				return;
			}
		}

		// fallback
		tray.SetIcon(app_icon);
	}
};
