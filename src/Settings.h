#pragma once

#include "ConfigData.h"
#include "ConfigData_hk.h"
#include "RemoteDesktop.h"
#include "CanElevate.h"
#include "shared/ConfigKeys.h"
#include "shared/PathNorm.h"

class ProgramConfig {
	struct CHotKeySet {
		HotKeyType hkId = hk_NULL;
		CHotKeyList keys;
	};
public:
	static auto GetPath_Conf() { return PathUtils::GetPath_folder_noLower2() / L"FluentSwitcher.json"; }

    ProgramConfig() {

		auto add = [&](HotKeyType type, bool usedef = false) {
			hotkeysList.emplace_back(type);
			if (usedef)
				hotkeysList.back().keys.key() = *(GetHk_Defaults(type).begin());
			};

		add(hk_RevertLastWord,true);
		add(hk_RevertSeveralWords,true);
		add(hk_RevertAllRecentText,true);
		add(hk_RevertSelelected,true);
		add(hk_CycleSwitchLayout);
		add(hk_EmulateCapsLock);
		add(hk_toUpperSelected);
		add(hk_InvertCaseSelected);
		add(hk_ToggleEnabled,true);
		// Без сочетания (до 1.5.16 - Win + Shift при отпускании, от SimpleSwitcher): клавиша Copilot - это Win + Shift + F23, и
		// если F23 забирает другая программа, открывались настройки (форум, Ludens, 23.10.2026). Окно - из меню у часов.
		add(hk_ShowMainWindow);
		add(hk_RevertLine);
		add(hk_ToggleAutoswitch);
		add(hk_TranslitSelected);
		add(hk_AddToNeverSwitch);
		add(hk_AddToAlwaysSwitch);
    }

    std::set <std::wstring> disableInPrograms;
    // Консольные программы, где автопереключение всё же работает (ConsolePrograms.h): имя exe или путь.
    std::set <std::wstring> autoswitch_console;
    // Программы без автопереключения (08.10.2026): всё остальное там работает - исправление сочетанием, флаг у курсора,
    // ДВе ЗАглавные кириллицей (редакторы кода, программы с командами: латинские ILogger и i там - имена, их не трогаем,
    // WorkerImplement IsCodeEditor). Имя exe или путь.
    std::set <std::wstring> autoswitch_off;

