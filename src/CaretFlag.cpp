#include "CaretFlag.h"

CaretFlag::CaretFlag() {
	s_inst = this;
	WNDCLASSEXW wc = { sizeof(wc) };
	wc.lpfnWndProc = WndProc;
	wc.hInstance = GetModuleHandle(nullptr);
	wc.lpszClassName = L"FluentSwitcher_CaretFlag";
	RegisterClassExW(&wc);
	m_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
		wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
	IFW_LOG(m_wnd != nullptr);
	m_probe.Start(m_wnd);
	CaretFlagDetails::g_wnd = m_wnd;
	Refresh();
}

CaretFlag::~CaretFlag() {
	CaretFlagDetails::g_wnd = nullptr;
	Unhook();
	m_probe.Stop();
	if (m_wnd) DestroyWindow(m_wnd);
	s_inst = nullptr;
}

int CaretFlag::ClampX(int x, const RECT& bbox, const RECT& work) {
	const int minX = work.left - bbox.left;
	const int maxX = work.right - bbox.right;
	if (minX > maxX) return minX;
	return std::clamp(x, minX, maxX);
}

bool CaretFlag::ShouldBrief(const ProgramConfig& cfg, FlagShowReason reason) {
	switch (reason) {
	case FlagShowReason::Layout: return cfg.brief_on_layout;
	case FlagShowReason::Window: return cfg.brief_on_window;
	case FlagShowReason::Field: return cfg.brief_on_field;
	case FlagShowReason::Click: return cfg.brief_on_click;
	case FlagShowReason::TypingPause: return true;
	}
	return true;
}

bool CaretFlag::HiddenByPrimary(const ProgramConfig& cfg, HKL lay, bool capsShown) {
	return cfg.flag_hide_primary && !capsShown && cfg.IsPrimaryLayout(lay);
}

void CaretFlag::OnLayout(HKL lay) {
	if (lay == 0) {
		Refresh();
		return;
	}
	if (conf_get_unsafe()->caret_flag == 3) {
		m_pauseReady = true;
		if (m_wnd) KillTimer(m_wnd, TimerPause);
	}
	Poke(0);
}

void CaretFlag::Refresh() {
	m_imgKey.clear();
	m_excludedPid = 0; // список "Не работать в приложениях" мог смениться
	m_excludedPid2 = 0;
	m_report.clear();
	{
		auto cfg = conf_get_unsafe();
		const auto folder = PathUtils::GetPath_folder_noLower2() / L"Flags" / StrUtils::Convert(cfg->caret_flag_set);
		const char* modeName = cfg->caret_flag == 1 ? "always"
			: cfg->caret_flag == 2 ? "for a moment"
			: cfg->caret_flag == 3 ? "on typing pause" : "off";
		LOG_ANY("caret flag: settings - {} (caret_flag {}), look {}{}, size {}, place {}, opacity {}, pause {} ms, hide_primary {}",
			modeName, cfg->caret_flag,
			cfg->caret_flag_set, LetterIcons::Is(cfg->caret_flag_set) || std::filesystem::is_directory(folder) ? "" : " (no such folder)",
			cfg->caret_flag_size, cfg->caret_flag_place, cfg->caret_flag_opacity, cfg->caret_flag_pause_ms, cfg->flag_hide_primary);
	}
	int mode = conf_get_unsafe()->caret_flag;
	if (mode == 0) {
		Unhook();
		Hide();
		return;
	}
	m_pauseReady = true;
	if (m_wnd) KillTimer(m_wnd, TimerPause);
	if (!m_hookSys) {
		auto flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
		m_hookSys = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MINIMIZEEND, nullptr, OnEvent, 0, 0, flags);
		m_hookFocus = SetWinEventHook(EVENT_OBJECT_FOCUS, EVENT_OBJECT_FOCUS, nullptr, OnEvent, 0, 0, flags);
		IFW_LOG(m_hookSys && m_hookFocus);
	}
	Brief(FlagShowReason::Layout);
	EventPoke(0);
}

