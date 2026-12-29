// Checks the caret flag (src\CaretFlag.h) without the keyboard and without anything the user could see:
// windows of its own with an edit control holding the caret, never activated (whatever the user is doing
// keeps the focus). MSAA and UI Automation only tell about text on a screen, so for them the window is on
// the screen, but fully transparent and below all the others; the flag itself is placed off every monitor.
// Built and run by tools\test_caret.cmd against the engine's headers and object files.
#include "precompl.h"
#include "globals.h"
#include "KeyHold.h"
#include "CaretFlag.h"
#include "LayoutSound.h"
#include "Translit.h"
#include "json.hpp"
#include "WordStart.h"
#include "TwoCaps.h"
#include "AutoSwitch.h"
#include "FinalPath.h"
#include "CapsLockOff.h"
#include <cstdio>

namespace {
int failed = 0;

void Check(const std::string& what, bool ok, const std::string& detail = {}) {
	if (!ok) failed++;
	std::printf("%s %-52s %s\n", ok ? "ok  " : "FAIL", what.c_str(), detail.c_str());
}

std::string R(const RECT& r) { return std::format("({},{})-({},{})", r.left, r.top, r.right, r.bottom); }

LRESULT CALLBACK TopProc(HWND h, UINT m, WPARAM w, LPARAM l) { return DefWindowProcW(h, m, w, l); }

// A window with an edit control, on a thread of its own (as another program would be), "hello world"
// with the caret after "hello".
struct TestWindow {
	HWND top = nullptr;
	HWND edit = nullptr;
	DWORD tid = 0;
	RECT logicalWindow{};   // as the window itself sees it
	POINT logicalCaret{};
	std::thread th;
	int caretAt = 5;      // after "hello"; 11 - at the end; -1 - an empty field
	std::atomic<bool> ready{ false };

	// onScreen: transparent, at (120, 120) below every window; else far right and down, off every monitor.
	// rich: a RichEdit (it has UI Automation's text pattern of its own; a plain EDIT has none).
	void Start(bool unaware, bool onScreen, bool rich = false) {
		ready = false;
		th = std::thread([this, unaware, onScreen, rich] {
			if (unaware) SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE);
			tid = GetCurrentThreadId();
			WNDCLASSW wc{};
			wc.lpfnWndProc = TopProc;
			wc.hInstance = GetModuleHandle(nullptr);
			wc.lpszClassName = L"CaretFlagTest";
			RegisterClassW(&wc);
			int pos = onScreen ? 120 : 20000;
			top = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, wc.lpszClassName,
				L"caret test", WS_POPUP | WS_BORDER, pos, pos, 500, 200, nullptr, nullptr, wc.hInstance, nullptr);
			SetLayeredWindowAttributes(top, 0, 0, LWA_ALPHA);
			if (rich) LoadLibraryW(L"Msftedit.dll");
			edit = CreateWindowExW(0, rich ? L"RICHEDIT50W" : L"EDIT", caretAt < 0 ? L"" : L"hello world", WS_CHILD | WS_VISIBLE | ES_LEFT, 20, 30,
				400, 40, top, nullptr, wc.hInstance, nullptr);
			SetWindowPos(top, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
			SetFocus(edit);
			SendMessageW(edit, EM_SETSEL, std::max(caretAt, 0), std::max(caretAt, 0));
			GetWindowRect(top, &logicalWindow);
			GetCaretPos(&logicalCaret);
			ClientToScreen(edit, &logicalCaret);
			ready = true;
			MSG msg;
			while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
				TranslateMessage(&msg);
				DispatchMessageW(&msg);
			}
			DestroyWindow(top);
		});
		while (!ready) Sleep(10);
	}
	void Stop() {
		PostThreadMessageW(tid, WM_QUIT, 0, 0);
		th.join();
	}
};
}

// UI Automation does not use its proxies for windows of its own process: the edit for it lives in a second
// copy of this program ("--serve"), which prints the edit's handle and waits for its stdin to close.
int Serve(int caretAt) {
	TestWindow w;
	w.caretAt = caretAt;
	w.Start(false, true, true);
	std::printf("%llu\n", (unsigned long long)(ULONG_PTR)w.edit);
	std::fflush(stdout);
	char c;
	while (std::fread(&c, 1, 1, stdin) == 1) {}
	w.Stop();
	return 0;
}

struct Server {
	PROCESS_INFORMATION pi{};
	HANDLE in = nullptr;
	HWND edit = nullptr;
	bool Start(int caretAt) {
		SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
		HANDLE outR, outW, inR, inW;
		CreatePipe(&outR, &outW, &sa, 0);
		CreatePipe(&inR, &inW, &sa, 0);
		SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
		SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0);
		STARTUPINFOW si{ sizeof(si) };
		si.dwFlags = STARTF_USESTDHANDLES;
		si.hStdOutput = outW;
		si.hStdInput = inR;
		si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
		wchar_t exe[MAX_PATH];
		GetModuleFileNameW(nullptr, exe, MAX_PATH);
		std::wstring cmd = std::format(L"\"{}\" --serve {}", exe, caretAt);
		bool ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
		CloseHandle(outW);
		CloseHandle(inR);
		in = inW;
		char buf[64]{};
		DWORD got = 0;
		if (ok) ReadFile(outR, buf, sizeof(buf) - 1, &got, nullptr);
		CloseHandle(outR);
		edit = (HWND)(ULONG_PTR)std::strtoull(buf, nullptr, 10);
		return ok && edit;
	}
	void Stop() {
		if (in) CloseHandle(in);
		if (pi.hProcess) {
			WaitForSingleObject(pi.hProcess, 3000);
			CloseHandle(pi.hProcess);
			CloseHandle(pi.hThread);
		}
	}
};

// "--probe <hwnd>": what UI Automation tells about the caret of that window, step by step (no text, only
// the structure), for a program where the flag does not show.
int Probe(HWND hwnd) {
	CComPtr<IUIAutomation> uia;
	uia.CoCreateInstance(CLSID_CUIAutomation8);
	CComPtr<IUIAutomationElement> el;
	if (!uia || FAILED(uia->ElementFromHandle(hwnd, &el)) || !el) {
		std::printf("no element\n");
		return 1;
	}
	CComPtr<IUIAutomationTextPattern> tp;
	CComPtr<IUIAutomationTextPattern2> tp2;
	el->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&tp));
	el->GetCurrentPatternAs(UIA_TextPattern2Id, IID_PPV_ARGS(&tp2));
	BOOL focus = FALSE;
	el->get_CurrentHasKeyboardFocus(&focus);
	RECT box{};
	el->get_CurrentBoundingRectangle(&box);
	std::printf("text pattern %d, text pattern 2 %d, has focus %d, element %s\n", tp != nullptr, tp2 != nullptr, focus, R(box).c_str());
	auto rects = [](IUIAutomationTextRange* r, const char* what) {
		SAFEARRAY* sa = nullptr;
		HRESULT hr = r->GetBoundingRectangles(&sa);
		LONG lo = 0, hi = -1;
		if (sa) {
			SafeArrayGetLBound(sa, 1, &lo);
			SafeArrayGetUBound(sa, 1, &hi);
		}
		std::printf("  %-28s hr 0x%08lx, %ld numbers", what, hr, hi - lo + 1);
		double* d = nullptr;
		if (sa && hi - lo + 1 >= 4 && SUCCEEDED(SafeArrayAccessData(sa, (void**)&d))) {
			std::printf(" first (%.0f,%.0f %.0fx%.0f)", d[0], d[1], d[2], d[3]);
			SafeArrayUnaccessData(sa);
		}
		std::printf("\n");
		if (sa) SafeArrayDestroy(sa);
	};
	if (tp) {
		CComPtr<IUIAutomationTextRange> doc;
		tp->get_DocumentRange(&doc);
		if (doc) rects(doc, "document");
		CComPtr<IUIAutomationTextRangeArray> sel;
		int n = -1;
		HRESULT hs = tp->GetSelection(&sel);
		if (sel) sel->get_Length(&n);
		std::printf("  selection hr 0x%08lx, %d ranges\n", hs, n);
		CComPtr<IUIAutomationTextRange> r;
		if (sel && n > 0 && SUCCEEDED(sel->GetElement(0, &r)) && r) {
			rects(r, "selection");
			CComPtr<IUIAutomationTextRange> c;
			r->Clone(&c);
			c->MoveEndpointByRange(TextPatternRangeEndpoint_Start, c, TextPatternRangeEndpoint_End);
			rects(c, "selection end (empty)");
			CComPtr<IUIAutomationTextRange> ch;
			c->Clone(&ch);
			HRESULT he = ch->ExpandToEnclosingUnit(TextUnit_Character);
			std::printf("  expand to character hr 0x%08lx\n", he);
			rects(ch, "character after");
			CComPtr<IUIAutomationTextRange> pr;
			c->Clone(&pr);
			int moved = 0;
			HRESULT hm = pr->MoveEndpointByUnit(TextPatternRangeEndpoint_Start, TextUnit_Character, -1, &moved);
			std::printf("  move start back hr 0x%08lx, moved %d\n", hm, moved);
			rects(pr, "character before");
		}
	}
	RECT rc{};
	const bool found = CaretProbe::UiaCaret(el, rc);
	std::printf("CaretProbe::UiaCaret: %d %s\n", found, R(rc).c_str());
	return 0;
}