    void NormalizePaths() {
        for (auto* list : { &disableInPrograms, &autoswitch_console, &autoswitch_off }) {
            std::set <std::wstring> res;
            for (const auto& it : *list) {
                auto cur = it;
                // Пробелы по краям (" code.exe" из "far.exe, code.exe", набранного руками в файл) - не часть имени, и
                // кавычки вокруг пути ("Копировать как путь" в Проводнике: "C:\Program Files\Far Manager\Far.exe").
                const size_t b = cur.find_first_not_of(L" \t\r\n"), e = cur.find_last_not_of(L" \t\r\n");
                if (b == std::wstring::npos) continue;
                cur = cur.substr(b, e - b + 1);
                if (cur.size() >= 2 && (cur.front() == L'"' || cur.front() == L'\'') && cur.back() == cur.front())
                    cur = cur.substr(1, cur.size() - 2);
                if (cur.empty()) continue;
                StrUtils::ToLower(cur);
                PathUtils::NormalizeDelims(cur);
                // Имя без расширения, вписанное в файл руками ("cmd"), - с ".exe", как добавляет окно настроек (wordlist.cpp).
                if (cur.find_first_of(L"\\.") == std::wstring::npos) cur += L".exe";
                res.insert(std::move(cur)); // todo cast
            }
            *list = std::move(res);
        }
    }
    // Старые значения значка в трее и флага у курсора (до 07.10.2026): "Nothing" - значок скрыт (флаг у курсора теперь
    // этим не прячется, у него своё "не показывать" - caret_flag); убранные наборы - глянцевые флаги ("Glossy", до них
    // "Fluent", "Round", "Square") и буквы в рамке - флаги Flagpack и буквы. hadCaretSet - в файле есть caret_flag_set;
    // нет - флаг у курсора, как было, того же вида, что значок.
    void NormalizeFlags(bool hadCaretSet) {
        auto renamed = [](const string& set) -> string {
            if (set == "LettersFramed") return "Letters";
            if (set == "Glossy" || set == "Fluent" || set == "Round" || set == "Square" || set.empty()) return flags_Default;
            return set;
        };
        if (flagsSet == showFlags_Nothing) {
            tray_icon = false;
            flagsSet = flags_Default;
        }
        flagsSet = renamed(flagsSet);
        if (!hadCaretSet) caret_flag_set = flagsSet;
        caret_flag_set = renamed(caret_flag_set);
        if (caret_flag_set == showFlags_AppIcon || caret_flag_set == showFlags_Nothing) caret_flag_set = flags_Default;
        if (!mouse_flag_set.empty()) mouse_flag_set = renamed(mouse_flag_set); // пусто - как у текстового курсора
        if (mouse_flag_set == showFlags_AppIcon || mouse_flag_set == showFlags_Nothing) mouse_flag_set = flags_Default;
    }
    // Впереди - окно самого FluentSwitcher (настройки и окна их списков - тот же FluentSwitcher.exe, --settings): слова там
    // набирают как есть - "ghbdtn" в "Не переключать", "ДВе" в исключения ДВух ЗАглавных, - их не переключают и не
    // исправляют (Дмитрий, 26.10.2026: набирал в окне списка - переключилось). Кроме поля, где набирают обычный текст, -
    // поиска по настройкам: окно ставит ему свойство "FluentSwitcher.AutoSwitch" (settings/src/textfield.h,
    // AllowAutoSwitch), там - как везде.
    static bool OwnWindowTop() {
        const auto info = Utils::GetFocusedWndInfo();
        if (info.hwnd_top && GetPropW(info.hwnd_top, L"FluentSwitcher.AutoSwitch")) return false;
        const DWORD pid = info.pid_top;
        if (pid == GetCurrentProcessId()) return true;
        static const std::wstring self = [] {
            std::wstring path, name;
            Utils::GetProcLowerNameByPid(GetCurrentProcessId(), path, name);
            return path;
        }();
        std::wstring path, name;
        return !self.empty() && Utils::GetProcLowerNameByPid(pid, path, name) == SW_ERR_SUCCESS && path == self;
    }
    // Программа впереди - из autoswitch_off или сам FluentSwitcher (OwnWindowTop): автопереключения там нет
    // (WorkerImplement: AutoSwitchLastWord, AutoSwitchEarly; IsCodeEditor - без записи в журнал: то же слово его уже
    // записало).
    bool IsAutoSwitchOffTop(bool log = true) const {
        if (OwnWindowTop()) {
            if (log) LOG_ANY(L"No automatic switch in FluentSwitcher's own windows");
            return true;
        }
        if (autoswitch_off.empty()) return false;
        std::wstring path, name;
        if (Utils::GetProcLowerNameByPid(Utils::GetFocusedWndInfo().pid_top, path, name) != SW_ERR_SUCCESS || name.empty())
            return false;
        if (!autoswitch_off.contains(name) && !autoswitch_off.contains(path)) return false;
        if (log) LOG_ANY(L"No automatic switch in {}: autoswitch_off", LogPlain(name));
        return true;
    }
    // Программа впереди - из disableInPrograms или окно удалённого рабочего стола, виртуальной машины (RemoteDesktop.h),
    // если там не работаем (work_in_remote_manual для ручных сочетаний, work_in_remote_autoswitch для автопереключения).
    bool WorkInRemoteAny() const { return work_in_remote_manual || work_in_remote_autoswitch; }

    bool IsSkipProgramTop(bool forAutoswitch = false) const {

        const auto& col = disableInPrograms;

        auto info = Utils::GetFocusedWndInfo();

        std::wstring path;
        std::wstring name;
        IFS_LOG(Utils::GetProcLowerNameByPid(info.pid_top, path, name));
        if (name.empty()) {
            LOG_ANY(L"can't find name. pid={}", info.pid_top);
            return false;
        }

        const bool remoteAllowed = forAutoswitch ? work_in_remote_autoswitch : work_in_remote_manual;
        if (!remoteAllowed && RemoteDesktop::IsClient(name)) {
            LOG_ANY(L"Skip process {}: a remote desktop or a virtual machine ({} off)", LogPlain(name),
                    forAutoswitch ? L"work_in_remote_autoswitch" : L"work_in_remote_manual");
            return true;
        }

        if (col.contains(name)) {
            LOG_ANY(L"Skip process by name {} because of disableInProcess", LogPlain(name));
            return true;
        }

        if (col.contains(path)) {
            LOG_ANY(L"Skip process by path {} because of disableInProcess", path);
            return true;
        }

        return false;
    }