bool CaretFlag::Excluded(DWORD pid1, DWORD pid2) {
	if (pid1 != m_excludedPid || pid2 != m_excludedPid2) {
		m_excludedPid = pid1;
		m_excludedPid2 = pid2;
		auto cfg = conf_get_unsafe();
		auto check = [&](DWORD p, std::wstring& outName) {
			if (!p) return false;
			std::wstring path, name;
			if (Utils::GetProcLowerNameByPid(p, path, name) != TStatus::SW_ERR_SUCCESS || name.empty()) return false;
			outName = name;
			return cfg->disableInPrograms.contains(name) || cfg->disableInPrograms.contains(path) || RemoteDesktop::IsClient(name);
		};
		std::wstring name1, name2;
		const bool ex1 = check(pid1, name1);
		const bool ex2 = (pid2 && pid2 != pid1) ? check(pid2, name2) : false;
		m_excluded = ex1 || ex2;
		m_excludedName = ex2 && !ex1 ? name2 : (!name1.empty() ? name1 : (!name2.empty() ? name2 : L"?"));
	}
	return m_excluded;
}

void CaretFlag::Report(const std::string& key, const std::string& detail) {
	if (key == m_report) return;
	m_report = key;
	LOG_ANY("caret flag: {}{}", LogPlain(key), LogPlain(detail)); // программы, классы окон, координаты, причины
}

std::string CaretFlag::Where(HWND fg) {
	wchar_t cls[96]{};
	if (fg) GetClassNameW(fg, cls, (int)std::size(cls));
	const std::wstring name = fg == m_excludedFg ? m_excludedName : L"?";
	return std::format(" in {} [{}]", StrUtils::Convert(name), StrUtils::Convert(std::wstring(cls)));
}

void CaretFlag::HideBecause(const char* why, HWND fg) {
	if (Reporting()) Report(std::string("hidden - ") + why + (fg ? Where(fg) : std::string()));
	Hide();
}

void CaretFlag::Poke(UINT delay) {
	SetTimer(m_wnd, TimerUpdate, delay, nullptr);
}

void CaretFlag::EventPoke(UINT delay) {
	m_eventPoked = true;
	Poke(delay);
}

void CaretFlag::Brief(FlagShowReason reason) {
	auto cfg = conf_get_unsafe();
	if (cfg->caret_flag != 2) return;
	if (!ShouldBrief(*cfg, reason)) return;
	UINT ms = (UINT)std::clamp(cfg->caret_flag_brief_ms, 300, 60000);
	m_showUntil = GetTickCount64() + ms;
	SetTimer(m_wnd, TimerBrief, ms + 100, nullptr);
}

void CaretFlag::OnTypingKey() {
	auto cfg = conf_get_unsafe();
	if (cfg->caret_flag != 3) return;
	m_pauseReady = false;
	Hide();
	const UINT ms = (UINT)std::clamp(cfg->caret_flag_pause_ms, 500, 2000);
	if (m_wnd) SetTimer(m_wnd, TimerPause, ms, nullptr);
}

void CaretFlag::OnPauseElapsed() {
	m_pauseReady = true;
	if (m_wnd) EventPoke(0);
}

void CaretFlag::Hide() {
	if (m_visible) {
		ShowWindow(m_wnd, SW_HIDE);
		m_visible = false;
	}
	m_shownFg = nullptr;
}

void CaretFlag::Unhook() {
	for (auto h : { m_hookSys, m_hookFocus }) if (h) UnhookWinEvent(h);
	m_hookSys = m_hookFocus = nullptr;
	m_hookedFg = nullptr;
	HookProcess(0, 0);
}

void CaretFlag::HookProcess(DWORD pid1, DWORD pid2) {
	if (pid2 == pid1) pid2 = 0;
	if (pid1 == m_hookedPid1 && pid2 == m_hookedPid2) return;
	for (auto h : m_procHooks) UnhookWinEvent(h);
	m_procHooks.clear();
	m_hookedPid1 = pid1;
	m_hookedPid2 = pid2;
	auto flags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
	auto add = [&](DWORD p) {
		if (!p) return;
		for (auto [from, to] : { std::pair{ EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE },
								 std::pair{ EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE },
								 std::pair{ EVENT_OBJECT_TEXTSELECTIONCHANGED, EVENT_OBJECT_TEXTSELECTIONCHANGED } }) {
			if (auto h = SetWinEventHook(from, to, nullptr, OnEvent, p, 0, flags)) m_procHooks.push_back(h);
		}
	};
	add(pid1);
	add(pid2);
}

