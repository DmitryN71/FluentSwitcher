#pragma once

// Флажок раскладки у текстового курсора (каретки).
//
// Без опроса по таймеру: положение каретки проверяется только по событиям - смена окна и фокуса,
// движение каретки в программе на переднем плане (WinEvent), нажатия клавиш и щелчки мыши (хуки движка,
// CaretFlagPoke). Пачка событий сливается в одну проверку через 30-80 мс. В простое процессор не тратится.
//
// Где каретка, узнаём по порядку:
//   1. системная каретка (GetGUIThreadInfo) - почти все обычные программы и новый Блокнот, мгновенно; ниже 4 точек
//      (Telegram) - не каретка;
//   2. MSAA OBJID_CARET - Chrome, Electron;
//   3. UI Automation, TextPattern2 / TextPattern - Word, WinUI, приложения Магазина (у них - сразу, UiaFirst:
//      системная каретка там не на месте).
// 2 и 3 ходят в чужую программу и могут ждать её ответа, поэтому - в своём потоке (CaretProbe) с таймаутами UIA.
// Каретку не нашли - флажка нет.
//
// Браузеры (Chromium - Chrome, Яндекс, Brave, Edge, программы на Electron; Firefox) - особо: каретка у них бывает и
// вне полей ввода. Firefox держит системную каретку в тексте страницы (флажок ездил по ней при прокрутке), Chromium
// отдаёт через MSAA её последнее место (флажок стоял посреди страницы). Поэтому там флажок - только когда в фокусе
// поле ввода (Editable, по UI Automation), а каретка - внутри этого поля и внутри видимой части страницы (Inside):
// иначе она старая (после щелчка из адресной строки Chromium ещё отдаёт её место там) или поле уехало при прокрутке
// (у Firefox каретка такого поля сначала попадает на панели браузера, ещё внутри окна). Так же - окна-рамки Chromium
// (адресная строка, программы на Electron). Вся страница браузера - одно окно, так что "в этом окне каретки нет" там
// не запоминается, а не нашли - ещё две попытки: поле могло открываться с анимацией. После щелчка - ещё одна проверка
// через 350 мс: фокус внутри Chromium переезжает не сразу.
// Редактор на странице (contenteditable; тело письма в eM Client) браузеры описывают группой без значения: в Chromium
// это поле (всё, где печатать нельзя, у него "только для чтения"), в Firefox - если у него системная каретка. Firefox
// со специальными возможностями, запрещёнными в его настройках, не говорит ничего - тогда его системная каретка без
// проверок, как до 1.4.2 (BrowserCaret).
//
// Окно флажка - слоистое (UpdateLayeredWindow, плавная прозрачность), не берёт фокус и щелчки, поверх всех.
// В полноэкранных программах, при открытом меню, перетаскивании окна и Alt+Tab флажок прячется.

#include <atlbase.h>
#include <oleacc.h>
#include <UIAutomation.h>
#include <shellapi.h>
#include <ShellScalingApi.h>
#pragma comment(lib, "oleacc.lib")
#pragma comment(lib, "Shcore.lib")

#include "globals.h"
#include "IconManager.h"
#include "CaretFlagPoke.h"

// Положение каретки из MSAA и UI Automation, в своём потоке. Поток не ждём при выходе: он может висеть
// в вызове к зависшей программе, поэтому живёт отдельно (detach) и делит с окном только State.
class CaretProbe {
public:
	struct Request {
		uint64_t seq = 0;
		HWND fg = nullptr;
		HWND focus = nullptr;
		DWORD pid = 0;
		DWORD focusPid = 0;
		bool uiaFirst = false;
		bool browser = false;  // сначала проверить, что в фокусе поле ввода
		bool system = false;   // у браузера есть системная каретка (Firefox) - вот она:
		RECT systemRc{};
		bool uiaOnly = false;  // только UI Automation: MSAA там врёт так же, как системная каретка (UiaOnly)
		bool qt = false;       // окно Qt: каретка - только в поле ввода (Qt)
	};
	struct Result {
		uint64_t seq = 0;
		bool ok = false;
		RECT rc{};          // каретка, физические пиксели экрана
		const char* how = "";
		int type = 0;       // браузер: тип элемента в фокусе (UI Automation) и его состояние (MSAA)
		DWORD state = 0;
		std::string detail; // браузер: что нашли - для журнала
		bool browser = false; // браузер или встроенный WebView2, обнаруженный по UI Automation
		DWORD elPid = 0;      // PID процесса элемента в фокусе (WebView2: msedgewebview2.exe)
	};