    string config_version;

    bool fixRAlt = false;
    HKL fixRAlt_lay_ = (HKL)0x4090409;
    bool isMonitorAdmin = false;
    // "Работать в приложениях от имени администратора" - если своя учётная запись может получить эти права
    // (CanElevate.h); под обычной - как выключено: без запроса пароля администратора при каждом запуске.
    bool MonitorAdmin() const { return isMonitorAdmin && (Utils::IsSelfElevated() || CanElevateSelf()); }
    bool force_DbgMode              = false;
    bool disableAccessebility    = false;
	bool ShowRunProgramsInTrayMenu = false;
    static constexpr UStr showFlags_OriginalFlags = "Original Flags";
    static constexpr UStr showFlags_AppIcon = "Application Icon";
    static constexpr UStr showFlags_Nothing = "Nothing";
    static constexpr UStr flags_Default = "Flagpack";
    // Значок в трее: показывать ли (tray_icon) и какой (flagsSet) - набор флагов (папка в flags рядом с программой,
    // "Flagpack"), буквы ("Letters") или значок приложения ("Application Icon"). Флаг у текстового курсора - свой набор
    // (caret_flag_set: папка или "Letters"). До 07.10.2026 флаг у курсора брал набор значка, а значок прятали
    // flagsSet = "Nothing" - так прятался и флаг у курсора; старые значения переводит NormalizeFlags.
    string flagsSet = flags_Default;
    bool tray_icon = true;
    string caret_flag_set = flags_Default;
    bool AlternativeLayoutChange = false;
	uint32_t quick_press_ms = 280;
    CHotKey win_hotkey_cycle_lang { VK_LMENU, VK_SHIFT };
	// Тема окна настроек: "" - как в Windows, "Light", "Dark".
	string ui_theme = "";
	// Окно настроек: записывать левые и правые Ctrl, Shift, Alt, Win по отдельности.
	bool record_sides = false;
	// Раз в день спрашивать у GitHub номер последней версии (Update.h).
	bool check_updates = true;
	// Раз в день забирать с GitHub файл правил автопереключения - списки сокращений, зон, расширений (RulesFile.h).
	bool update_rules = true;
	// "Обновляться до бета-версий": проверка предлагает и беты (предварительные выпуски GitHub), правила - rules-beta.json.
	bool update_beta = false;
	// Щелчки по значку в трее: "" - ничего, "menu", "next_layout", "toggle", "settings" (TrayIcon.h).
	string tray_click = "";
	string tray_double_click = "settings";
	// Звуки (LayoutSound.h), громкость в процентах, 0 - без звука: переключение раскладки (сочетанием, щелчком по
	// флагу) и исправление текста.
	int sound_switch = 0;
	int sound_fix = 0;
	// Тишина перед звуком в Bluetooth-наушниках, мс: за неё они просыпаются (LayoutSound::SlowStart). 0,2 с хватает не
	// всем (форум, WinnyS, 13.10.2026: HIPER TWS HIP APX9 - не слышно и с ней).
	int sound_bluetooth_ms = 200;
	// Таблица транслита русского (Translit::Table): "" - обратимая, "wikipedia" - как в Википедии, "passport" - как в
	// загранпаспорте, "mosmetro" - как в московском метро.
	string translit_table = "";
	// ДВе ЗАглавные (TwoCaps.h): исправлять после пробела; свои исключения (UTF-8).
	bool two_caps = false;
	// Английское i отдельным словом - I (TwoCaps::LoneI; не в консоли и не в редакторах кода).
	bool fix_lone_i = true;
	std::vector<std::string> two_caps_exceptions;
	// Сколько раз слово возвращали сразу после исправления; на третий - в исключения.
	std::map<std::string, int> two_caps_undo;
	// Автопереключение раскладки (AutoSwitch.h): слово не в той раскладке исправляется само в конце слова; свои
	// исключения (UTF-8, в любой из двух форм) и счёт отмен (на третью - в исключения).
	bool autoswitch = false;
	// Не ждать конца слова: переключать с четвёртой буквы (AutoSwitch::DecideEarly), если так не начинается ни одно
	// слово своего языка, а в другой раскладке - начинается.
	bool autoswitch_early = true;
	// Автообучение списков "Не переключать" и "Переключать всегда" (отмены, ручные исправления, BacktrackLearner).
	bool autoswitch_learn = true;
	std::vector<std::string> autoswitch_exceptions;
	std::map<std::string, int> autoswitch_undo;
	// Переключать всегда (в нужном виде): слова, которые словарь не знает или знает в другом языке ("еру" - the), и
	// одиночные буквы ("ф" - a). Слово попадает сюда и само: исправленное вручную ("Исправить последнее слово") в
	// третий раз - счёт в autoswitch_fix (в нужном виде, строчными).
	std::vector<std::string> autoswitch_force = ConfigKeys::DefaultAutoswitchForce();
	std::map<std::string, int> autoswitch_fix;
	// Слова, которые приложение добавило в списки само (третья отмена, третье исправление вручную): по спискам -
	// "autoswitch_exceptions", "autoswitch_force", "two_caps_exceptions". Окно настроек отмечает их "выучено".
	std::map<std::string, std::vector<std::string>> learned;
	// Журнал автопереключения (log\autoswitch.log): что переключилось само, что вернули, что исправили вручную.
	bool autoswitch_journal = false;
	// Язык меню у флага (и окна настроек): "Russian", "English", "Ukrainian"; без настройки - как у Windows.
	string gui_lang = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN ? "Russian"
		: PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_UKRAINIAN ? "Ukrainian" : "English";
	bool useBritishFlag = false;
	// Работать в окнах удалённого рабочего стола и виртуальных машин (RemoteDesktop.h), как везде (до 1.5.0 - так). Выключено
	// - там молчим, как в disableInPrograms (IsSkipProgramTop): для тех, у кого FluentSwitcher и на том компьютере (Дмитрий
	// 06.10.2026: слово исправляли обе копии). С 06.10 по 09.10.2026 молчали всегда - форум (Ivan_Strelec): работать
	// по удалённым подключениям, как обычно.
	bool work_in_remote = true;
	// Раздельное управление работой в окнах RDP / ВМ (План 10, 1.7.0):
	// ручные сочетания/исправления и автопереключение настраиваются независимо; старые конфиги мигрируют из work_in_remote.
	bool work_in_remote_manual = true;
	bool work_in_remote_autoswitch = true;
	// Место и размер окна настроек и раздел, на котором его закрыли ("left,top,right,bottom,maximized,section" -
	// settings/src/pages.cpp, RestorePlacement). Движок его только хранит: без поля в ProgramConfig его запись файла
	// стирала бы его.
	string settings_window;
	// Порядок сортировки списков слов в окне настроек ("never=1;always=1;caps=1;programs=1" - wordlist.cpp).
	string ui_wordlist_sort;
	// FluentSwitcher выключили (Win+F8, меню у значка, окно настроек) - после перезапуска он остаётся выключенным (форум,
	// gutasiho, 10.10.2026). Пишет движок, когда его включают или выключают (gui2/main.cpp, WM_EnabledChanged); окно
	// настроек берёт это поле из файла как есть (TakeEngineLearned).
	bool enabled = true;
	// CapsLock выключен (Дмитрий, 11.10.2026: "у меня Caps Lock выключен через реестр"): нажатие до Windows не доходит -
	// ПРОПИСНЫЕ не включаются; сочетания с ним (Shift + CapsLock, Ctrl + CapsLock) работают, "Нажать CapsLock"
	// (hk_EmulateCapsLock) включает ПРОПИСНЫЕ. Пока FluentSwitcher включён и не в приложениях из "Не работать в
	// приложениях" (HookerKeyboard.cpp).
	bool capslock_off = false;
	// Перепечатывать исправленное клавишами (как в SimpleSwitcher), а не готовыми символами.
	// Символы не зависят от Shift и от того, успела ли смениться раскладка: новый Блокнот
	// Windows 11 терял Shift в быстрой пачке клавиш ("?" -> "." вместо ",").
	bool retype_keys = false;
	// Пауза между символами при перепечатке и между Backspace'ами, мс. Пачку, отправленную разом, новый
	// Блокнот Windows 11 не выдерживает: теряет и повторяет символы ("ooooони тттт"). По одному с паузой
	// 8 мс он справляется (проверено в FluentClipper). 0 - всё разом, как раньше.
	uint32_t retype_delay_ms = 8;
	//int inject_delay_after_lang_ms = 0;
	// Флажок раскладки у текстового курсора (CaretFlag.h): 0 - нет, 1 - всегда, 2 - ненадолго после смены
	// раскладки или окна (caret_flag_brief_ms), 3 - при паузе в наборе (caret_flag_pause_ms).
	int caret_flag = 1;
	int caret_flag_size = 20;
	int caret_flag_place = 0;
	int caret_flag_opacity = 60;
	int caret_flag_brief_ms = 2000;
	int caret_flag_pause_ms = 700;
	// Раздельные триггеры режима "Ненадолго" (План 11, 1.7.0; по умолчанию все true для 100 % совместимости).
	bool brief_on_layout = true;
	bool brief_on_window = true;
	bool brief_on_field = true;
	bool brief_on_click = true;
	// Показывать флажок у курсора и на указателе мыши только для не-основной раскладки (значок в трее всегда виден).
	bool flag_hide_primary = false;
	string flag_primary_layout; // пусто / "0" = системная раскладка Windows по умолчанию, либо hex HKL из layouts_info