void CALLBACK CaretFlag::OnEvent(HWINEVENTHOOK, DWORD event, HWND, LONG idObject, LONG, DWORD, DWORD) {
	auto* self = s_inst;
	if (!self) return;
	switch (event) {
	case EVENT_SYSTEM_FOREGROUND:
	case EVENT_OBJECT_FOCUS:
		if (event == EVENT_SYSTEM_FOREGROUND) CaretMark(); // где каретка нового окна сейчас (CaretMoved)
		self->Brief(event == EVENT_SYSTEM_FOREGROUND ? FlagShowReason::Window : FlagShowReason::Field);
		if (conf_get_unsafe()->caret_flag == 3 && event == EVENT_SYSTEM_FOREGROUND) {
			self->m_pauseReady = true;
			if (self->m_wnd) KillTimer(self->m_wnd, TimerPause);
		}
		self->EventPoke(event == EVENT_SYSTEM_FOREGROUND ? 80 : 40);
		return;
	case EVENT_SYSTEM_MOVESIZESTART:
	case EVENT_SYSTEM_MINIMIZESTART:
	case EVENT_SYSTEM_MENUSTART:
	case EVENT_SYSTEM_MENUPOPUPSTART:
	case EVENT_SYSTEM_SWITCHSTART:
		self->Hide();
		return;
	case EVENT_SYSTEM_MOVESIZEEND:
	case EVENT_SYSTEM_MINIMIZEEND:
	case EVENT_SYSTEM_MENUEND:
	case EVENT_SYSTEM_MENUPOPUPEND:
	case EVENT_SYSTEM_SWITCHEND:
	case EVENT_SYSTEM_SCROLLINGEND:
		self->EventPoke(80);
		return;
	case EVENT_OBJECT_SHOW:
	case EVENT_OBJECT_HIDE:
	case EVENT_OBJECT_LOCATIONCHANGE:
		if (idObject == OBJID_CARET) self->EventPoke(30);
		return;
	case EVENT_OBJECT_TEXTSELECTIONCHANGED:
		self->EventPoke(30);
		return;
	}
}

LRESULT CALLBACK CaretFlag::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	auto* self = s_inst;
	if (self && hwnd == self->m_wnd) {
		switch (msg) {
		case CaretFlagDetails::WM_Poke: {
			const auto reason = (CaretFlagDetails::PokeReason)lParam;
			if (reason == CaretFlagDetails::PokeTypingKey && conf_get_unsafe()->caret_flag == 3) {
				self->OnTypingKey();
				return 0;
			}
			if (reason == CaretFlagDetails::PokeClick) {
				self->Brief(FlagShowReason::Click);
				SetTimer(hwnd, TimerRecheck, 350, nullptr);
			} else if (reason == CaretFlagDetails::PokeLayoutOrCaps) {
				self->Brief(FlagShowReason::Layout);
				if (conf_get_unsafe()->caret_flag == 3) {
					self->m_pauseReady = true;
					KillTimer(hwnd, TimerPause);
				}
			}
			self->Poke((UINT)wParam);
			return 0;
		}
		case WM_TIMER:
			KillTimer(hwnd, wParam);
			if (wParam == TimerPause) {
				self->OnPauseElapsed();
			} else if (wParam == TimerUpdate || wParam == TimerBrief || wParam == TimerRecheck) {
				self->Update();
			}
			return 0;
		case CaretFlagDetails::WM_ProbeDone:
			self->OnProbe();
			return 0;
		case WM_DISPLAYCHANGE:
			self->EventPoke(200);
			return 0;
		case WM_DPICHANGED:
			return 0; // размер окна ставим сами
		case WM_MOUSEACTIVATE:
			return MA_NOACTIVATE;
		}
	}
	return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool CaretFlag::IsClass(HWND hwnd, std::initializer_list<const wchar_t*> names) {
	wchar_t cls[128]{};
	if (!hwnd || !GetClassNameW(hwnd, cls, (int)std::size(cls))) return false;
	for (auto n : names) if (wcscmp(cls, n) == 0) return true;
	return false;
}