	void Start(HWND notify) {
		m_state->notify = notify;
		m_state->stop = false;
		m_state->done = false;
		m_thread = std::thread([st = m_state] { Run(st); });
	}
	void Stop() {
		{
			std::lock_guard lock(m_state->mtx);
			m_state->stop = true;
			m_state->cv.notify_one();
		}
		if (m_thread.joinable()) {
			std::unique_lock lock(m_state->mtx);
			const bool finished = m_state->doneCv.wait_for(lock, std::chrono::milliseconds(1000),
				[&] { return m_state->done; });
			lock.unlock();
			if (finished) m_thread.join();
			else m_thread.detach();
		}
	}
	void Ask(const Request& req) {
		std::lock_guard lock(m_state->mtx);
		m_state->req = req;
		m_state->has = true;
		m_state->cv.notify_one();
	}
	Result Take() {
		std::lock_guard lock(m_state->mtx);
		return m_state->res;
	}

private:
	struct State {
		std::mutex mtx;
		std::condition_variable cv;
		std::condition_variable doneCv;
		Request req;
		bool has = false;
		bool stop = false;
		bool done = false;
		Result res;
		HWND notify = nullptr;
	};
	std::shared_ptr<State> m_state = std::make_shared<State>();
	std::thread m_thread;

	static void Run(std::shared_ptr<State> st);

	// Браузер: каретка, если в фокусе поле ввода, и она в нём и в видимой части страницы; detail - для журнала.
	static Result BrowserCaret(IUIAutomation* uia, const Request& req, CComPtr<IUIAutomationElement> preEl = nullptr,
	                           DWORD prePid = 0, HWND preHwnd = nullptr);

	// Элемент в фокусе - от самого браузера (его специальные возможности работают), а не окно, которое описывает
	// за него Windows.
	static bool Speaks(IUIAutomationElement* el);

	// Адресная строка Firefox.
	static bool Handoff(IUIAutomationElement* el);

	static bool Chromium(IUIAutomationElement* el);

	// Пункт списка в фокусе (item) - а печатают в поле над списком: поле под кареткой MSAA, поле ввода или поле со
	// списком (ComboBox), не "только для чтения", того же процесса, и управляет (aria-controls) списком, в котором этот
	// пункт. Без последнего каретка могла бы быть старой - Chromium отдаёт через MSAA и прежнее место.
	static bool ComboOfItem(IUIAutomation* uia, IUIAutomationElement* item, HWND focus, CComPtr<IUIAutomationElement>& box);

	static bool Msaa(HWND focus, RECT& rc);

	// Прямоугольник диапазона текста: первый (или последний - last) из тех, что вернула программа.

	// Элемент UI Automation относится к окну req.fg: тот же процесс, процесс дочернего окна в фокусе
	// (WebView2 / UWP), либо один из предков в дереве UIA принадлежит req.fg или req.pid (WebView2
	// в режиме Composition Hosting, где элемент живет в msedgewebview2.exe - GitHub #10).

	static bool ResolveFocus(IUIAutomation* uia, const Request& req, CComPtr<IUIAutomationElement>& el,
	                         DWORD& outPid, HWND* outHwnd = nullptr);

	// Браузер: в фокусе поле ввода? 1 - да, 0 - нет (текст страницы, ссылка, кнопка, список), -1 - фокус не в этой
	// программе или UI Automation не ответил, 2 - может быть: группа с текстом без значения, не "только для чтения"
	// (редактор на странице - contenteditable, тело письма в eM Client; в Firefox решает его системная каретка, в
	// Chromium - да: BrowserCaret). Текст страницы и поля "только для чтения" - с состоянием MSAA
	// STATE_SYSTEM_READONLY (так их отличают и программы чтения с экрана) или ValuePattern.IsReadOnly.
	static int Editable(IUIAutomation* uia, const Request& req, int& type, DWORD& state,
	                    CComPtr<IUIAutomationElement>& el, DWORD* outPid = nullptr, HWND* outHwnd = nullptr);

	// Элементы, в которых не печатают: кнопки, флажки, ссылки, ползунки, полосы прокрутки, картинки, пункты списков,
	// вкладок и меню.
	static bool NotText(CONTROLTYPEID ct);

