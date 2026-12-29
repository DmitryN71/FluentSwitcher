#pragma once

// #define SW_INT_CHECK


static const UINT c_MSG_TypeHotKey = 0xBFFF - 37;
//static const UINT c_MSG_Quit = 0xBFFF - 35;
static const UINT WM_LayNotif = 0xBFFF - 29; 
static const UINT WM_ShowWindow = 0xBFFF - 30; 
static const UINT WM_ClearWordsBuffer = 0xBFFF - 28; 
static const UINT WM_UpdateResult = 0xBFFF - 27; // lParam - Update::Result* от потока проверки (gui2/main.cpp)
static const UINT WM_UpdateChecked = 0xBFFF - 26; // окно настроек проверило обновления: уведомление с ответом
static const UINT WM_TextFixed = 0xBFFF - 25; // FluentSwitcher исправляет текст: звук исправления (LayoutSound.h)
static const UINT WM_TwoCapsLearn = 0xBFFF - 24; // lParam - std::wstring*: слово в исключения ДВух ЗАглавных
// lParam - std::wstring*: автопереключение отменили (AutoSwitch.h): "слово" или "слово\tзапись\t…" - записи "Переключать
// всегда", по которым оно переключено (уйдёт слово в исключения - уйдут из того списка)
static const UINT WM_AutoSwitchLearn = 0xBFFF - 23;
static const UINT WM_AutoSwitchUnlearn = 0xBFFF - 22; // lParam - std::wstring*: ... и тут же исправили снова - не в счёт
static const UINT WM_JournalLine = 0xBFFF - 21; // lParam - std::string* (UTF-8): строка журнала автопереключения - в файл
static const UINT WM_AutoSwitchLearnForce = 0xBFFF - 20; // lParam - std::wstring*: слово исправили вручную - в счёт
                                                         // "Переключать всегда" (на третий раз - туда)
static const UINT WM_ToggleAutoswitch = 0xBFFF - 18; // автопереключение вкл./выкл.: wParam 1 - сочетанием (уведомление),
                                                     // 0 - из меню у значка (там видна галочка); gui2/main.cpp
static const UINT WM_AutoSwitchUnlearnForce = 0xBFFF - 19; // lParam - std::wstring*: ... и тут же исправили обратно - снять
static const UINT WM_EnabledChanged = 0xBFFF - 17; // FluentSwitcher включили или выключили: в файл (enabled), gui2/main.cpp
static const UINT WM_UpdateStart = 0xBFFF - 16; // обновить сейчас (щелчок по уведомлению, окно настроек): UpdateInstall.h
static const UINT WM_UpdateDone = 0xBFFF - 15;  // lParam - Update::Installing* от потока обновления
static const UINT WM_ForegroundChanged = 0xBFFF - 14; // окно впереди сменилось: флаг на указателе мыши "ненадолго"
                                                      // (MouseFlag.h)
static const UINT WM_RulesResult = 0xBFFF - 12; // lParam - RulesFile::Refreshed* от потока правил (gui2/main.cpp)
static const UINT WM_CapsLockNotif = 0xBFFF - 13; // wParam 0 - отпустили CapsLock (стрелка у флага); wParam 1 - возврат с UAC / экрана блокировки / RDP (погасить CapsLock при capslock_off), gui2/main.cpp
static const UINT WM_AddToNeverSwitch = 0xBFFF - 11; // lParam - std::wstring* ("word\tother1\t..."): добавить в "Не переключать"
static const UINT WM_AddToAlwaysSwitch = 0xBFFF - 10; // lParam - std::wstring* ("word\tother1\t..."): добавить в "Переключать всегда"
static const UINT WM_LastWordStatus = 0xBFFF - 9; // lParam - LastWordStatus*: последнее проверенное/переключенное слово для меню трея

struct LastWordStatus {
	std::wstring typed;
	std::wstring there;
	std::string reason;
	bool switched = false;
};

static const UINT c_timerKeyloggerDefence = 12;
static const TChar c_sArgAutostart[] = L"/autostart";




static const int c_nCommonWaitProcess = 5000;
static const int c_nCommonWaitMtx = 30000;

static const LPCWSTR c_wszTaskName = L"FluentSwitcherTask";
const static TChar c_sRegRunValue[] = L"FluentSwitcher";
// Автозапуск под прежним именем (SimpleSwitcher.exe): переносится на новое при запуске, SwAutostart.h.
static const LPCWSTR c_wszTaskNameOld = L"SimpleSwitcherTask";
const static TChar c_sRegRunValueOld[] = L"SimpleSwitcher";
const static TChar c_sExeNameOld[] = L"SimpleSwitcher.exe";

const inline ULONG_PTR c_MyInjectedId = (ULONG_PTR)(GetCurrentProcessId() ^ 0xACE1F345AABBCCDD);






