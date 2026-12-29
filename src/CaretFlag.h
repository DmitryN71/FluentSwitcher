#pragma once

#include "CaretProbe.h"

enum class FlagShowReason {
	Layout,
	Window,
	Field,
	Click,
	TypingPause,
};

class CaretFlag {
public:
	CaretFlag();
	~CaretFlag();

	// Горизонтальный clamp: флажок не обрезается у правого/левого края рабочей области и не уезжает на соседний монитор.
	static int ClampX(int x, const RECT& bbox, const RECT& work);

	// Политика показа (План 11, покрыта тестами в test_caret.cpp).
	static bool ShouldBrief(const ProgramConfig& cfg, FlagShowReason reason);
	static bool HiddenByPrimary(const ProgramConfig& cfg, HKL lay, bool capsShown);

	// Сообщение о раскладке (WM_LayNotif): lay - новая; 0 - перечитать настройки (окно настроек, вкл./выкл.).
	void OnLayout(HKL lay);

	// Настройки могли смениться.
	void Refresh();

private:
	static inline CaretFlag* s_inst = nullptr;
	HWND m_wnd = nullptr;
	HWINEVENTHOOK m_hookSys = nullptr;
	HWINEVENTHOOK m_hookFocus = nullptr;
	std::vector<HWINEVENTHOOK> m_procHooks;
	DWORD m_hookedPid1 = 0;
	DWORD m_hookedPid2 = 0;
	HWND m_hookedFg = nullptr;
	CaretProbe m_probe;
	uint64_t m_seq = 0;
	HWND m_askedFg = nullptr;
	HWND m_askedFocus = nullptr;
	// Поток (MSAA, UIA) не нашёл каретку в этом окне: нажатия и щелчки его больше не спрашивают - только
	// события Windows (фокус, окно, каретка). Иначе в окне без текста (почта, проводник) каждый щелчок
	// и прокрутка ходили бы в чужую программу.
	HWND m_noCaretFocus = nullptr;
	bool m_eventPoked = false;
	bool m_askedBrowser = false;
	bool m_askedQt = false; // окно Qt - одно на всё: "в этом окне каретки нет" не запоминается, как у браузера
	int m_retry = 0;          // браузер: сколько раз уже переспросили после неудачи
	bool m_retrying = false;  // эта проверка - повторная
	std::string m_lastDetail; // браузер: что нашли в прошлый раз (для журнала)

	// Программа впереди - из "Не работать в приложениях" (disableInPrograms) или удалённый рабочий стол, как у
	// IsSkipProgramTop (Settings.h): там FluentSwitcher молчит, и флажка нет (форум, 08.10.2026: "значок у курсора в
	// этих программах все равно продолжает отображаться"). Процесс - тот же, что смотрит движок: окна в фокусе
	// (GetFocusedWndInfo), не окна впереди - у приложений из Магазина (Калькулятор) впереди рамка ApplicationFrameHost.exe,
	// а пишут в окно самого приложения. Ответ - на процесс, до смены настроек (Refresh).
	DWORD m_excludedPid = 0;
	DWORD m_excludedPid2 = 0;
	HWND m_excludedFg = nullptr; // окно впереди, для которого спрашивали (Where)
	bool m_excluded = false;
	std::wstring m_excludedName; // имя exe этого процесса - и для журнала

	bool m_visible = false;
	HWND m_shownFg = nullptr;
	ULONGLONG m_showUntil = 0;   // режим "ненадолго": до этого времени
	bool m_pauseReady = true;    // режим "при паузе в наборе": пауза выдержана (или смена раскладки/окна)
	HKL m_lay = 0;
	std::wstring m_imgKey;       // какая картинка в окне
	RECT m_bbox{};               // видимая (непрозрачная) часть картинки
	// Журнал отладки: что с флажком сейчас - показан (как нашли каретку) или почему спрятан, с программой впереди. Пишется
	// только при смене, не на каждое движение каретки (форум, 08.10.2026: у gutasiho флажка нет нигде - почему, журнал не
	// говорил).
	std::string m_report;
	// Журнал отладки включён: только тогда собирать строки для Report (флажок обновляется на каждую клавишу).
	static bool Reporting() { return GetLogLevel() >= LOG_LEVEL_2; }
	void Report(const std::string& key, const std::string& detail = {});
	// Программа и класс окна впереди - для журнала.
	std::string Where(HWND fg);
	void HideBecause(const char* why, HWND fg = nullptr);

	enum : UINT_PTR { TimerUpdate = 1, TimerBrief = 2, TimerRecheck = 3, TimerPause = 4 };

	void Poke(UINT delay);
	// Толчок от события Windows: может спрашивать и окно, где каретки не нашлось.
	void EventPoke(UINT delay);

	// Режим "ненадолго": показать на caret_flag_brief_ms, если триггер reason включен.
	void Brief(FlagShowReason reason = FlagShowReason::Layout);
	void OnTypingKey();
	void OnPauseElapsed();


	void Unhook();

	// События движения каретки - только от программы на переднем плане (и ее дочернего процесса, например
	// msedgewebview2.exe в WebView2): события всех программ сразу - лишняя работа (браузеры шлют их сотнями).
	void HookProcess(DWORD pid1, DWORD pid2 = 0);