	bool IsPrimaryLayout(HKL lay) const {
		if (!lay) return false;
		HKL primary = nullptr;
		if (!flag_primary_layout.empty() && flag_primary_layout != "0") {
			StrUtils::ToInt(flag_primary_layout, primary);
		} else {
			SystemParametersInfoW(SPI_GETDEFAULTINPUTLANG, 0, &primary, 0);
			if (!primary && !layouts_info.info.empty()) primary = layouts_info.info.front().layout;
		}
		if (!primary) return false;
		return (uint32_t)(UINT_PTR)primary == (uint32_t)(UINT_PTR)lay;
	}
	// Флаг раскладки на указателе мыши над текстом (MouseFlag.h): подменённый указатель-текст Windows. Как caret_flag:
	// 0 - нет, 1 - всегда, 2 - ненадолго после смены раскладки (caret_flag_brief_ms). Вид - свой (папка или "Letters",
	// как caret_flag_set; Дмитрий, 16.10.2026: "кто-нибудь захочет у каретки флаги, а у курсора - буквы"), пусто - как у
	// текстового курсора.
	int mouse_flag = 0;
	string mouse_flag_set;
	int mouse_flag_opacity = 100; // непрозрачность флага на указателе, в процентах (как caret_flag_opacity)
	// Пока включён CapsLock, у флага у курсора справа и на указателе слева от палочки - красная стрелка (CapsArrow.h;
	// просьба fttlov, форум, 28-29.10.2026: стрелка вместо полосы, красная, форма 6). Нажали CapsLock - флаг
	// перерисовывается и показывается и "ненадолго".
	bool flag_capslock = false;