bool CaretFlag::Browser(HWND fg, HWND focus) {
	wchar_t cls[128]{};
	HWND w = focus ? focus : fg;
	if (!w || !GetClassNameW(w, cls, (int)std::size(cls))) return false;
	const std::wstring_view c = cls;
	return c == L"MozillaWindowClass" || c == L"Chrome_RenderWidgetHostHWND" ||
		(c.starts_with(L"Chrome_") && c.find(L"WidgetWin") != std::wstring_view::npos);
}

bool CaretFlag::Qt(HWND fg) {
	wchar_t cls[128]{};
	if (!fg || !GetClassNameW(fg, cls, (int)std::size(cls))) return false;
	const std::wstring_view c = cls;
	return c.starts_with(L"Qt") && c.find(L"QWindow") != std::wstring_view::npos;
}

bool CaretFlag::ReadOnlyEdit(HWND w) {
	wchar_t cls[128]{};
	if (!w || !GetClassNameW(w, cls, (int)std::size(cls))) return false;
	std::wstring c = cls;
	CharLowerBuffW(c.data(), (DWORD)c.size());
	const bool edit = c == L"edit" || c.starts_with(L"richedit") || c.starts_with(L"windowsforms10.edit") ||
		c.starts_with(L"windowsforms10.richedit") || c == L"tedit" || c == L"tmemo" || c == L"trichedit";
	return edit && (GetWindowLongW(w, GWL_STYLE) & ES_READONLY);
}

bool CaretFlag::CaretMoved(const GUITHREADINFO& gti) {
	std::lock_guard lock(CaretFlagDetails::g_markMtx);
	const auto& m = CaretFlagDetails::g_mark;
	return m.wnd != gti.hwndCaret || !EqualRect(&m.rc, &gti.rcCaret);
}

bool CaretFlag::UiaFirst(HWND fg, HWND focus) {
	return UiaOnly(fg) || IsClass(fg, { L"ApplicationFrameWindow" }) ||
		IsClass(focus, { L"Windows.UI.Core.CoreWindow", L"Microsoft.UI.Content.DesktopChildSiteBridge",
			L"Windows.UI.Input.InputSite.WindowClass" });
}

const char* CaretFlag::IsFullscreen(HWND fg) {
	QUERY_USER_NOTIFICATION_STATE st{};
	if (SUCCEEDED(SHQueryUserNotificationState(&st))) {
		if (st == QUNS_RUNNING_D3D_FULL_SCREEN) return "full screen: Windows says Direct3D full screen (QUNS_RUNNING_D3D_FULL_SCREEN)";
		if (st == QUNS_PRESENTATION_MODE) return "full screen: Windows says presentation mode (QUNS_PRESENTATION_MODE)";
	}
	if (IsClass(fg, { L"Progman", L"WorkerW" })) return nullptr;
	RECT wr{};
	MONITORINFO mi = { sizeof(mi) };
	if (!GetWindowRect(fg, &wr) || !GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi)) return nullptr;
	const bool covers = wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top && wr.right >= mi.rcMonitor.right &&
		wr.bottom >= mi.rcMonitor.bottom && !(GetWindowLongW(fg, GWL_STYLE) & WS_CAPTION);
	return covers ? "full screen: the window covers the whole screen, no title bar" : nullptr;
}

bool CaretFlag::SystemCaret(const GUITHREADINFO& gti, RECT& out) {
	HWND w = gti.hwndCaret;
	// 2x2 - не каретка текста (Telegram ставит такую над строкой, Msaa): дальше - MSAA, UI Automation.
	if (!w || gti.rcCaret.bottom - gti.rcCaret.top < 4) return false;
	POINT a{ gti.rcCaret.left, gti.rcCaret.top };
	POINT b{ gti.rcCaret.left, gti.rcCaret.bottom };
	RECT logical{}, physical{};
	auto old = SetThreadDpiAwarenessContext(GetWindowDpiAwarenessContext(w));
	bool ok = ClientToScreen(w, &a) && ClientToScreen(w, &b) && GetWindowRect(w, &logical);
	SetThreadDpiAwarenessContext(old);
	auto ctx = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	ok = ok && GetWindowRect(w, &physical);
	SetThreadDpiAwarenessContext(ctx);
	if (!ok) return false;
	auto map = [](LONG v, LONG logFrom, LONG logTo, LONG physFrom, LONG physTo) {
		LONG len = logTo - logFrom;
		return len > 0 ? physFrom + (LONG)std::lround(double(v - logFrom) * (physTo - physFrom) / len) : v;
	};
	LONG x = map(a.x, logical.left, logical.right, physical.left, physical.right);
	LONG top = map(a.y, logical.top, logical.bottom, physical.top, physical.bottom);
	LONG bottom = map(b.y, logical.top, logical.bottom, physical.top, physical.bottom);
	out = { x, top, x + 1, bottom };
	return out.bottom > out.top;
}