	// Найденный FocusInWindow элемент - только в потоке CaretProbe; отпускается до CoUninitialize (Run): после него
	// Release мог бы пойти в уже выгруженную UI Automation.
	struct FocusCache {
		HWND root = nullptr;
		CComPtr<IUIAutomationElement> el;
		ULONGLONG missedAt = 0; // поиск ничего не нашёл (когда кончился): снова - не раньше чем через полсекунды
	};
	static inline thread_local FocusCache s_focusCache;

	// Фокус по Windows - рамка, а не поле (focused: тип Pane, Win32, не в фокусе клавиатуры или без размеров): элемент с
	// фокусом клавиатуры в дереве окна focus (поиск по всему дереву страницы - долгий: найденный помнится, пока у него
	// фокус - ушёл с него, искать сразу; не нашли - снова не раньше чем через полсекунды). Иначе - nullptr.
	static CComPtr<IUIAutomationElement> FocusInWindow(IUIAutomation* uia, HWND focus, IUIAutomationElement* focused);

	// Браузер: каретка внутри поля в фокусе и внутри видимой части страницы (ближайший документ над полем - страница
	// или её фрейм; его прямоугольник - то, что видно). Адресная строка в документе не лежит - только поле. Каретка
	// чуть за краем поля - в нём: пустое поле сообщения WhatsApp называет её на 6 точек левее поля и выше и ниже него
	// (Дмитрий 08.10.2026: флажка не было); запас - полвысоты каретки, и она переносится внутрь.
	static bool Inside(IUIAutomation* uia, IUIAutomationElement* el, RECT& caret);

	// PowerShell ISE (его редактор - из Visual Studio 2010, WpfTextView): UI Automation отдаёт прямоугольники текста в
	// координатах самого редактора - точки (1/96 дюйма) от левого верхнего угла его видимой части, а не экрана, - и только
	// строки целиком, даже для одного символа (флажок стоял на меню, форум 07.10). Каретка там: её строка, перенесённая на
	// экран, а в строке - номер символа, умноженный на ширину символа (шрифт редактора моноширинный, Lucida Console).
	// Редактор, который отдаёт координаты экрана (первая видимая строка - там, где он сам на экране), - как обычно.
	// 1 - каретка в rc; 0 - не этот редактор или координаты экрана (пустой текст - тоже: строк не видно) - как обычно;
	// -1 - этот, в своих координатах, а каретку не найти: как обычно нельзя - его координаты сочлись бы за экранные
	// (флаг у угла экрана).
	static int EditorCaret(IUIAutomationElement* el, IUIAutomationTextPattern* tp, IUIAutomationTextRange* caret, RECT& rc);

	// Поле пустое, а в нём подсказка - текст-заглушка (поле поиска Проводника Windows 11: "Search This PC", TextBlock
	// внутри TextBox): текст начнётся там же, где она, там и каретка. Иначе флажок вставал по краю поля с отступом -
	// левее каретки (Дмитрий 10.10.2026). Подсказка - ребёнок поля типа Text внутри его прямоугольника.
	// Подсказки нет (строка адреса Проводника, очищенная), а поле - TextBox XAML (WinUI): текст там начинается с его
	// отступа от края содержимого (ScrollViewer внутри поля) - 10 и 5 точек при 100 % (TextControlThemePadding; у поля
	// поиска по подсказке так и выходит: 13 точек при 125 %).
	// Дети поля - обходом "сырого" дерева: ScrollViewer - часть шаблона поля, в обычном (FindFirst) его нет.
	static bool Placeholder(IUIAutomation* uia, IUIAutomationElement* el, const RECT& box, RECT& out);

	// Каретка в текстовом элементе UI Automation. editable - элемент уже проверен как поле ввода (браузер): без
	// символов у каретки - у края поля, какого бы типа он ни был.

public:
	static bool Rects(IUIAutomationTextRange* range, RECT& out, bool last = false);
	static bool BelongsToRequest(IUIAutomation* uia, IUIAutomationElement* el, const Request& req,
	                             DWORD& outPid, HWND* outHwnd = nullptr);
	static bool UiaCaret(IUIAutomationElement* el, RECT& rc, bool editable = false, IUIAutomation* uia = nullptr);
};