    std::vector< CHotKeySet> hotkeysList;
    std::vector< RunProgramInfo> run_programs;

    LayoutInfoList layouts_info;
    // Раскладки, которых сейчас нет в Windows, с тем, что у них настроено (отключена, сочетание, цвет плашки): Windows
    // временно подгружает раскладку, которой нет в "Параметрах" (экран входа, другой пользователь, программа), и
    // убирает её (форум, WinnyS, 10.11.2026: United States-International, отключённая, после обновления снова включена).
    // Вернулась - берётся отсюда (SyncLayouts). Ни движок, ни окно настроек их не видят.
    std::vector<LayoutInfo> layouts_away;

    const auto& GetHk(HotKeyType type) const {
        for (auto& it : hotkeysList) {
            if (it.hkId == type) return it;
        }
        LOG_ANY(L"CRITICAL ERR");
        std::terminate();
    }

    bool HasEmulateCapsLock() const {
        for (const auto& key : GetHk(hk_EmulateCapsLock).keys.keys) {
            if (!key.IsEmpty()) return true;
        }
        return false;
    }

    std::generator < std::tuple<HotKeyType, const CHotKey&>> All_hot_keys() const {
        for (const auto& it : hotkeysList) {
            for (const auto& key : it.keys.keys) {
                co_yield{ it.hkId, key };
            }

        }
        for (int i = -1; const auto& it : layouts_info.info) {
            i++;
            for (const auto& key : it.hotkey.keys) {
                co_yield{ (HotKeyType)(hk_SetLayout_flag | i), key };
            }
        }
        for (int i = -1; const auto & it : run_programs) {
            i++;
            for (const auto& key : it.hotkey.keys) {
                co_yield{ (HotKeyType)(hk_RunProgram_flag | i), key };
            }
        }
    }

};