void CaretFlag::Update() {
	const bool eventDriven = std::exchange(m_eventPoked, false);
	auto cfg = conf_get_unsafe();
	// Свой набор и своё "не показывать": значок в трее (скрыт, значок приложения) флаг у курсора не прячет (до
	// 07.10.2026 прятал - форум: "отключение значка в трее отключает значок у курсора").
	int mode = cfg->caret_flag;
	if (mode == 0) return HideBecause("off in the settings");
	HWND fg = GetForegroundWindow();
	if (!fg) return HideBecause("no window in front");

	DWORD pid = 0;
	DWORD tid = GetWindowThreadProcessId(fg, &pid);
	const auto focused = Utils::GetFocusedWndInfo();
	// У WebView2 (Teams, Copilot) и UWP окно в фокусе принадлежит дочернему процессу (msedgewebview2.exe /
	// приложение Магазина), отличному от главного окна fg (GitHub #10).
	const bool focusInFg = focused.hwnd_top && (focused.hwnd_top == fg || GetAncestor(focused.hwnd_top, GA_ROOT) == fg);
	const DWORD focusTid = focusInFg && focused.threadid_top ? focused.threadid_top : tid;
	const DWORD focusPid = focusInFg && focused.pid_top ? focused.pid_top : pid;
	if (fg != m_hookedFg) {
		m_hookedFg = fg;
		HookProcess(pid, focusPid);
	}
	else if (focusPid != pid && focusPid != m_hookedPid2) {
		HookProcess(pid, focusPid);
	}
	m_excludedFg = fg;
	if (Excluded(focused.pid_top ? focused.pid_top : pid, pid))
		return HideBecause("an app of \"Don't work in apps\" or a remote desktop", fg);
	if (const char* full = IsFullscreen(fg)) return HideBecause(full, fg);

	// Раскладка сменилась - в режиме "ненадолго" это повод показаться (если brief_on_layout включен),
	// а в режиме "при паузе в наборе" показываем сразу.
	HKL lay = focused.lay;
	if (lay && lay != m_lay) {
		if (m_lay) {
			Brief(FlagShowReason::Layout);
			if (mode == 3) {
				m_pauseReady = true;
				if (m_wnd) KillTimer(m_wnd, TimerPause);
			}
		}
		m_lay = lay;
	}
	if (mode == 2 && GetTickCount64() > m_showUntil) return HideBecause("for a moment: the time is over", fg);
	if (mode == 3 && !m_pauseReady) return HideBecause("typing pause: waiting for pause", fg);
	if (HiddenByPrimary(*cfg, m_lay, IconMgr::CapsShown())) return HideBecause("primary layout (hidden in settings)", fg);

	GUITHREADINFO gti = { sizeof(gti) };
	if (!GetGUIThreadInfo(focusTid, &gti) && (focusTid == tid || !GetGUIThreadInfo(tid, &gti)))
		return HideBecause("no thread info (GetGUIThreadInfo)", fg);
	if (gti.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE | GUI_INMOVESIZE))
		return HideBecause("a menu is open or the window is being moved", fg);

	if (!std::exchange(m_retrying, false)) m_retry = 0;
	RECT caret{};
	HWND focus = gti.hwndFocus ? gti.hwndFocus : (focusInFg ? focused.hwnd_top : fg);
	const bool uiaFirst = UiaFirst(fg, focus);
	const bool browser = Browser(fg, focus);
	const bool qt = !browser && Qt(fg);
	const bool system = !uiaFirst && SystemCaret(gti, caret);
	if (system && !browser && !qt) {
		++m_seq; // ответ потока, если он ещё идёт, уже не нужен
		if (ReadOnlyEdit(gti.hwndCaret)) return HideBecause("a read-only text field (ES_READONLY)", fg);
		return Place(fg, caret, "caret");
	}
	if (UiaOnly(fg) && CaretMoved(gti) && SystemCaret(gti, caret)) {
		++m_seq;
		return Place(fg, caret, "caret, moved after the click");
	}
	// Остальное - в потоке CaretProbe; пока ждём, флажок остаётся, только если окно то же.
	if (!eventDriven && !browser && !qt && focus == m_noCaretFocus) return HideBecause("no caret in this window, found before", fg);
	if (fg != m_shownFg) Hide();
	m_askedFg = fg;
	m_askedFocus = focus;
	m_askedBrowser = browser;
	m_askedQt = qt;
	m_probe.Ask({ ++m_seq, fg, focus, pid, focusPid, uiaFirst, browser, system, caret, UiaOnly(fg), qt });
}