int main(int argc, char** argv) {
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); // as the engine's manifest
	if (argc > 2 && std::string(argv[1]) == "--probe") {
		CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		return Probe((HWND)(ULONG_PTR)std::strtoull(argv[2], nullptr, 0));
	}
	if (argc > 2 && std::string(argv[1]) == "--serve") return Serve(std::atoi(argv[2]));
	for (int i = 1; i < argc; ++i)
		if (std::string(argv[i]) == "--no-spellcheck") SpellCheck::g_disableForTests = true;
	CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	cfg_details::g_config = std::make_shared<ProgramConfig>();
	cfg_details::g_config.load()->caret_flag = 0; // no hooks: nothing reacts to the real foreground window

	CComPtr<IUIAutomation> uia;
	uia.CoCreateInstance(CLSID_CUIAutomation);

	// A read-only field of Windows (Edit, RichEdit) has a caret where one clicks, but nothing to type in (forum,
	// WinnyS, 08.11.2026, MVP Toolkit on WinForms): no flag there (ReadOnlyEdit).
	{
		LoadLibraryW(L"Msftedit.dll");
		for (const char* cls : { "Edit", "RICHEDIT50W" })
			for (bool ro : { false, true }) {
				const std::wstring wcls(cls, cls + strlen(cls));
				HWND e = CreateWindowExW(0, wcls.c_str(), L"text", WS_POPUP | (ro ? ES_READONLY : 0), 0, 0, 50, 20, nullptr,
				                         nullptr, GetModuleHandleW(nullptr), nullptr);
				Check(std::format("read-only field: {} {}", cls, ro ? "read-only - no flag" : "editable - flag"),
				      e && CaretFlag::ReadOnlyEdit(e) == ro);
				if (e) DestroyWindow(e);
			}
		HWND button = CreateWindowExW(0, L"Button", L"b", WS_POPUP | 0x0800, 0, 0, 50, 20, nullptr, nullptr,
		                              GetModuleHandleW(nullptr), nullptr);
		Check("read-only field: a button with the same style bit - not a field", button && !CaretFlag::ReadOnlyEdit(button));
		if (button) DestroyWindow(button);
	}

	CaretFlag flag;
	for (bool unaware : { false, true }) {
		TestWindow w;
		w.Start(unaware, true);
		const std::string kind = unaware ? "DPI-unaware: " : "DPI-aware:   ";

		GUITHREADINFO gti = { sizeof(gti) };
		GetGUIThreadInfo(w.tid, &gti);
		Check(kind + "the edit has the system caret", gti.hwndCaret == w.edit);

		// Where it must be, apart from CaretFlag's own way: on the main monitor (its corner is 0, 0) Windows
		// stretches a DPI-unaware window by the monitor's scale.
		RECT rc{};
		bool ok = CaretFlag::SystemCaret(gti, rc);
		HMONITOR mon = MonitorFromWindow(w.top, MONITOR_DEFAULTTONEAREST);
		MONITORINFO mi = { sizeof(mi) };
		GetMonitorInfoW(mon, &mi);
		UINT monDpi = 96, unused = 96;
		GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &monDpi, &unused);
		double scale = unaware ? monDpi / 96.0 : 1.0;
		LONG ex = mi.rcMonitor.left + std::lround((w.logicalCaret.x - mi.rcMonitor.left) * scale);
		LONG ey = mi.rcMonitor.top + std::lround((w.logicalCaret.y - mi.rcMonitor.top) * scale);
		Check(kind + std::format("system caret on screen (scale {:.2f})", scale),
			ok && std::abs(rc.left - ex) <= 2 && std::abs(rc.top - ey) <= 2, R(rc) + std::format(", want ({},{})", ex, ey));
		POINT lp = w.logicalCaret;
		LogicalToPhysicalPointForPerMonitorDPI(w.edit, &lp);
		std::printf("     (LogicalToPhysicalPointForPerMonitorDPI gives (%ld,%ld))\n", lp.x, lp.y);

		w.Stop();

		// The flag: Russian, next to the caret of a window off every monitor (nobody sees it).
		w.Start(unaware, false);
		GetGUIThreadInfo(w.tid, &gti);
		CaretFlag::SystemCaret(gti, rc);
		flag.SetTestLayout((HKL)(ULONG_PTR)0x04190419);
		flag.Place(w.top, rc, "test");
		RECT f{};
		GetWindowRect(flag.WindowHandle(), &f);
		UINT dpiX = 96, dpiY = 96;
		GetDpiForMonitor(MonitorFromPoint({ rc.left, rc.top }, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
		int s = std::max(1, MulDiv(1, dpiX, 96));
		Check(kind + "flag shown", IsWindowVisible(flag.WindowHandle()) != FALSE);
		Check(kind + std::format("flag picture {}x{} for {} dpi", f.right - f.left, f.bottom - f.top, dpiX),
			std::abs((f.right - f.left) - MulDiv(20, dpiX, 96)) <= 2);
		Check(kind + "flag under the caret, from its left edge",
			f.left + flag.VisibleBbox().left == rc.left && f.top + flag.VisibleBbox().top == rc.bottom + 2 * s,
			std::format("flag {} visible part {}", R(f), R(flag.VisibleBbox())));
		cfg_details::g_config.load()->caret_flag_place = 1;
		flag.Place(w.top, rc, "test");
		GetWindowRect(flag.WindowHandle(), &f);
		Check(kind + "\"above\": flag over the caret",
			f.left + flag.VisibleBbox().left == rc.left && f.top + flag.VisibleBbox().bottom == rc.top - 2 * s,
			std::format("flag {} visible part {}", R(f), R(flag.VisibleBbox())));
		cfg_details::g_config.load()->caret_flag_place = 0;
		flag.Hide();
		Check(kind + "flag hidden", !IsWindowVisible(flag.WindowHandle()));
		w.Stop();
	}

	// UI Automation, from another process as in real use. The edit has TextPattern only (no TextPattern2):
	// the caret is the empty selection, which has no rectangle - CaretProbe takes the next character's.
	// (MSAA OBJID_CARET of a window that is not in front says nothing, so it is only checked by hand: Chrome.)
	for (int at : { 5, 11, -1 }) {
	const std::string where = at == 11 ? "UIA, caret at the end: " : at < 0 ? "UIA, empty field:       " : "UIA, caret inside:     ";
	// An empty field has no character to measure: the caret is taken at the field's left edge.
	const LONG tolerance = at < 0 ? 10 : 3;
	Server srv;
	bool started = srv.Start(at);
	Check(where + "an edit in another process", started);
	if (started) {
		GUITHREADINFO gti = { sizeof(gti) };
		GetGUIThreadInfo(GetWindowThreadProcessId(srv.edit, nullptr), &gti);
		RECT rc{}, u{};
		bool sys = CaretFlag::SystemCaret(gti, rc);
		CComPtr<IUIAutomationElement> el;
		bool uok = uia && SUCCEEDED(uia->ElementFromHandle(srv.edit, &el)) && el && CaretProbe::UiaCaret(el, u);
		Check(where + "caret where the system caret is", sys && uok && std::abs(u.left - rc.left) <= tolerance &&
			std::abs(u.top - rc.top) <= tolerance, R(u) + ", system " + R(rc));
		if (!uok && el) {
			CComPtr<IUIAutomationTextPattern> tp;
			CComPtr<IUIAutomationTextPattern2> tp2;
			el->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&tp));
			el->GetCurrentPatternAs(UIA_TextPattern2Id, IID_PPV_ARGS(&tp2));
			BOOL off = FALSE;
			el->get_CurrentIsOffscreen(&off);
			CONTROLTYPEID type = 0;
			el->get_CurrentControlType(&type);
			std::printf("     text pattern %d, text pattern 2 %d, offscreen %d, control type %d\n", tp != nullptr,
				tp2 != nullptr, off, type);
			if (tp) {
				CComPtr<IUIAutomationTextRange> doc;
				tp->get_DocumentRange(&doc);
				RECT dr{};
				CComPtr<IUIAutomationTextRangeArray> sel;
				int n = -1;
				tp->GetSelection(&sel);
				if (sel) sel->get_Length(&n);
				std::printf("     document rect %d %s, selections %d\n", doc && CaretProbe::Rects(doc, dr), R(dr).c_str(), n);
			}
		}
		srv.Stop();
	}
	}

	// The tray icon and the flag at the cursor apart (07.10.2026): the old values of the settings file (Settings.h,
	// NormalizeFlags), and the flag's picture from its own look (caret_flag_set), whatever the tray shows.
	auto normal = [](const std::string& set, const char* caret) {
		ProgramConfig c;
		c.flagsSet = set;
		if (caret) c.caret_flag_set = caret;
		c.NormalizeFlags(caret != nullptr);
		return std::format("{} {} {}", c.flagsSet, c.tray_icon ? "shown" : "hidden", c.caret_flag_set);
	};
	for (auto [set, caret, want] : { std::tuple<const char*, const char*, const char*>
			{ "Nothing", nullptr, "Flagpack hidden Flagpack" },
			{ "Glossy", nullptr, "Flagpack shown Flagpack" },
			{ "LettersFramed", nullptr, "Letters shown Letters" },
			{ "Letters", nullptr, "Letters shown Letters" },
			{ "Application Icon", nullptr, "Application Icon shown Flagpack" },
			{ "Flagpack", "Letters", "Flagpack shown Letters" },
			{ "Letters", "Glossy", "Letters shown Flagpack" } }) {
		const auto got = normal(set, caret);
		Check(std::format("settings {} / {}: {}", set, caret ? caret : "-", want), got == want, got);
	}
	auto cfg = cfg_details::g_config.load(); // the same object: the test changes it in place
	cfg->flagsSet = ProgramConfig::showFlags_AppIcon;
	cfg->tray_icon = false;
	// The letters' badge at 20: 15 high by size, 14 drawn - the free rows above and below the letters are equal
	// (LetterIcons::Render, 1.5.18).
	for (auto [look, w, h] : { std::tuple<const char*, int, int>{ "Flagpack", 20, 20 }, { "Letters", 20, 14 } }) {
		cfg->caret_flag_set = look;
		auto img = IconMgr::Inst().GetImage(L"ru-RU", 20);
		Check(std::format("flag at the cursor, {} (tray: app icon, hidden)", look),
			img && img->IsOk() && img->width == w && img->height == h,
			img ? std::format("{}x{}", img->width, img->height) : std::string("no picture"));
	}

	// The badge's colour for each layout and the CapsLock stripe (the forum's vote, 28.10.2026; BadgeColor.h, 1.5.20).
	{
		Check("badge colour: none - dark", BadgeColor::Resolve("") == BadgeColor::kDark);
		Check("badge colour: #A33A3A", BadgeColor::Resolve("#A33A3A") == 0xa33a3a);
		Check("badge colour: spoilt - dark", BadgeColor::Resolve("#a33a3") == BadgeColor::kDark &&
			BadgeColor::Resolve("#a33a3g") == BadgeColor::kDark && BadgeColor::Resolve("red") == BadgeColor::kDark);
		uint32_t accent = 0;
		const bool hasAccent = BadgeColor::WindowsAccent(accent); // before Check: MSVC works out its arguments right to left
		Check("badge colour: Windows' accent", !hasAccent || BadgeColor::Resolve("windows") == accent,
			std::format("{} {:06x}", hasAccent, accent));
		for (auto [fill, white] : { std::pair<uint32_t, bool>{ BadgeColor::kDark, true }, { 0x6b6b6b, true }, { 0xdcdcdc, false },
				{ 0x2f5d9a, true }, { 0xa33a3a, true }, { 0xc99a06, false }, { 0x2e7d4f, true }, { 0x6b4fa0, true },
				{ 0x0078d4, true }, { 0xffd700, false } })
			Check(std::format("badge {:06x}: letters {}", fill, white ? "white" : "dark"),
				(BadgeColor::Letters(fill) == BadgeColor::kWhiteLetters) == white);
		auto at = [](const Images::Image& img, int x, int y) {
			const unsigned char* p = img->data + (y * img->width + x) * 4;
			return std::tuple<int, int, int, int>{ p[0], p[1], p[2], p[3] };
		};
		auto same = [](std::tuple<int, int, int, int> px, uint32_t rgb) {
			auto [r, g, b, a] = px;
			return a == 255 && std::abs(r - int(rgb >> 16 & 0xff)) <= 3 && std::abs(g - int(rgb >> 8 & 0xff)) <= 3 &&
				std::abs(b - int(rgb & 0xff)) <= 3;
		};
		auto show = [](std::tuple<int, int, int, int> px) {
			auto [r, g, b, a] = px;
			return std::format("{:02x}{:02x}{:02x} a{}", r, g, b, a);
		};
		cfg->caret_flag_set = "Letters";
		for (uint32_t fill : { BadgeColor::kDark, 0xa33a3au, 0xdcdcdcu }) {
			auto img = IconMgr::Inst().GetImage(L"ru-RU", 20, false, {}, fill);
			const bool ok = img && img->IsOk();
			// Left of the letters, in the middle of the height: the badge itself.
			Check(std::format("letters on a badge of {:06x}", fill), ok && same(at(img, 2, img->height / 2), fill),
				ok ? show(at(img, 2, img->height / 2)) : std::string("no picture"));
			// The letters: of the colour that shows better (white on the dark and the red, dark on the light).
			int lightest = 0, darkest = 255;
			for (int y = 0; ok && y < img->height; y++)
				for (int x = 0; x < img->width; x++) {
					auto [r, g, b, a] = at(img, x, y);
					if (a == 255) lightest = (std::max)(lightest, g), darkest = (std::min)(darkest, g);
				}
			const bool white = BadgeColor::Letters(fill) == BadgeColor::kWhiteLetters;
			Check(std::format("letters on {:06x}: {}", fill, white ? "white" : "dark"), white ? lightest > 240 : darkest < 60,
				std::format("lightest {}, darkest {}", lightest, darkest));
		}
		// CapsLock: a red arrow to the right of the badge or the flag (CapsArrow.h; the forum's vote, Dmitry, 29.10.2026 - 6):
		// the picture as tall, wider; to the width of the picture without CapsLock - the same points; then an empty column
		// and the arrow, its point at the top, its stem below; the badge, the waving flag (its shadow) and the flag alike.
		for (const char* set : { "Letters", "Waving", "Flagpack" }) {
			cfg->caret_flag_set = set;
			auto plain = IconMgr::Inst().GetImage(L"ru-RU", 20, false, {}, BadgeColor::kDark, false);
			auto img = IconMgr::Inst().GetImage(L"ru-RU", 20, false, {}, BadgeColor::kDark, true);
			const bool ok = plain && plain->IsOk() && img && img->IsOk();
			Check(std::format("CapsLock, {}: as tall, wider", set), ok && img->height == plain->height && img->width > plain->width,
				ok ? std::format("{}x{} -> {}x{}", plain->width, plain->height, img->width, img->height) : "no picture");
			if (!ok || img->height != plain->height) continue;
			// The flag itself (opaque) untouched; its right edge.
			bool whole = true;
			int right = -1, top = img->height, bottom = -1;
			for (int y = 0; y < plain->height; y++)
				for (int x = 0; x < plain->width; x++)
					if (std::get<3>(at(plain, x, y)) > 200) {
						whole = whole && at(img, x, y) == at(plain, x, y);
						right = (std::max)(right, x);
						top = (std::min)(top, y);
						bottom = (std::max)(bottom, y);
					}
			Check(std::format("CapsLock, {}: the flag untouched", set), whole && right >= 0);
			// The arrow: the red points right of the flag, past an empty column; its widest row (the head) above its stem.
			int first = -1, reds = 0, headRow = -1, headWidth = 0, stemWidth = 0, low = -1;
			for (int x = right + 1; x < img->width; x++)
				for (int y = 0; y < img->height; y++)
					if (same(at(img, x, y), CapsArrow::kRed)) {
						if (first < 0) first = x;
						reds++;
					}
			for (int y = 0; y < img->height; y++) {
				int n = 0;
				for (int x = right + 1; x < img->width; x++) n += same(at(img, x, y), CapsArrow::kRed);
				if (n > headWidth) headWidth = n, headRow = y;
				if (n) low = y, stemWidth = n;
			}
			Check(std::format("CapsLock, {}: a red arrow past a gap", set), first > right + 1 && reds > 20,
				std::format("flag to x {}, the arrow from x {}, {} red points", right, first, reds));
			Check(std::format("CapsLock, {}: the head above the stem, within the flag's height", set),
				headRow >= 0 && headRow < low && stemWidth < headWidth && stemWidth >= 2 && low <= bottom + 1 && headRow > top,
				std::format("head {} wide at row {}, stem {} wide down to row {}, flag rows {}-{}", headWidth, headRow,
				            stemWidth, low, top, bottom));
		}
		cfg->caret_flag_set = "Flagpack";
		// In the settings file: the colour of each layout, CapsLock on the flag (an old file without them reads as the
		// defaults: NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT in Settings.cpp).
		ProgramConfig c;
		c.flag_capslock = true;
		c.layouts_info.info = { { .layout = (HKL)0x4190419, .badge = "#a33a3a" }, { .layout = (HKL)0x4090409 } };
		std::stringstream ss;
		cfg_details::Save_conf_To_Stream(ss, c);
		const auto file = nlohmann::json::parse(ss.str());
		Check("settings file: flag_capslock", file.value("flag_capslock", false));
		Check("settings file: the badge of a layout", file["layouts_info"][0].value("badge", std::string()) == "#a33a3a" &&
			file["layouts_info"][1].value("badge", std::string("?")).empty(), file["layouts_info"].dump());

		// A layout Windows loads for a while and takes away (forum, WinnyS, 10.11.2026: United States-International, turned
		// off, came back on after an update): kept with its settings while it is away, back as it was (SyncLayoutsWith).
		const HKL ru = (HKL)0x4190419, us = (HKL)0x4090409, intl = (HKL)(ULONG_PTR)0xF0010409, de = (HKL)0x4070407;
		LayoutInfoList list;
		list.info = { { .layout = ru }, { .layout = us }, { .layout = intl, .enabled = false }, { .layout = de } };
		std::vector<LayoutInfo> away;
		const HKL without[] = { ru, us };
		const bool changed = SyncLayoutsWith(list, away, without, 2);
		Check("layouts: one Windows took away, turned off - kept away",
			changed && list.info.size() == 2 && away.size() == 1 && away[0].layout == intl && !away[0].enabled,
			std::format("{} in the list, {} away", list.info.size(), away.size()));
		const HKL with[] = { ru, us, intl, de };
		SyncLayoutsWith(list, away, with, 4);
		const auto* back = list.GetLayoutInfo(intl);
		Check("layouts: back in Windows - still off", back && !back->enabled && away.empty() && list.info.size() == 4,
			std::format("{} in the list, {} away", list.info.size(), away.size()));
		const auto* fresh = list.GetLayoutInfo(de);
		Check("layouts: nothing set up - back as a new one, on", fresh && fresh->enabled);
		Check("layouts: the same list - no change", !SyncLayoutsWith(list, away, with, 4));
		ProgramConfig a;
		a.layouts_away = { { .layout = intl, .enabled = false } };
		std::stringstream as;
		cfg_details::Save_conf_To_Stream(as, a);
		const auto afile = nlohmann::json::parse(as.str());
		Check("settings file: layouts_away", afile.contains("layouts_away") && afile["layouts_away"].size() == 1 &&
			!afile["layouts_away"][0].value("enabled", true), afile.value("layouts_away", nlohmann::json()).dump());
	}

	// An app of "Не работать в приложениях" (forum, 08.10.2026): no flag there. This test's own process stands for it.
	{
		std::wstring path, name;
		Utils::GetProcLowerNameByPid(GetCurrentProcessId(), path, name);
		const DWORD me = GetCurrentProcessId();
		flag.Refresh();
		Check("app not in the list: flag", !flag.Excluded(me), StrUtils::Convert(name));
		cfg->disableInPrograms.insert(name);
		Check("app in the list, cached until the settings change", !flag.Excluded(me));
		flag.Refresh();
		Check("app in the list by name: no flag", flag.Excluded(me));
		cfg->disableInPrograms = { path };
		flag.Refresh();
		Check("app in the list by path: no flag", flag.Excluded(me), StrUtils::Convert(path));
		cfg->disableInPrograms.clear();
		flag.Refresh();
	}

	// "Без автопереключения в приложениях" (08.10.2026): the list in the settings file and the app in front (whatever it
	// is - only its name is read).
	{
		ProgramConfig c;
		c.autoswitch_off = { L"Code.EXE" };
		c.NormalizePaths();
		std::stringstream ss;
		cfg_details::Save_conf_To_Stream(ss, c);
		const auto file = nlohmann::json::parse(ss.str());
		Check("autoswitch_off in the file, lower case", file.contains("autoswitch_off") &&
			file["autoswitch_off"].size() == 1 && file["autoswitch_off"][0] == "code.exe");
		std::wstring path, name;
		Utils::GetProcLowerNameByPid(Utils::GetFocusedWndInfo().pid_top, path, name);
		cfg->autoswitch_off.clear();
		Check("empty list: autoswitch in the app in front", !cfg->IsAutoSwitchOffTop());
		if (!name.empty()) {
			cfg->autoswitch_off = { name };
			Check("app in front in the list: no autoswitch", cfg->IsAutoSwitchOffTop(), StrUtils::Convert(name));
		}
		else {
			Check("app in front in the list: skipped (no foreground window)", true);
		}
		cfg->autoswitch_off.clear();
	}

	// The settings file in two lists of fields (1.5.14, review 18.10.2026: one NLOHMANN macro takes at most 63 fields):
	// every field of both is written, under its own name.
	{
		ProgramConfig c;
		c.isMonitorAdmin = !c.isMonitorAdmin; // the first list
		c.flagsSet = "Waving";
		c.mouse_flag_opacity = 40;            // the second
		c.caret_flag_brief_ms = 5000;
		std::stringstream ss;
		cfg_details::Save_conf_To_Stream(ss, c);
		const auto file = nlohmann::json::parse(ss.str());
		// 54 since 1.5.16: nine settings left from SimpleSwitcher were removed (theme, ui_skin, logLevel, separate_ext_mode,
		// treat_as_letters, fClipboardClearFormat, SkipLowLevelInjectKeys, ShowLangsInTrayMenu, ShowReminderInTrayMenu);
		// 62 since 1.7.0 Stage 3; 69 since 1.7.0 Stage 4 (caret_flag_pause_ms, brief_on_layout/window/field/click,
		// flag_hide_primary, flag_primary_layout) plus the hotkeys object.
		Check("settings file: 69 fields and the hotkeys", file.size() == 70, std::format("{}", file.size()));
		for (const char* gone : { "theme", "ui_skin", "logLevel", "separate_ext_mode", "treat_as_letters", "fClipboardClearFormat",
		                          "SkipLowLevelInjectKeys", "ShowLangsInTrayMenu", "ShowReminderInTrayMenu" })
			Check(std::format("settings file: no {}", gone), !file.contains(gone));
		Check("settings file: no hotkey to open the settings by default (Win + Shift was the Copilot key)",
			file["hotkeys"].value("hk_ShowMainWindow", std::string("?")).empty(), file["hotkeys"].dump());
		Check("settings file: fields of the first list", file.value("isMonitorAdmin", !c.isMonitorAdmin) == c.isMonitorAdmin &&
			file.value("flagsSet", std::string()) == "Waving");
		Check("settings file: fields of the second list", file.value("mouse_flag_opacity", 0) == 40 &&
			file.value("caret_flag_brief_ms", 0) == 5000 && file.contains("mouse_flag_set") && file.contains("mouse_flag"));
	}

	// ДВе ЗАглавные, English of three letters by the engine's real list of frequent words (WORDS_EN_COMMON from
	// src\data; the engine sets TwoCaps::KnownEnglish itself).
	{
		WordStart::impl::dataDir = GetFileAttributesW(L"src\\data\\words_en_common.txt") != INVALID_FILE_ATTRIBUTES
			? L"src\\data" : L"source\\SimpleSwitcher\\src\\data";
		for (auto [word, want] : { std::pair<const wchar_t*, bool>{ L"THe", true }, { L"WAs", true }, { L"TRy", true },
				{ L"MOd", true }, { L"SOb", true }, { L"MOb", true }, { L"NOd", true }, { L"SAd", true }, { L"PCs", false },
				{ L"IDs", false }, { L"CDs", false }, { L"TVs", false }, { L"GHz", false }, { L"MHz", false },
				// Two capitals and "s": a word only if it is one (WordWithS), not an abbreviation in the plural (08.10.2026).
				{ L"IPs", false }, { L"POs", false }, { L"OPs", false }, { L"AIs", false }, { L"APs", false }, { L"EPs", false },
				{ L"PJs", false }, { L"TAs", false }, { L"PAs", false }, { L"RAs", false }, { L"PBs", false }, { L"CPs", false },
				{ L"HAs", true }, { L"HIs", true }, { L"ITs", true }, { L"YEs", true }, { L"ТДж", false }, { L"ТПа", false } }) {
			const bool got = TwoCaps::KnownEnglish && TwoCaps::Matches(word, {});
			Check(std::format("two caps, real list: {} {}", StrUtils::Convert(std::wstring(word)), want ? "fixed" : "left"),
				got == want);
		}
	}

	// Words of the lists with signs at the edges ("C#", "C++") - whole, with the signs: not "c", which caught every "с".
	{
		const std::vector<std::wstring> csharp{ L"C#" }, cpp{ L"C++" }, privet{ L"привет" };
		Check("Always switch C#: a lone \"с\" is not switched", !AutoSwitch::Forced(L"с", L"c", csharp));
		Check("Always switch C#: \"С№\" is switched", AutoSwitch::Forced(L"С№", L"C#", csharp));
		Check("Always switch C#: \"С№,\" (a sign after it) is switched", AutoSwitch::Forced(L"С№,", L"C#?", csharp));
		Check("Never switch C++: a lone \"с\" is not excepted", !AutoSwitch::Excepted(L"с", L"c", cpp));
		Check("Never switch C++: \"C++\" is", AutoSwitch::Excepted(L"C++", L"С++", cpp));
		Check("Never switch C#: no prefix in the middle of a word", !AutoSwitch::ExceptedEarly(L"cc", L"сс", csharp));
		Check("Never switch привет: still by letters", AutoSwitch::Excepted(L"ghbdtn,", L"привет?", privet));
		// rc6: quotes and brackets around, several signs after, the dot of the entry optional.
		const std::vector<std::wstring> mr{ L"Mr." }, etc{ L"etc." };
		Check("Always switch C#: \"\\\"C#\\\"\" in quotes is switched", AutoSwitch::Forced(L"ЭС№Э", L"\"C#\"", csharp));
		Check("Always switch C#: \"(C#)\" in brackets is switched", AutoSwitch::Forced(L"(С№)", L"(C#)", csharp));
		Check("Always switch C#: \"C#'\" is switched", AutoSwitch::Forced(L"С№э", L"C#'", csharp));
		Check("Always switch C#: \"(с)\" is not", !AutoSwitch::Forced(L"(с)", L"(c)", csharp));
		Check("Never switch Mr.: \"Mr.,\" is excepted", AutoSwitch::Excepted(L"Ькюб", L"Mr.,", mr));
		Check("Never switch etc.: \"etc\" without the dot is excepted", AutoSwitch::Excepted(L"ection", L"etc", etc));
		Check("Never switch etc.: \"etc.,\" is excepted", AutoSwitch::Excepted(L"ection", L"etc.,", etc));
		Check("Never switch Mr.: \"mrs\" is not", !AutoSwitch::Excepted(L"ькы", L"mrs", mr));
	}

	// A number with dots and commas typed on keys that are letters in this layout (Maz, 11.10.2026): "1ю5ю3" - 1.5.3; not
	// "1/5/3" typed in English (a date, a fraction), not "5б" (a school class), not "1." alone.
	// Letters before the number (gutasiho, 11.10.2026): a version (v, ver, rc) - fixed too; a Russian abbreviation (п, рис) -
	// kept, the signs fixed; other letters - left. want: how many characters stay as typed, -1 - not such a number.
	{
		for (auto [typed, there, want] : { std::tuple<const wchar_t*, const wchar_t*, int>{ L"1ю5ю3", L"1.5.3", 0 },
				{ L"1б5", L"1,5", 0 }, { L"1ю5ю3ю", L"1.5.3.", 0 }, { L"10ю25", L"10.25", 0 }, { L"1ю", L"1.", -1 },
				{ L"5б", L"5,", -1 }, { L"1/5/3", L"1.5.3", -1 }, { L"1юю5", L"1..5", -1 }, { L"ю5", L".5", -1 },
				{ L"1.5", L"1/5", -1 }, { L"1ь5", L"1m5", -1 },
				{ L"м1ю5ю4", L"v1.5.4", 0 }, { L"мю1ю5ю4", L"v.1.5.4", 0 }, { L"Мю2ю0", L"V.2.0", 0 }, { L"кс1ю2", L"rc1.2", 0 },
				{ L"пю1ю2", L"g.1.2", 1 }, { L"рисю3", L"hbc.3", 3 }, { L"таблю2ю1", L"nf,k.2.1", 4 }, { L"стю5", L"cn.5", 2 },
				{ L"мю", L"v.", -1 }, { L"м1", L"v1", -1 }, { L"сю1", L"c.1", -1 }, { L"привет1ю2", L"ghbdtn1.2", -1 },
				{ L"v1.5.4", L"м1ю5ю4", -1 },
				// A minus before and a hyphen between numbers (Maz, 14.10.2026: "1ю5ю8ю-1ю5ю9ю", "1.5.8. -1ю5ю9ю").
				{ L"1ю5ю8ю-1ю5ю9ю", L"1.5.8.-1.5.9.", 0 }, { L"-1ю5ю9ю", L"-1.5.9.", 0 }, { L"1ю5-2ю0", L"1.5-2.0", 0 },
				{ L"-1", L"-1", -1 }, { L"1-2", L"1-2", -1 }, { L"1ю5-", L"1.5-", -1 }, { L"1ю5--2", L"1.5--2", -1 },
				{ L"-ю5", L"-.5", -1 } })
			Check(std::format("number signs: {} -> {}: {}", StrUtils::Convert(std::wstring(typed)), StrUtils::Convert(std::wstring(there)),
				want < 0 ? std::string("left") : std::format("fixed, keeping {}", want)), AutoSwitch::NumberFix(typed, there) == want);
	}

	const bool hasRuDict = SpellCheck::Checker(L"ru-RU") != nullptr;
	const bool hasEnDict = SpellCheck::Checker(L"en-US") != nullptr;
	if (!hasRuDict || !hasEnDict)
		std::printf("note: Windows spellcheck missing (ru-RU=%d, en-US=%d); skipping OS-dictionary checks for missing packs\n",
			hasRuDict, hasEnDict);

	// An address typed in the wrong layout (Maz, 14.10.2026: "еюьу" - t.me): a site or mail with a known zone, typed in
	// Cyrillic; a sign after it - no (the Russian comma would become "?"). "июля" is "b.kz" there - the engine keeps it by the
	// dictionary.
	{
		for (auto [typed, there, want] : { std::tuple<const wchar_t*, const wchar_t*, bool>{ L"еюьу", L"t.me", true },
				{ L"нфюкг", L"ya.ru", true }, { L"млюсщь", L"vk.com", true }, { L"цццюпщщпдуюсщь", L"www.google.com", true },
				{ L"шмфт\"ьфшдюкг", L"ivan@mail.ru", true }, { L"ЕЮЬУ", L"T.ME", true }, { L"ьн-ышеуюкг", L"my-site.ru", true },
				{ L"июля", L"b.kz", true }, { L"еюьуб", L"t.me,", false }, { L"еюьу", L"t.mx", false }, { L"юкг", L".ru", false },
				{ L"t.me", L"еюьу", false }, { L"1ю5ю3", L"1.5.3", false }, { L"ghbdtn", L"привет", false },
				{ L"пюкг", L"g.ru", true }, { L"-юкг", L"-.ru", false } })
			Check(std::format("address: {} -> {}: {}", StrUtils::Convert(std::wstring(typed)), StrUtils::Convert(std::wstring(there)),
				want ? "an address" : "not"), AutoSwitch::Address(typed, there) == want);
		if (hasRuDict) {
			Check("address: \"июля\" is a Russian word - kept", SpellCheck::CheckAnyCase(L"июля", L"ru-RU") == SpellCheck::Result::Word);
			Check("address: \"еюьу\" is not", SpellCheck::CheckAnyCase(L"еюьу", L"ru-RU") != SpellCheck::Result::Word);
		}
	}
	// A proper noun typed in lower case (Dmitry, 14.10.2026: "огдн" did not become july, "Огдн" became July): the dictionary
	// knows it with a capital only - a word all the same.
	{
		// Only months, days, languages and peoples: "pu", "ip", "oder" stay no words (more mistakes on typos otherwise).
		for (auto [word, lang, want] : { std::tuple<const wchar_t*, const wchar_t*, bool>{ L"july", L"en-US", true },
				{ L"monday", L"en-US", true }, { L"english", L"en-US", true }, { L"pu", L"en-US", false },
				{ L"oder", L"en-US", false }, { L"ghbdtn", L"en-US", false }, { L"огдн", L"ru-RU", false },
				{ L"jULY", L"en-US", false } }) {
			if ((std::wstring(lang) == L"ru-RU" && !hasRuDict) || (std::wstring(lang) == L"en-US" && !hasEnDict)) continue;
			Check(std::format("dictionary: {} in {}: {}", StrUtils::Convert(std::wstring(word)), StrUtils::Convert(std::wstring(lang)),
				want ? "a word" : "not"), (SpellCheck::CheckAnyCase(word, lang) == SpellCheck::Result::Word) == want);
		}
	}

	// Words with hyphens in "Always switch" (Dmitry and Maz on the forum, 10.10.2026): a part of one letter too, the
	// hyphens on the same keys; other signs inside are still no word.
	{
		const std::vector<std::wstring> eres{ L"e-Residency" }, vdnh{ L"ВСХВ-ВДНХ-ВВЦ" }, site{ L"site.ru" };
		Check("Always switch e-Residency: \"у-Куышвутсн\" is switched", AutoSwitch::Forced(L"у-Куышвутсн", L"e-Residency", eres));
		Check("Always switch e-Residency: \"у-Куышвутсн,\" (a sign after it) is switched",
			AutoSwitch::Forced(L"у-Куышвутсн,", L"e-Residency?", eres));
		Check("Always switch e-Residency: typed right, stays", !AutoSwitch::Forced(L"e-Residency", L"у-Куышвутсн", eres));
		Check("Always switch e-Residency: the hyphen not on the hyphen key, not switched",
			!AutoSwitch::Forced(L"уюКуышвутсн", L"e-Residency", eres));
		Check("Always switch ВСХВ-ВДНХ-ВВЦ: \"DC{D-DLY{-DDW\" is switched",
			AutoSwitch::Forced(L"DC{D-DLY{-DDW", L"ВСХВ-ВДНХ-ВВЦ", vdnh));
		Check("Always switch site.ru: a dot inside, not switched", !AutoSwitch::Forced(L"ышеуюкг", L"site.ru", site));
		Check("Hyphen word for the dictionary: \"ё-Муки\" still not one", !AutoSwitch::SameHyphens(L"`-Verb", L"ё-Муки",
			AutoSwitch::Letters(L"ё-Муки")));
		// Learning by hand: capitals are no word for the dictionary only as typed.
		using SpellCheck::Result;
		if (hasEnDict) {
			Check("Learning: \"DC{D-DLY{-DDW\" is no English word",
				SpellCheck::CheckAnyCaseEvenCaps(L"DC{D-DLY{-DDW", L"en-US") == Result::NotWord);
			Check("Learning: \"GHBDTN\" is no English word", SpellCheck::CheckAnyCaseEvenCaps(L"GHBDTN", L"en-US") == Result::NotWord);
			Check("Learning: \"HELLO\" is", SpellCheck::CheckAnyCaseEvenCaps(L"HELLO", L"en-US") == Result::Word);
			Check("Learning: \"MOSCOW\" is (Moscow)", SpellCheck::CheckAnyCaseEvenCaps(L"MOSCOW", L"en-US") == Result::Word);
		}
		if (hasRuDict) {
			Check("Learning: \"у-Куышвутсн\" is no Russian word",
				SpellCheck::CheckAnyCaseEvenCaps(L"у-Куышвутсн", L"ru-RU") == Result::NotWord);
			Check("Learning: \"Привет\" is", SpellCheck::CheckAnyCaseEvenCaps(L"Привет", L"ru-RU") == Result::Word);
		}
	}

	// 1.5.6: a hyphen word with a part of one letter (forum, WinnyS: "у-ьфшд" - e-mail) and a word in CAPITALS from five
	// letters (gutasiho: "ЗИМА DJPVTPLBZ") - decided as the engine does (WorkerImplement::AutoSwitchLastWord), with this
	// computer's dictionaries. nullptr - switched.
	{
		auto decide = [](const std::wstring& typed, const std::wstring& there, const std::wstring& lang,
		                 const std::wstring& otherLang) -> std::string {
			const bool caps = AutoSwitch::CapsWord(typed, there);
			const std::wstring t = caps ? AutoSwitch::Titled(typed) : typed, a = caps ? AutoSwitch::Titled(there) : there;
			auto dict = [](const std::wstring& l) { return [l](const std::wstring& w) { return SpellCheck::CheckAnyCase(w, l); }; };
			auto sugg = [](const std::wstring& l) { return [l](const std::wstring& w) { return SpellCheck::Suggest(w, l); }; };
			const char* why = AutoSwitch::Skip(t, a, 2, {});
			if (!why)
				why = AutoSwitch::DecideWhy(t, a, dict(lang), dict(otherLang), sugg(lang), sugg(otherLang),
				                            ShortWords::TrustDictionary(lang), lang);
			return why ? why : "switched";
		};
		struct Case { const wchar_t* typed; const wchar_t* there; const wchar_t* lang; const wchar_t* other; bool switched; };
		const Case cases[] = {
			{ L"у-ьфшд", L"e-mail", L"ru-RU", L"en-US", true },
			{ L"ч-кфн", L"x-ray", L"ru-RU", L"en-US", true },
			{ L"f-kz", L"а-ля", L"en-US", L"ru-RU", true },
			{ L"d-nhtnmb[", L"в-третьих", L"en-US", L"ru-RU", true },
			{ L"e-mail", L"у-ьфшд", L"en-US", L"ru-RU", false },
			{ L"в-третьих", L"d-nhtnmb[", L"ru-RU", L"en-US", false },
			{ L"ф-и", L"a-b", L"ru-RU", L"en-US", false },   // two letters: the dictionary takes any "a-b"
			{ L"о-о", L"j-j", L"ru-RU", L"en-US", false },
			{ L"`-Verb", L"ё-Муки", L"en-US", L"ru-RU", false },
			{ L"DJPVTPLBZ", L"ВОЗМЕЗДИЯ", L"en-US", L"ru-RU", true },
			{ L"ЗШЕРЩТ", L"PYTHON", L"ru-RU", L"en-US", true },
			{ L"ВОЗМЕЗДИЯ", L"DJPVTPLBZ", L"ru-RU", L"en-US", false },
			{ L"ЕЫИ", L"USB", L"ru-RU", L"en-US", false },    // short: an abbreviation
			{ L"DLYP", L"ВДНХ", L"en-US", L"ru-RU", false },
			// 1.5.7: from four letters (gutasiho: "PBVF" - "ЗИМА"); an abbreviation typed right is no word there.
			{ L"PBVF", L"ЗИМА", L"en-US", L"ru-RU", true },
			{ L"ЗИМА", L"PBVF", L"ru-RU", L"en-US", false },
			{ L"NASA", L"ТФЫФ", L"en-US", L"ru-RU", false },
			{ L"JSON", L"ОЫЩТ", L"en-US", L"ru-RU", false },
			{ L"HTML", L"РЕЬД", L"en-US", L"ru-RU", false },
			{ L"ТАСС", L"NFCC", L"ru-RU", L"en-US", false },
			{ L"ЛЕТО", L"KTNJ", L"ru-RU", L"en-US", false },
		};
		if (hasRuDict && hasEnDict) {
			for (const auto& c : cases) {
				const std::string why = decide(c.typed, c.there, c.lang, c.other);
				const bool switched = why == "switched";
				char typed[64] = {}, there[64] = {};
				WideCharToMultiByte(CP_UTF8, 0, c.typed, -1, typed, sizeof(typed), nullptr, nullptr);
				WideCharToMultiByte(CP_UTF8, 0, c.there, -1, there, sizeof(there), nullptr, nullptr);
				Check(std::format("1.5.6: {} -> {}: {} ({})", typed, there, c.switched ? "switched" : "left", why).c_str(),
					switched == c.switched);
			}
		}
		Check("Titled: \"ВОЗМЕЗДИЯ,\" -> \"Возмездия,\"", AutoSwitch::Titled(L"ВОЗМЕЗДИЯ,") == L"Возмездия,");
		Check("Titled: \"«DJPV»\" -> \"«Djpv»\"", AutoSwitch::Titled(L"«DJPV»") == L"«Djpv»");
		// Digits in front (1.5.15; Dmitry, 18.10.2026): "4pda" in "Переключать всегда" switches "4звф", and with a dot after
		// it; "звф" alone stays.
		Check("Forced: 4звф -> 4pda from the list", AutoSwitch::Forced(L"4звф", L"4pda", { L"4pda" }));
		Check("Forced: 4звфю -> 4pda. (a dot after it)", AutoSwitch::Forced(L"4звфю", L"4pda.", { L"4pda" }));
		Check("Forced: звф alone is not 4pda", !AutoSwitch::Forced(L"звф", L"pda", { L"4pda" }));
		Check("Skip: 4звф by itself - digits", AutoSwitch::Skip(L"4звф", L"4pda", 2, {}) != nullptr);
	}

	// 1.5.8: the switch sound into Bluetooth headphones or through a remote desktop - silence first (forum, WinnyS: the 40 ms
	// click was lost there). The WAV with silence: same format, the silence, then the sound itself.
	{
		auto wav = [](WORD bits, WORD channels, DWORD rate, const std::vector<char>& samples) {
			std::vector<char> w;
			auto put = [&](const void* p, size_t n) { w.insert(w.end(), (const char*)p, (const char*)p + n); };
			const WORD pcm = WAVE_FORMAT_PCM, block = (WORD)(channels * bits / 8);
			const DWORD bytes = rate * block, fmtSize = 16, data = (DWORD)samples.size(), riff = 4 + 8 + 16 + 8 + data;
			put("RIFF", 4); put(&riff, 4); put("WAVE", 4);
			put("fmt ", 4); put(&fmtSize, 4); put(&pcm, 2); put(&channels, 2); put(&rate, 4); put(&bytes, 4); put(&block, 2); put(&bits, 2);
			put("data", 4); put(&data, 4); put(samples.data(), samples.size());
			return w;
		};
		auto field = [](const std::vector<char>& w, size_t at) { DWORD v = 0; memcpy(&v, w.data() + at, 4); return v; };
		std::vector<char> click(441 * 2);
		for (size_t i = 0; i < click.size(); i += 2) { const short s = 1000; memcpy(&click[i], &s, 2); }
		const auto in16 = wav(16, 1, 44100, click);
		const auto out16 = LayoutSound::WithSilence(in16, 300);
		const size_t silence = 13230 * 2; // 0,3 s at 44 100 Hz, 16 bit, mono
		Check("sound: 16 bit - the length grows by 0,3 s of silence", out16.size() == in16.size() + silence,
			std::format("{} -> {}", in16.size(), out16.size()));
		Check("sound: 16 bit - RIFF and data sizes", out16.size() == in16.size() + silence &&
			field(out16, 4) == out16.size() - 8 && field(out16, 40) == click.size() + silence);
		Check("sound: 16 bit - silence, then the sound itself", out16.size() == in16.size() + silence &&
			std::all_of(out16.begin() + 44, out16.begin() + 44 + silence, [](char c) { return c == 0; }) &&
			memcmp(out16.data() + 44 + silence, click.data(), click.size()) == 0);
		const auto in8 = wav(8, 2, 22050, std::vector<char>(100, (char)200));
		const auto out8 = LayoutSound::WithSilence(in8, 300);
		Check("sound: 8 bit stereo - silence is 0x80", out8.size() == in8.size() + 6615 * 2 &&
			(unsigned char)out8[44] == 0x80 && (unsigned char)out8[44 + 6615 * 2] == 200);
		// 1.5.14: into Bluetooth headphones - silence after the sound too (forum, WinnyS: Windows' chord.wav and notify.wav
		// were heard, our 40 and 125 ms ones were not, whatever the pause before them).
		const auto both = LayoutSound::WithSilence(in16, 300, 500);
		const size_t tail = 22050 * 2; // 0,5 s at 44 100 Hz, 16 bit, mono
		Check("sound: silence before and after - sizes", both.size() == in16.size() + silence + tail &&
			field(both, 4) == both.size() - 8 && field(both, 40) == click.size() + silence + tail,
			std::format("{} -> {}", in16.size(), both.size()));
		Check("sound: silence, the sound, silence", both.size() == in16.size() + silence + tail &&
			memcmp(both.data() + 44 + silence, click.data(), click.size()) == 0 &&
			std::all_of(both.end() - tail, both.end(), [](char c) { return c == 0; }));
		const auto tail8 = LayoutSound::WithSilence(in8, 0, 500);
		Check("sound: 8 bit - silence after is 0x80", tail8.size() == in8.size() + 11025 * 2 &&
			(unsigned char)tail8[44] == 200 && (unsigned char)tail8.back() == 0x80);
		auto notPcm = in16;
		const WORD floatFormat = 3;
		memcpy(notPcm.data() + 20, &floatFormat, 2);
		Check("sound: not PCM - played as it is", LayoutSound::WithSilence(notPcm, 300).empty());
		LayoutSound::PcmWav pcm;
		Check("sound: ParsePcm 16-bit", LayoutSound::ParsePcm(in16, pcm) && pcm.fmt.wBitsPerSample == 16 &&
			pcm.fmt.nSamplesPerSec == 44100 && pcm.size == click.size());
		Check("sound: ParsePcm 8-bit", LayoutSound::ParsePcm(in8, pcm) && pcm.fmt.wBitsPerSample == 8 &&
			pcm.fmt.nChannels == 2 && pcm.size == 100);
		Check("sound: ParsePcm rejects non-PCM", !LayoutSound::ParsePcm(notPcm, pcm));
		std::vector<char> bad(in16.begin(), in16.begin() + 20);
		Check("sound: ParsePcm rejects truncated", !LayoutSound::ParsePcm(bad, pcm));
		// Through a remote desktop (1.5.9; Dmitry: the switch click came "wildly loud and distorted"): a soft start (2 ms)
		// and the peak at most 0.35 of full scale; a quiet sound keeps its level.
		std::vector<char> loud(441 * 2);
		for (size_t i = 0; i < loud.size(); i += 2) { const short s = 30000; memcpy(&loud[i], &s, 2); }
		auto soft = wav(16, 1, 44100, loud);
		auto sample = [](const std::vector<char>& w, size_t i) { short s; memcpy(&s, w.data() + 44 + i * 2, 2); return (int)s; };
		Check("sound, remote: softened", LayoutSound::Soften(soft));
		Check("sound, remote: starts from silence", sample(soft, 0) == 0, std::format("{}", sample(soft, 0)));
		Check("sound, remote: the peak at most 0.35", sample(soft, 300) <= 11470 && sample(soft, 300) >= 11400,
			std::format("{}", sample(soft, 300)));
		auto quiet = wav(16, 1, 44100, click);
		LayoutSound::Soften(quiet);
		Check("sound, remote: a quiet sound keeps its level after the start", sample(quiet, 300) == 1000,
			std::format("{}", sample(quiet, 300)));
		const wchar_t* slow = LayoutSound::SlowStart();
		std::printf("     (the default output here: %s)\n", slow ? StrUtils::Convert(std::wstring(slow)).c_str() : "no silence needed");
	}

	// 1.5.9: the selection in transliteration (forum, xvii: "as in Punto", file and folder names). Russian - the practical
	// table, Ukrainian - the official one (Cabinet of Ministers of Ukraine, 2010).
	{
		struct Case { const wchar_t* text; const wchar_t* latin; };
		const Case russian[] = {
			{ L"Привет", L"Privet" },
			{ L"Отчёт за май", L"Otchet za may" },
			{ L"Щука", L"Shchuka" },
			{ L"ЩУКА", L"SHCHUKA" },
			{ L"Объявление", L"Ob''yavlenie" },
			{ L"Запуск: то, без чего магазин нельзя открыть", L"Zapusk: to, bez chego magazin nel'zya otkryt'" },
			{ L"НЕЛЬЗЯ ОТКРЫТЬ", L"NEL'ZYA OTKRYT'" },
			{ L"83 версию ставьте, это поможет.", L"83 versiyu stav'te, eto pomozhet." },
			{ L"Юрий Ёлкин", L"Yuriy Elkin" },
			{ L"файл_2026 (копия).docx", L"fayl_2026 (kopiya).docx" },
			{ L"Жёлтый ЦВЕТ", L"Zheltyy TSVET" },
			{ L"Hello", L"Hello" },
		};
		const Case ukrainian[] = {
			{ L"Київ", L"Kyiv" },
			{ L"Харків", L"Kharkiv" },
			{ L"Згорани", L"Zghorany" },
			{ L"Їжакевич", L"Yizhakevych" },
			{ L"Україна", L"Ukraina" },
			{ L"Юрій", L"Yurii" },
			{ L"м'ясо", L"miaso" },
			{ L"Єнакієве", L"Yenakiieve" },
			{ L"Гайдай", L"Haidai" },
		};
		auto utf8 = [](const std::wstring& s) { return StrUtils::Convert(s); };
		for (const auto& c : russian) {
			const std::wstring got = Translit::Convert(c.text, Translit::UkrainianText(c.text));
			Check(std::format("translit: {} -> {}", utf8(c.text), utf8(got)).c_str(), got == c.latin, utf8(c.latin));
		}
		// The other tables (1.5.10; forum, xvii: "варианты «Википедия»"): Wikipedia's (WP:RUS) and the passport's (ICAO).
		const Case wikipedia[] = {
			{ L"Объявление", L"Obyavleniye" },
			{ L"Достоевский", L"Dostoyevsky" },
			{ L"Юрий Ёлкин", L"Yury Yolkin" },
			{ L"Ельцин", L"Yeltsin" },
			{ L"Ильинский", L"Ilyinsky" },
			{ L"Красный", L"Krasny" },
			{ L"Набережные Челны", L"Naberezhnye Chelny" },
			{ L"Раздольное", L"Razdolnoye" },
			{ L"Юрьев", L"Yuryev" },
			{ L"Майер", L"Mayer" },
			{ L"Выхухоль", L"Vykhukhol" },
			{ L"Мария", L"Mariya" },
			{ L"ДОСТОЕВСКИЙ", L"DOSTOYEVSKY" },
			{ L"нельзя открыть", L"nelzya otkryt" },
		};
		const Case passport[] = {
			{ L"Юлия", L"Iuliia" },
			{ L"Объявление", L"Obieiavlenie" },
			{ L"Достоевский", L"Dostoevskii" },
			{ L"Ёлкин Андрей", L"Elkin Andrei" },
			{ L"Щукина", L"Shchukina" },
			{ L"ЮЛИЯ", L"IULIIA" },
			{ L"Ольга", L"Olga" },
		};
		// The Moscow Metro's (iuliia.ru/mosmetro, xvii's link): e, sch, ts after t - s, ь and ъ before а е и о у э - y.
		const Case mosmetro[] = {
			{ L"Юлия, съешь ещё этих мягких французских булок из Йошкар-Олы, да выпей алтайского чаю",
			  L"Yuliya, syesh esche etikh myagkikh frantsuzskikh bulok iz Yoshkar-Oly, da vypey altayskogo chayu" },
			{ L"Объявление", L"Obyavlenie" },
			{ L"Достоевский", L"Dostoevsky" },
			{ L"Щукинская", L"Schukinskaya" },
			{ L"Ильинский", L"Ilyinsky" },
			{ L"Братцы", L"Bratsy" },
			{ L"Соловьёв", L"Solovyov" },
			{ L"Усолье", L"Usolye" },
			{ L"Ёлкино", L"Elkino" },
		};
		for (const auto& c : mosmetro) {
			const std::wstring got = Translit::Convert(c.text, false, Translit::Table::Mosmetro);
			Check(std::format("translit (Moscow Metro): {} -> {}", utf8(c.text), utf8(got)).c_str(), got == c.latin, utf8(c.latin));
		}
		Check("translit (Wikipedia): the sentence of iuliia.ru",
			Translit::Convert(L"Юлия, съешь ещё этих мягких французских булок из Йошкар-Олы, да выпей алтайского чаю", false,
			                  Translit::Table::Wikipedia) ==
			L"Yuliya, syesh yeshchyo etikh myagkikh frantsuzskikh bulok iz Yoshkar-Oly, da vypey altayskogo chayu");
		for (const auto& c : wikipedia) {
			const std::wstring got = Translit::Convert(c.text, false, Translit::Table::Wikipedia);
			Check(std::format("translit (Wikipedia): {} -> {}", utf8(c.text), utf8(got)).c_str(), got == c.latin, utf8(c.latin));
		}
		for (const auto& c : passport) {
			const std::wstring got = Translit::Convert(c.text, false, Translit::Table::Passport);
			Check(std::format("translit (passport): {} -> {}", utf8(c.text), utf8(got)).c_str(), got == c.latin, utf8(c.latin));
		}
		Check("translit: Ukrainian keeps its table with any table chosen",
			Translit::Convert(L"Київ", true, Translit::Table::Wikipedia) == L"Kyiv" &&
			Translit::Convert(L"Київ", true, Translit::Table::Passport) == L"Kyiv");
		for (const auto& c : ukrainian) {
			// Ukrainian by the table; without its own letters (Згорани, Гайдай) the engine knows it by the Ukrainian layout.
			const std::wstring got = Translit::Convert(c.text, true);
			Check(std::format("translit (uk): {} -> {}", utf8(c.text), utf8(got)).c_str(), got == c.latin, utf8(c.latin));
		}
		// Back: Latin in Cyrillic when the selection has no Cyrillic (Dmitry, 13.10.2026: "ZIMA" - "ЗИМА").
		const Case back[] = {
			{ L"ZIMA", L"ЗИМА" },
			{ L"Privet", L"Привет" },
			{ L"Shchuka", L"Щука" },
			{ L"SHCHUKA", L"ЩУКА" },
			{ L"Otchet za may", L"Отчет за май" },
			{ L"Zheltyy TSVET", L"Желтый ЦВЕТ" },
			{ L"Yuriy", L"Юрий" },
			{ L"Ol'ga", L"Ольга" },
			{ L"fayl_2026 (kopiya).docx", L"файл_2026 (копия).docx" },
			{ L"Aleksandr Xenon", L"Александр Ксенон" },
			{ L"yolka", L"ёлка" },
			{ L"Zapusk: to, bez chego magazin nel'zya otkryt'", L"Запуск: то, без чего магазин нельзя открыть" },
			{ L"NEL'ZYA OTKRYT'", L"НЕЛЬЗЯ ОТКРЫТЬ" },
			{ L"Ob''yavlenie", L"Объявление" },
			{ L"83 versiyu stav'te, eto pomozhet.", L"83 версию ставьте, ето поможет." },
			{ L"O'Brien", L"О'Бриен" },
		};
		for (const auto& c : back) {
			const std::wstring got = Translit::ToCyrillic(c.text);
			Check(std::format("translit back: {} -> {}", utf8(c.text), utf8(got)).c_str(), got == c.latin, utf8(c.latin));
		}
		// Back with the Russian dictionary of Windows (as the engine): ts - ц or тс, e - е or э, by the word it knows (Dmitry,
		// 13.10.2026: "пригодиця", "исправляеця", "меняеця", "ето").
		auto known = [](const std::wstring& w) { return SpellCheck::CheckAnyCaseEvenCaps(w, L"ru-RU") == SpellCheck::Result::Word; };
		const Case dictionary[] = {
			{ L"otchet ochen' prigoditsya", L"отчет очень пригодится" },
			{ L"nachalo slova ispravlyaetsya", L"начало слова исправляется" },
			{ L"tam ona ne menyaetsya", L"там она не меняется" },
			{ L"Otchet pokazhet, tak li eto.", L"Отчет покажет, так ли это." },
			{ L"tsvet ulitsa", L"цвет улица" },
			{ L"detskiy nemetskiy", L"детский немецкий" },
			{ L"otsyuda", L"отсюда" },
			{ L"aeroport", L"аэропорт" },
			{ L"PRIGODITSYA", L"ПРИГОДИТСЯ" },
		};
		if (hasRuDict) {
			for (const auto& c : dictionary) {
				const std::wstring got = Translit::ToCyrillic(c.text, known);
				Check(std::format("translit back, dictionary: {} -> {}", utf8(c.text), utf8(got)).c_str(), got == c.latin, utf8(c.latin));
			}
		}
		Check("translit: Ukrainian found by its letters and by an apostrophe in a word",
			Translit::UkrainianText(L"Київ") && Translit::UkrainianText(L"м'ясо") && !Translit::UkrainianText(L"Привет") &&
			!Translit::UkrainianText(L"it's"));
	}

	// #7: FinalPath resolves NTFS junctions / symlinks so Engine::Find and --quit match QueryFullProcessImageNameW.
	{
		namespace fs = std::filesystem;
		const fs::path base = fs::temp_directory_path() / std::format(L"fs_finalpath_test_{}", GetCurrentProcessId());
		const fs::path realDir = base / L"real";
		const fs::path linkDir = base / L"link";
		const fs::path realExe = realDir / L"FluentSwitcher.exe";
		const fs::path linkExe = linkDir / L"FluentSwitcher.exe";
		const fs::path otherExe = base / L"other.exe";
		std::error_code ec;
		fs::remove_all(base, ec);
		fs::create_directories(realDir, ec);
		{
			HANDLE f = CreateFileW(realExe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
			if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
		}
		std::wstring cmd = std::format(L"cmd.exe /c mklink /J \"{}\" \"{}\" >nul 2>&1", linkDir.wstring(), realDir.wstring());
		STARTUPINFOW si{ sizeof(si) };
		PROCESS_INFORMATION pi{};
		bool madeJunction = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != FALSE;
		if (madeJunction) {
			WaitForSingleObject(pi.hProcess, 5000);
			DWORD code = 1;
			GetExitCodeProcess(pi.hProcess, &code);
			CloseHandle(pi.hProcess);
			CloseHandle(pi.hThread);
			madeJunction = (code == 0);
		}
		if (madeJunction) {
			const std::wstring resolved = FinalPath::Resolve(linkExe.wstring());
			Check("FinalPath: junction resolves without \\\\?\\ prefix", !resolved.empty() && !resolved.starts_with(L"\\\\?\\"));
			Check("FinalPath: Same(junction, real) is true", FinalPath::Same(linkExe.wstring(), realExe.wstring()));
			Check("FinalPath: Same(real, junction) is true", FinalPath::Same(realExe.wstring(), linkExe.wstring()));
			Check("FinalPath: Same(junction, other) is false", !FinalPath::Same(linkExe.wstring(), otherExe.wstring()));
			RemoveDirectoryW(linkDir.c_str());
		}
		else {
			Check("FinalPath: create test junction", false);
		}
		fs::remove_all(base, ec);
	}

	// #10: CaretProbe::BelongsToRequest accepts cross-process WebView2 elements inside req.fg and rejects foreign windows.
	{
		Server srv;
		CComPtr<IUIAutomation> uia;
		uia.CoCreateInstance(CLSID_CUIAutomation8);
		CComPtr<IUIAutomationElement> el;
		const bool started = srv.Start(5) && uia && SUCCEEDED(uia->ElementFromHandle(srv.edit, &el)) && el;
		if (started) {
			DWORD srvPid = 0;
			GetWindowThreadProcessId(srv.edit, &srvPid);
			HWND srvTop = GetAncestor(srv.edit, GA_ROOT);
			DWORD outPid = 0;
			HWND outHwnd = nullptr;
			CaretProbe::Request rSame{ .fg = srvTop, .focus = srv.edit, .pid = srvPid, .focusPid = srvPid };
			Check("WebView2 BelongsToRequest: same pid", CaretProbe::BelongsToRequest(uia, el, rSame, outPid, &outHwnd) && outPid == srvPid);

			outPid = 0; outHwnd = nullptr;
			CaretProbe::Request rChildPid{ .fg = srvTop, .focus = srv.edit, .pid = 999999, .focusPid = srvPid };
			Check("WebView2 BelongsToRequest: child focusPid", CaretProbe::BelongsToRequest(uia, el, rChildPid, outPid, &outHwnd) && outPid == srvPid);

			outPid = 0; outHwnd = nullptr;
			CaretProbe::Request rTree{ .fg = srvTop, .focus = srvTop, .pid = 999999, .focusPid = 999999 };
			Check("WebView2 BelongsToRequest: ancestor HWND matches fg",
				CaretProbe::BelongsToRequest(uia, el, rTree, outPid, &outHwnd) && outPid == srvPid && outHwnd != nullptr);

			outPid = 0; outHwnd = nullptr;
			CaretProbe::Request rForeign{ .fg = flag.WindowHandle(), .focus = flag.WindowHandle(), .pid = 999999, .focusPid = 999999 };
			Check("WebView2 BelongsToRequest: rejects foreign window", !CaretProbe::BelongsToRequest(uia, el, rForeign, outPid, &outHwnd));
		}
		else {
			Check("WebView2 BelongsToRequest: start helper window", false);
		}
		srv.Stop();
	}

	// CapsLockOffFilter: swallows physical CapsLock when off, lets bare CapsLock turn off leaked CapsLock (with balanced UP).
	{
		CapsLockOffFilter f;
		Check("CapsLockOff: off -> swallows down and up",
			f.Swallow(false, false, false, false) && f.Swallow(true, false, false, false));

		Check("CapsLockOff: on -> passes down and balanced up",
			!f.Swallow(false, false, true, false) && !f.Swallow(true, false, false, false));

		Check("CapsLockOff: after turning off -> swallows next press",
			f.Swallow(false, false, false, false) && f.Swallow(true, false, false, false));

		Check("CapsLockOff: on + auto-repeat -> passes down, swallows hold, passes up",
			!f.Swallow(false, false, true, false) &&
			f.Swallow(false, true, false, false) &&
			f.Swallow(false, true, true, false) &&
			!f.Swallow(true, false, false, false) &&
			f.Swallow(true, false, false, false));

		Check("CapsLockOff: on + command modifier -> swallows down and up",
			f.Swallow(false, false, true, true) && f.Swallow(true, false, true, true));

		// Missed UP after pass -> fresh DOWN when off resets passUp so subsequent UP is swallowed.
		Check("CapsLockOff: missed up resets cleanly on next down when off",
			!f.Swallow(false, false, true, false) &&
			f.Swallow(false, false, false, false) &&
			f.Swallow(true, false, false, false));
	}

	// CaretFlag::ClampX: clamps horizontal position to work area so flag is not clipped at monitor edges.
	{
		const RECT bbox{ 2, 0, 26, 20 }; // visible width 24, left padding 2
		const RECT work{ 0, 0, 1920, 1040 };
		Check("CaretFlag::ClampX: inside stays unchanged", CaretFlag::ClampX(500, bbox, work) == 500);
		Check("CaretFlag::ClampX: right edge clamped", CaretFlag::ClampX(1910, bbox, work) == 1894);
		Check("CaretFlag::ClampX: left edge clamped", CaretFlag::ClampX(-10, bbox, work) == -2);
	}

	// Stage 3 (Plan 10): work_in_remote migration -> work_in_remote_manual / work_in_remote_autoswitch,
	// ui_wordlist_sort persistence, and new exclusion hotkeys unassigned by default.
	{
		const auto confPath = ProgramConfig::GetPath_Conf();
		struct Cleanup {
			std::filesystem::path p;
			~Cleanup() { std::error_code ec; std::filesystem::remove(p, ec); }
		} cleanup{ confPath };
		auto writeJson = [&](const char* content) {
			std::ofstream f(confPath, std::ios::binary | std::ios::trunc);
			f << content;
		};

		// Legacy config with work_in_remote=false and no new keys -> both manual and autoswitch become false.
		writeJson(R"({ "work_in_remote": false, "ui_wordlist_sort": "never=0;always=2;caps=1;programs=0" })");
		ProgramConfig c1;
		Check("migration work_in_remote=false loads ok", cfg_details::LoadConfig(c1, false) == TStatus::SW_ERR_SUCCESS);
		Check("migration work_in_remote=false -> manual=false, autoswitch=false",
		      !c1.work_in_remote_manual && !c1.work_in_remote_autoswitch && !c1.WorkInRemoteAny());
		Check("ui_wordlist_sort round-trip loaded", c1.ui_wordlist_sort == "never=0;always=2;caps=1;programs=0");

		// Explicit split override: manual=true, autoswitch=false, legacy work_in_remote=false -> keeps split values.
		writeJson(R"({ "work_in_remote": false, "work_in_remote_manual": true, "work_in_remote_autoswitch": false })");
		ProgramConfig c2;
		Check("explicit split work_in_remote loads ok", cfg_details::LoadConfig(c2, false) == TStatus::SW_ERR_SUCCESS);
		Check("explicit split work_in_remote keeps manual=true, autoswitch=false",
		      c2.work_in_remote_manual && !c2.work_in_remote_autoswitch && c2.WorkInRemoteAny());

		// Round-trip serialization preserves ui_wordlist_sort and default-empty new hotkeys.
		std::stringstream ss;
		c1.ui_wordlist_sort = "never=0;always=2;caps=1;programs=0";
		cfg_details::Save_conf_To_Stream(ss, c1);
		const auto saved = nlohmann::json::parse(ss.str());
		Check("ui_wordlist_sort saved to json",
		      saved.value("ui_wordlist_sort", std::string()) == "never=0;always=2;caps=1;programs=0");
		Check("hk_AddToNeverSwitch default empty", saved["hotkeys"].value("hk_AddToNeverSwitch", std::string("?")).empty());
		Check("hk_AddToAlwaysSwitch default empty", saved["hotkeys"].value("hk_AddToAlwaysSwitch", std::string("?")).empty());

		// Stage 4 (Plan 11): ShowReason filtering, TypingPause, flag_hide_primary (+ CapsLock override),
		// and legacy config backward compatibility (all brief_on_* default true).
		writeJson(R"({ "caret_flag": 2, "mouse_flag": 2 })");
		ProgramConfig cLegacy;
		Check("Stage 4 legacy config loads ok", cfg_details::LoadConfig(cLegacy, false) == TStatus::SW_ERR_SUCCESS);
		Check("Stage 4 legacy defaults keep all brief triggers true",
		      cLegacy.brief_on_layout && cLegacy.brief_on_window && cLegacy.brief_on_field && cLegacy.brief_on_click &&
		      cLegacy.caret_flag_pause_ms == 700 && !cLegacy.flag_hide_primary && cLegacy.flag_primary_layout.empty());

		ProgramConfig cBrief;
		cBrief.brief_on_click = false;
		cBrief.brief_on_field = false;
		Check("ShowReason: click disabled -> ignored", !CaretFlag::ShouldBrief(cBrief, FlagShowReason::Click));
		Check("ShowReason: field disabled -> ignored", !CaretFlag::ShouldBrief(cBrief, FlagShowReason::Field));
		Check("ShowReason: layout enabled -> allowed", CaretFlag::ShouldBrief(cBrief, FlagShowReason::Layout));
		Check("ShowReason: window enabled -> allowed", CaretFlag::ShouldBrief(cBrief, FlagShowReason::Window));

		ProgramConfig cPrimary;
		cPrimary.flag_hide_primary = true;
		cPrimary.flag_primary_layout = "0x4090409";
		const HKL enLay = (HKL)(UINT_PTR)0x04090409;
		const HKL ruLay = (HKL)(UINT_PTR)0x04190419;
		Check("flag_hide_primary: hides on primary layout", CaretFlag::HiddenByPrimary(cPrimary, enLay, false));
		Check("flag_hide_primary: shows on secondary layout", !CaretFlag::HiddenByPrimary(cPrimary, ruLay, false));
		Check("flag_hide_primary: CapsLock overrides and shows even on primary layout",
		      !CaretFlag::HiddenByPrimary(cPrimary, enLay, true));
		cPrimary.flag_hide_primary = false;
		Check("flag_hide_primary off: shows on primary layout", !CaretFlag::HiddenByPrimary(cPrimary, enLay, false));

		// TypingPause state transition on CaretFlag instance (caret_flag == 3).
		{
			auto prev = conf_get_unsafe();
			auto p = std::make_shared<ProgramConfig>(*prev);
			p->caret_flag = 3;
			p->caret_flag_pause_ms = 700;
			cfg_details::g_config.store(p);
			CaretFlag flag;
			Check("TypingPause: starts ready", flag.IsPauseReady());
			flag.TestTypingKey();
			Check("TypingPause: typing key hides and waits for pause", !flag.IsPauseReady());
			flag.TestPauseElapsed();
			Check("TypingPause: pause elapsed restores ready", flag.IsPauseReady());
			cfg_details::g_config.store(std::const_pointer_cast<ProgramConfig>(prev));
		}
	}

	if (failed) {
		std::printf("\n%d FAILED\n", failed);
		return 1;
	}
	std::printf("\nall ok\n");
	return 0;
}