namespace cfg_details {

	using ConfPtr = std::shared_ptr<ProgramConfig>;

	inline constinit std::atomic<ConfPtr> g_config;
	inline constinit std::unique_ptr<ProgramConfig> g_guiCfg;

	inline auto conf_gui() { return g_guiCfg.get(); }

	// applyLogLevel - false: файл читают только ради слияния (счёт исправлений, выученное слово), журнал не трогать
	// (force_DbgMode включил бы его снова и записал бы все настройки).
	TStatus LoadConfig(ProgramConfig& cfg, bool applyLogLevel = true);
	TStatus Save_conf(const ProgramConfig& gui);
	// В файле нет поля, которое движок пишет (появилось в новой версии с тем же номером): тогда файл
	// дописывается, чтобы новое поле было видно и его можно было править вручную или в окне настроек.
	bool FileMissesFields(const ProgramConfig& cfg);
	TStatus Save_conf_To_Stream(std::ostream& outp, const ProgramConfig& gui);

	// Новые настройки - всем потокам. Атомарно: хук и рабочий поток копируют указатель (conf_get_unsafe) в то же время,
	// и простой shared_ptr при замене мог дать им уже освобождённые настройки - движок падал посреди набора (ревью
	// 11.10.2026).
	inline void ApplyGuiConfig() {
		ConfPtr ptr = MAKE_SHARED(ptr);
		*ptr = *conf_gui();
		g_config.store(std::move(ptr));
	}

	inline void SaveGuiConfig() {
		IFS_LOG(Save_conf(*conf_gui()));
	}

	// Файл не прочитался - остаются прежние настройки целиком: читаем в новый объект, а не поверх рабочего (раньше
	// ошибка посреди файла оставляла половину новых значений и половину старых, и они применялись; ревью 11.10.2026).
	// keepFixCounts - актуальный счёт исправлений из памяти: подставляется ДО FileMissesFields / SaveGuiConfig /
	// ApplyGuiConfig, чтобы в файл и в g_config не попали устаревшие счётчики с диска.
	inline bool ReloadGuiConfig(const std::map<std::string, int>* keepFixCounts = nullptr) {
		const bool first = !g_guiCfg;
		if (first) {
			g_guiCfg = MAKE_UNIQUE(g_guiCfg);
		}
		ProgramConfig fresh;
		auto errLoadConf = LoadConfig(fresh);
		if (errLoadConf != TStatus::SW_ERR_SUCCESS) {
			IFS_LOG(errLoadConf);
			if (first) ApplyGuiConfig(); // при запуске - хоть значения по умолчанию (WinMain скажет "Bad config")
			return false;
		}
		if (keepFixCounts) {
			fresh.autoswitch_fix = *keepFixCounts;
		}
		*conf_gui() = std::move(fresh);
		if (conf_gui()->config_version != GET_SW_VERSION()) {
			conf_gui()->config_version = GET_SW_VERSION();
			SaveGuiConfig();
		}
		else if (FileMissesFields(*conf_gui())) {
			SaveGuiConfig();
		}
		ApplyGuiConfig();
		return true;
	}
}

/*
Многопоточный конфиг
	conf_gui() - read/write from gui thread
	conf_get_unsafe, GETCONF - read from any threads
*/

inline auto conf_get_unsafe() { // Проблемы синтаксиса conf_get_unsafe()->...  1) std::generator не держит temporary 2) множественном вызов даст другую версию.
    auto res = std::const_pointer_cast<const ProgramConfig>(cfg_details::g_config.load());
    return res; 
}

inline auto conf_gui() { return cfg_details::conf_gui();}

#define GETCONF auto cfg = conf_get_unsafe();


inline void SaveApplyGuiConfig() {
	cfg_details::ApplyGuiConfig();
	cfg_details::SaveGuiConfig();
	
}