void CaretFlag::OnProbe() {
	auto res = m_probe.Take();
	if (res.seq != m_seq || GetForegroundWindow() != m_askedFg) return; // устарел
	const bool browser = m_askedBrowser || res.browser;
	if (res.elPid && m_askedFg == m_hookedFg && res.elPid != m_hookedPid1 && res.elPid != m_hookedPid2)
		HookProcess(m_hookedPid1, res.elPid);
	m_noCaretFocus = res.ok || browser || m_askedQt ? nullptr : m_askedFocus;
	if (browser && res.detail != m_lastDetail) {
		LOG_ANY("caret flag: {}", LogPlain(res.detail));
		m_lastDetail = res.detail;
	}
	if (!res.ok) {
		const char* why = *res.how ? res.how : "no caret (system caret, MSAA, UI Automation)";
		// Браузер: и что он сказал о фокусе - строка выше бывает только при смене и в отчёт, начатый позже, не попадала
		// (Firefox 158, отчёт 19.10.2026: "not a text field" - и ничего о поле).
		if (Reporting())
			Report(std::string("hidden - ") + why + Where(m_askedFg), browser ? " | " + res.detail : std::string());
		// Браузер: поле могло ещё ехать на место (открывается с анимацией), а Chromium - только включать
		// специальные возможности. Ещё две попытки.
		if (browser && m_retry < 2) {
			m_retry++;
			m_retrying = true;
			EventPoke(m_retry == 1 ? 200 : 600);
		}
		Hide();
		return;
	}
	Place(m_askedFg, res.rc, res.how);
}

bool CaretFlag::PrepareImage(int px, std::string& why) {
	if (!m_lay) {
		why = "the layout is not known";
		return false;
	}
	bool gray = !g_enabled.IsEnabled();
	auto id = Utils::GetNameForHKL_simple(m_lay);
	auto cfg = conf_get_unsafe();
	const int opacity = std::clamp(cfg->caret_flag_opacity, 10, 100);
	const uint32_t fill = IconMgr::BadgeFill(m_lay); // цвет плашки и CapsLock - тоже в ключе: сменились - картинка новая
	const bool caps = IconMgr::CapsShown();
	auto key = std::format(L"{}|{}|{}|{}|{}|{}|{:06x}|{}", id, px, gray, StrUtils::Convert(cfg->caret_flag_set),
	                       cfg->useBritishFlag, opacity, fill, caps);
	if (key == m_imgKey) return true;
	auto img = IconMgr::Inst().GetImage(id.c_str(), px, gray, {}, fill, caps);
	if (!img || !img->IsOk()) {
		why = std::format("no flag picture for {} ({})", StrUtils::Convert(std::wstring(id)), cfg->caret_flag_set);
		return false;
	}

	int w = img->width, h = img->height;
	BITMAPINFO bi{};
	bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
	void* bits = nullptr;
	HDC screen = GetDC(nullptr);
	HDC mem = CreateCompatibleDC(screen);
	HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
	if (!bmp) {
		DeleteDC(mem);
		ReleaseDC(nullptr, screen);
		why = "no memory for the picture (CreateDIBSection)";
		return false;
	}
	// RGBA -> BGRA с умноженной на альфу яркостью (так хочет UpdateLayeredWindow); заодно видимая часть.
	RECT bbox{ w, h, 0, 0 };
	auto* src = img->data;
	auto* dst = (unsigned char*)bits;
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++, src += 4, dst += 4) {
			unsigned a = src[3];
			dst[0] = (unsigned char)(src[2] * a / 255);
			dst[1] = (unsigned char)(src[1] * a / 255);
			dst[2] = (unsigned char)(src[0] * a / 255);
			dst[3] = (unsigned char)a;
			if (a > 40) {
				bbox.left = std::min<LONG>(bbox.left, x);
				bbox.top = std::min<LONG>(bbox.top, y);
				bbox.right = std::max<LONG>(bbox.right, x + 1);
				bbox.bottom = std::max<LONG>(bbox.bottom, y + 1);
			}
		}
	}
	if (bbox.right <= bbox.left) bbox = { 0, 0, w, h };
	auto old = SelectObject(mem, bmp);
	SIZE size{ w, h };
	POINT zero{};
	BLENDFUNCTION bf{ AC_SRC_OVER, 0, (BYTE)(opacity * 255 / 100), AC_SRC_ALPHA };
	bool ok = UpdateLayeredWindow(m_wnd, screen, nullptr, &size, mem, &zero, 0, &bf, ULW_ALPHA);
	IFW_LOG(ok);
	SelectObject(mem, old);
	DeleteObject(bmp);
	DeleteDC(mem);
	ReleaseDC(nullptr, screen);
	if (!ok) {
		why = std::format("the flag window did not take the picture (UpdateLayeredWindow, error {})", GetLastError());
		return false;
	}
	m_imgKey = key;
	m_bbox = bbox;
	return true;
}