	static void CALLBACK OnEvent(HWINEVENTHOOK, DWORD event, HWND, LONG idObject, LONG, DWORD, DWORD);

	static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

	static bool IsClass(HWND hwnd, std::initializer_list<const wchar_t*> names);

	// Браузер: окно Chromium - страница или рамка с адресной строкой (Chrome, Brave, Edge, Electron: Chrome_WidgetWin_1;
	// Яндекс: Chrome_Yandex_WidgetWin_1 - поэтому по образцу Chrome_*WidgetWin*) - или Firefox.
	static bool Browser(HWND fg, HWND focus);

	// PowerPoint: системная каретка у него есть всегда, и MSAA говорит о ней же - и когда текст не редактируют (выделен
	// блок целиком, щёлкнули мимо, листают слайды), на месте, где каретка была. Флажок висел там (форум, Maz, 10.10.2026;
	// tools/caret-watch, Дмитрий 11.10: UI Automation в эти минуты каретки не видит, при наборе - видит). Системной
	// каретке там верим, только если она сдвинулась после последнего щелчка, прокрутки колесом или смены окна
	// (CaretMoved: набирают текст, щёлкнули в него); не сдвинулась - решает UI Automation, без MSAA (при прокрутке
	// системная каретка стоит, а текст уезжает - Дмитрий, 11.10). Одной UI Automation мало: у Maz (форум, 11.10,
	// отчёт на 1.5.2) она каретку PowerPoint не видит и при наборе - флажок пропал совсем.
	static bool UiaOnly(HWND fg) { return IsClass(fg, { L"PPTFrameClass" }); }

	// Окно на Qt (Qt680QWindowIcon, Qt5QWindowIcon): Qt говорит о каретке и в тексте, который можно только выделять, -
	// флажок вставал у любой строки на "Главной" менеджера VirtualBox (форум, s1n, 06.11.2026: VirtualBox 7.2.22, Qt 6.8,
	// каретка от UI Automation). Там, как в браузере, флажок - только когда в фокусе поле ввода (Editable): поле
	// "только для чтения", подпись, ссылка - нет.
	static bool Qt(HWND fg);

	// Поле Windows (Edit, RichEdit; WinForms, Delphi - те же, своим именем класса) "только для чтения" (ES_READONLY):
	// Windows ставит в нём каретку, куда кликнули, хотя печатать нельзя, - флажок вставал у текста вкладки "System
	// Information" MVP Toolkit (форум, WinnyS, 08.11.2026; WinForms, программа с правами администратора - стиль окна
	// читается и так). Там, как в браузере и Qt, флажка нет.

	// Системная каретка сдвинулась с последнего нажатия кнопки мыши, прокрутки или смены окна (CaretMark, CaretFlagPoke.h).
	static bool CaretMoved(const GUITHREADINFO& gti);

	// Программы, где системная каретка есть, но не там (или её нет вовсе): сразу UI Automation. Блокнот (RichEditD2DPT) - не
	// из них: его системная каретка верна, а UI Automation на пустой строке говорит о следующей (Дмитрий 08.10.2026:
	// флажок на строку ниже каретки).
	static bool UiaFirst(HWND fg, HWND focus);

	// Полный экран: почему так решили (для журнала), или nullptr. "Занят" (QUNS_BUSY) Windows не спрашиваем: у gutasiho
	// (форум, 08.10.2026; Windows 10 LTSC и 11) она отвечала так всегда - в Блокноте, Проводнике, Notepad++, - и флажка
	// не было нигде. Окно во весь экран видно и само (ниже), а игры с Direct3D и режим презентации Windows называет прямо.
	static const char* IsFullscreen(HWND fg);

	// Системная каретка: клиентские координаты её окна -> экран, как его видит это окно -> физические пиксели.
	// Окно, которое Windows масштабирует само (не знает о DPI), видит экран в своих "логических" точках:
	// переводим по его же прямоугольнику, логическому и физическому (LogicalToPhysicalPointForPerMonitorDPI
	// для такого окна в tools\test_caret.cpp не пересчитал ничего).

	void Update();

	void OnProbe();

	// Картинка флага текущей раскладки нужного размера - в окно (если она другая). Нет - why: почему (для журнала).
	bool PrepareImage(int px, std::string& why);


public:
	// Test accessors and helpers (used by tests/test_caret.cpp).
	HWND WindowHandle() const { return m_wnd; }
	const RECT& VisibleBbox() const { return m_bbox; }
	void SetTestLayout(HKL lay) { m_lay = lay; m_imgKey.clear(); }
	bool IsPauseReady() const { return m_pauseReady; }
	void TestTypingKey() { OnTypingKey(); }
	void TestPauseElapsed() { OnPauseElapsed(); }
	bool Excluded(DWORD pid1, DWORD pid2 = 0);
	void Hide();
	static bool ReadOnlyEdit(HWND w);
	static bool SystemCaret(const GUITHREADINFO& gti, RECT& out);
	void Place(HWND fg, const RECT& caret, const char* how);
};