// Список раскладок настроек (layouts_info) = раскладки Windows: убрать удалённые (настроенные - в layouts_away),
// добавить новые (включёнными; бывшие в layouts_away - как были настроены).
// Без него исправлять не на что: новый файл настроек приходит с пустым списком. Раньше это делало старое окно
// ImGui при каждом запуске (gui2/gui_utils.h), с test22 его нет - теперь при запуске, после перечитывания
// настроек и когда в Windows появилась раскладка, которой нет в списке. Только в главном потоке (conf_gui).
// Сама сверка - по списку раскладок Windows all_lays (tools/test_caret.cpp); true - что-то поменялось.
inline bool SyncLayoutsWith(LayoutInfoList& list, std::vector<LayoutInfo>& away, const HKL* all_lays, int all_lay_size) {
	auto has_system_layout = [&](HKL lay) { return std::find(all_lays, all_lays + all_lay_size, lay) != all_lays + all_lay_size; };
	auto& info = list.info;
	// Что-то настроено - запомнить, пока раскладки нет; иначе - как новая, когда вернётся.
	auto set_up = [](const LayoutInfo& l) {
		auto any = [](const CHotKeyList& keys) { return std::ranges::any_of(keys.keys, [](const CHotKey& k) { return !k.IsEmpty(); }); };
		return !l.enabled || any(l.hotkey) || !l.win_hotkey.IsEmpty() || !l.badge.empty();
	};
	auto find_away = [&away](HKL lay) { return std::ranges::find(away, lay, &LayoutInfo::layout); };
	bool was_changes = false;
	for (int i = (int)info.size() - 1; i >= 0; i--) {
		if (!has_system_layout(info[i].layout)) {
			if (const auto it = find_away(info[i].layout); it != away.end()) away.erase(it);
			if (set_up(info[i])) {
				LOG_ANY("layout {:x} is not in Windows now, kept with its settings (enabled {})",
				        (ULONGLONG)info[i].layout, info[i].enabled);
				away.push_back(info[i]);
			}
			Utils::RemoveAt(info, i);
			was_changes = true;
		}
	}
	for (int i = 0; i < all_lay_size; i++) {
		if (!list.HasLayout(all_lays[i])) {
			if (const auto it = find_away(all_lays[i]); it != away.end()) {
				LOG_ANY("layout {:x} is back in Windows, with its settings (enabled {})", (ULONGLONG)it->layout, it->enabled);
				info.push_back(*it);
				away.erase(it);
			} else {
				info.push_back({ .layout = all_lays[i] });
			}
			was_changes = true;
		}
	}
	// И то, что в списке есть, а здесь осталось (файл правили руками), - убрать: в списке - свежее.
	for (int i = (int)away.size() - 1; i >= 0; i--)
		if (list.HasLayout(away[i].layout)) {
			Utils::RemoveAt(away, i);
			was_changes = true;
		}
	return was_changes;
}

inline void SyncLayouts() {
	HKL all_lays[50] = { 0 };
	int all_lay_size = GetKeyboardLayoutList((int)std::size(all_lays), all_lays);
	if (all_lay_size <= 0) return;
	auto& list = conf_gui()->layouts_info;
	auto& away = conf_gui()->layouts_away;
	if (SyncLayoutsWith(list, away, all_lays, all_lay_size)) {
		LOG_ANY("layouts synced with Windows: {}, kept away {}", list.info.size(), away.size());
		SaveApplyGuiConfig();
	}
}

inline void ApplyLocalization() {
	Localization::Reinit(conf_gui()->gui_lang.c_str());
}

inline void SetLogLevel_print_info(TLogLevel logLevel) {
	SetLogLevel(logLevel);

	LOG_ANY("Log level now {}. ver: {}", (int)logLevel, GET_SW_VERSION());
	LOG_ANY("Is Admin: {}", Utils::IsSelfElevated());
	LOG_ANY("IsWindows11OrGreater: {}", IsWindows11OrGreater());

	// Настройки ещё не загружены (force_DbgMode: журнал включается посреди их загрузки) - нечего показывать.
	if (GetLogLevel() >= LOG_LEVEL_2 && conf_get_unsafe()) {
		std::ostringstream buffer;
		cfg_details::Save_conf_To_Stream(buffer, *conf_get_unsafe());
		LOG_ANY("CONFIG:\n{}", buffer.str());
	}

}