void CaretFlag::Place(HWND fg, const RECT& caret, const char* how) {
	// Каретка за пределами окна (прокрутили, устарела) - флажка нет.
	RECT wr{};
	if (!GetWindowRect(fg, &wr) || caret.left < wr.left - 4 || caret.left > wr.right + 4 || caret.top < wr.top - 4 ||
		caret.bottom > wr.bottom + 4) {
		if (Reporting()) Report(std::string("hidden - the caret (") + how + ") is outside its window" + Where(fg),
			std::format(": caret ({},{})-({},{}), window ({},{})-({},{})", caret.left, caret.top, caret.right, caret.bottom,
				wr.left, wr.top, wr.right, wr.bottom));
		return Hide();
	}
	HMONITOR mon = MonitorFromPoint({ caret.left, caret.top }, MONITOR_DEFAULTTONEAREST);
	UINT dpiX = 96, dpiY = 96;
	GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
	int px = MulDiv(std::clamp(conf_get_unsafe()->caret_flag_size, 12, 64), dpiX, 96);
	std::string noPicture;
	if (!PrepareImage(px, noPicture)) {
		if (Reporting()) Report("hidden - " + noPicture + Where(fg));
		return Hide();
	}

	// Под кареткой (или над ней - caret_flag_place), левым краем у неё. Не помещается у края рабочей
	// области - с другой стороны строки; по X зажат в пределах рабочей области монитора.
	int s = std::max(1, MulDiv(1, dpiX, 96));
	int x = caret.left - m_bbox.left;
	int below = caret.bottom + 2 * s - m_bbox.top;
	int above = caret.top - 2 * s - m_bbox.bottom;
	bool wantAbove = conf_get_unsafe()->caret_flag_place == 1;
	int y = wantAbove ? above : below;
	MONITORINFO mi = { sizeof(mi) };
	if (MonitorFromPoint({ caret.left, caret.top }, MONITOR_DEFAULTTONULL) && GetMonitorInfoW(mon, &mi)) {
		if (wantAbove && above + m_bbox.top < mi.rcWork.top) y = below;
		if (!wantAbove && below + m_bbox.bottom > mi.rcWork.bottom) y = above;
		x = ClampX(x, m_bbox, mi.rcWork);
	}
	SetWindowPos(m_wnd, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
	if (Reporting()) Report(std::string("shown (") + how + ")" + Where(fg), std::format(": caret ({},{})-({},{}), flag at ({},{}), {} px, visible {}",
		caret.left, caret.top, caret.right, caret.bottom, x, y, px, IsWindowVisible(m_wnd) != FALSE));
	m_visible = true;
	m_shownFg = fg;
	if (conf_get_unsafe()->caret_flag == 2) {
		const ULONGLONG now = GetTickCount64();
		const ULONGLONG left = m_showUntil > now ? m_showUntil - now : 0;
		SetTimer(m_wnd, TimerBrief, (UINT)left + 20, nullptr);
	}
}
