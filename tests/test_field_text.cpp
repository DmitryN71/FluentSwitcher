// Checks src/FieldText.h (the text of a field before its caret, UI Automation) and AutoSwitch::StartedAfterBoundary:
//   1. the rule on strings;
//   2. real fields in a window of this test (off screen, never activated): a Windows Edit and a RichEdit;
//   3. with --focused: the field in focus now, in any program (Claude Desktop - Chromium, ProseMirror: no TextPattern2,
//      the selection works) - what it tells about its caret; not the text, only its length.
// tools\test_field_text.cmd [--focused]
// A page in Microsoft Edge started from here was tried (06.10) and dropped: its window is not in front, and Chromium
// shows the page to UI Automation late and not always.
#include <windows.h>
#include <richedit.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <atomic>

#include "AutoSwitch.h"
#include "FieldText.h"

static int failures = 0;

static void Expect(bool ok, const char* what) {
	printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) failures++;
}

static void Rule() {
	using AutoSwitch::StartedAfterBoundary;
	Expect(StartedAfterBoundary(L"Hello \"nj ", L"\"nj", false) == 1, "after a space");
	Expect(StartedAfterBoundary(L"Hello \"nj", L"\"nj", false) == 1, "the space not shown yet");
	Expect(StartedAfterBoundary(L"\"nj ", L"\"nj", true) == 1, "at the start of the field");
	Expect(StartedAfterBoundary(L"\"nj ", L"\"nj", false) == -1, "the start of the text, not of the field");
	Expect(StartedAfterBoundary(L"line\n\"nj", L"\"nj", false) == 1, "at the start of a line");
	Expect(StartedAfterBoundary(L"Hello \x00ABnj ", L"\"nj", false) == 1, "the quote replaced by the program");
	Expect(StartedAfterBoundary(L"Hello Nj ", L"nj", false) == 1, "a capital put by the program");
	Expect(StartedAfterBoundary(L"x\x00A0nj\x00A0", L"nj", false) == 1, "no-break spaces");
	Expect(StartedAfterBoundary(L"(nj ", L"nj", false) == 1, "after a bracket");
	Expect(StartedAfterBoundary(L"Hello wor\"nj ", L"\"nj", false) == 0, "a letter before it");
	Expect(StartedAfterBoundary(L"Hello wornj ", L"nj", false) == 0, "in the middle of a word");
	Expect(StartedAfterBoundary(L"5nj ", L"nj", false) == 0, "a digit before it");
	Expect(StartedAfterBoundary(L"Hello n", L"nj", false) == -1, "the word not shown yet");
	Expect(StartedAfterBoundary(L"Hello xy ", L"nj", false) == -1, "another word at the caret");
	Expect(StartedAfterBoundary(L"Hello \"nj ", L"", false) == -1, "nothing typed");
}

static CComPtr<IUIAutomation> uia;

static std::wstring Show(const std::wstring& s) {
	std::wstring r;
	for (wchar_t c : s) r += c == L'\n' ? std::wstring(L"\\n") : c == L'\r' ? std::wstring(L"\\r") : std::wstring(1, c);
	return r;
}

static std::string U8(const std::wstring& s) {
	if (s.empty()) return {};
	std::string out(WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr), '\0');
	WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), (int)out.size(), nullptr, nullptr);
	return out;
}

static void Field(IUIAutomationElement* el, const char* name, const std::wstring& typed, int expect) {
	std::wstring before;
	bool atStart = false;
	const bool ok = FieldText::BeforeCaret(el, (int)typed.size() + 8, before, atStart);
	const int got = ok ? AutoSwitch::StartedAfterBoundary(before, typed, atStart) : -2;
	char what[512];
	snprintf(what, sizeof(what), "%s: text before the caret \"%s\"%s -> %d (expected %d)", name, U8(Show(before)).c_str(),
	         atStart ? " (the whole)" : "", got, expect);
	Expect(got == expect, what);
}

// A window of its own thread (UI Automation asks a window by messages: not from the thread that asks).
struct TestWindow {
	HWND edit = nullptr, rich = nullptr;
	std::atomic<bool> ready = false;
	std::thread thread;
	DWORD threadId = 0;
	void Start() {
		thread = std::thread([this] {
			threadId = GetCurrentThreadId();
			LoadLibraryW(L"Msftedit.dll");
			HWND top = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"field text test",
			                           WS_POPUP | WS_VISIBLE, -3000, 0, 600, 200, nullptr, nullptr, nullptr, nullptr);
			edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_MULTILINE, 0, 0, 600, 90, top, nullptr,
			                       nullptr, nullptr);
			rich = CreateWindowExW(0, MSFTEDIT_CLASS, L"", WS_CHILD | WS_VISIBLE | ES_MULTILINE, 0, 100, 600, 90, top,
			                       nullptr, nullptr, nullptr);
			ready = true;
			MSG msg;
			while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
				TranslateMessage(&msg);
				DispatchMessageW(&msg);
			}
		});
		while (!ready) Sleep(10);
	}
	void Stop() {
		PostThreadMessageW(threadId, WM_QUIT, 0, 0);
		thread.join();
	}
};

static void Set(HWND w, const wchar_t* text, int caret = -1) {
	SendMessageW(w, WM_SETTEXT, 0, (LPARAM)text);
	const int at = caret < 0 ? (int)GetWindowTextLengthW(w) : caret;
	SendMessageW(w, EM_SETSEL, at, at);
}

static void OwnFields() {
	TestWindow window;
	window.Start();
	for (auto [hwnd, name] : { std::pair{ window.edit, "Edit" }, std::pair{ window.rich, "RichEdit" } }) {
		CComPtr<IUIAutomationElement> el;
		if (FAILED(uia->ElementFromHandle(hwnd, &el)) || !el) {
			Expect(false, name);
			continue;
		}
		std::string n = std::string(name) + ", after a space";
		Set(hwnd, L"Hello \"nj ");
		Field(el, n.c_str(), L"\"nj", 1);
		n = std::string(name) + ", at the start of the field";
		Set(hwnd, L"\"nj");
		Field(el, n.c_str(), L"\"nj", 1);
		n = std::string(name) + ", at the start of the second line";
		Set(hwnd, L"First line\r\nnj ");
		Field(el, n.c_str(), L"nj", 1);
		n = std::string(name) + ", in the middle of a word";
		Set(hwnd, L"Hello wornj");
		Field(el, n.c_str(), L"nj", 0);
		n = std::string(name) + ", the caret in the middle of the text";
		Set(hwnd, L"Hello wornj and more", 11);
		Field(el, n.c_str(), L"nj", 0);
		n = std::string(name) + ", a long text";
		Set(hwnd, L"Lorem ipsum dolor sit amet, consectetur adipiscing elit, \"nj ");
		Field(el, n.c_str(), L"\"nj", 1);
		Expect(!FieldText::HasSelection(el, L"\"nj").value_or(false), (std::string(name) + ", no selection").c_str());
		n = std::string(name) + ", inline autocomplete selected after the caret";
		SendMessageW(hwnd, WM_SETTEXT, 0, (LPARAM)L"GJUJLf");
		SendMessageW(hwnd, EM_SETSEL, 5, 6);
		Field(el, n.c_str(), L"GJUJL", 1);
		Expect(FieldText::HasSelection(el, L"GJUJL") == true, (std::string(name) + ", inline autocomplete HasSelection").c_str());
	}
	window.Stop();
}

static void CustomEditorFields() {
	struct ScintillaState {
		std::string buf;
		size_t pos = 0, anchor = 0;
		UINT cp = 65001;
	};
	struct AkelState {
		struct Line { size_t off, len; };
		std::wstring buf;
		size_t selStart = 0, selEnd = 0;
		std::vector<Line> lines;
		void Rebuild() {
			lines.clear();
			size_t start = 0;
			for (size_t i = 0; i <= buf.size(); i++) {
				if (i == buf.size() || buf[i] == L'\r' || buf[i] == L'\n') {
					lines.push_back({ start, i - start });
					if (i < buf.size() && buf[i] == L'\r' && i + 1 < buf.size() && buf[i + 1] == L'\n') i++;
					start = i + 1;
				}
			}
			if (lines.empty()) lines.push_back({ 0, 0 });
		}
		size_t LineFromChar(size_t pos) const {
			size_t line = 0;
			for (size_t i = 0; i < lines.size(); i++) {
				if (lines[i].off <= pos) line = i;
				else break;
			}
			return line;
		}
	};

	auto scintillaProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
		auto* s = (ScintillaState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
		switch (msg) {
		case WM_NCCREATE:
			SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)new ScintillaState());
			return TRUE;
		case WM_NCDESTROY:
			delete s;
			return 0;
		case 2008: return s ? (LRESULT)s->pos : 0;      // SCI_GETCURRENTPOS
		case 2009: return s ? (LRESULT)s->anchor : 0;   // SCI_GETANCHOR
		case 2137: return s ? (LRESULT)s->cp : 65001;   // SCI_GETCODEPAGE
		case 2007:                                      // SCI_GETCHARAT
			return s && (size_t)wp < s->buf.size() ? (LRESULT)(signed char)s->buf[(size_t)wp] : 0;
		case 2417: {                                    // SCI_POSITIONBEFORE
			if (!s || (size_t)wp == 0 || (size_t)wp > s->buf.size()) return 0;
			size_t p = (size_t)wp - 1;
			if (s->cp == 65001) {
				while (p > 0 && ((unsigned char)s->buf[p] & 0xC0) == 0x80) p--;
			}
			if (p > 0 && s->buf[p] == '\n' && s->buf[p - 1] == '\r') p--;
			return (LRESULT)p;
		}
		}
		return DefWindowProcW(hwnd, msg, wp, lp);
	};

	auto akelProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
		auto* a = (AkelState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
		switch (msg) {
		case WM_NCCREATE: {
			auto* st = new AkelState();
			st->Rebuild();
			SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
			return TRUE;
		}
		case WM_NCDESTROY:
			delete a;
			return 0;
		case WM_SETTEXT:
			if (!a) return FALSE;
			a->buf = lp ? (const wchar_t*)lp : L"";
			a->selStart = a->selEnd = a->buf.size();
			a->Rebuild();
			return TRUE;
		case EM_SETSEL:
			if (!a) return 0;
			a->selStart = (wp == (WPARAM)-1) ? a->buf.size() : (std::min<size_t>)(wp, a->buf.size());
			a->selEnd = (lp == (LPARAM)-1) ? a->buf.size() : (std::min<size_t>)(lp, a->buf.size());
			return 0;
		case EM_GETSEL:
			if (!a) return 0;
			if (wp) *(DWORD*)wp = (DWORD)a->selStart;
			if (lp) *(DWORD*)lp = (DWORD)a->selEnd;
			return MAKELONG(a->selStart, a->selEnd);
		case EM_LINEFROMCHAR:
			return a ? (LRESULT)a->LineFromChar(wp == (WPARAM)-1 ? (std::min)(a->selStart, a->selEnd) : (size_t)wp) : 0;
		case EM_LINEINDEX: {
			if (!a) return -1;
			const size_t line = wp == (WPARAM)-1 ? a->LineFromChar((std::min)(a->selStart, a->selEnd)) : (size_t)wp;
			return line < a->lines.size() ? (LRESULT)a->lines[line].off : -1;
		}
		case EM_LINELENGTH:
			return a ? (LRESULT)a->lines[a->LineFromChar((size_t)wp)].len : 0;
		case EM_GETLINE: {
			if (!a || !lp) return 0;
			wchar_t* out = (wchar_t*)lp;
			const int maxBuf = *(WORD*)lp;
			if (maxBuf > 0) out[0] = L'\0';
			if ((size_t)wp >= a->lines.size()) return 0;
			const auto& ln = a->lines[(size_t)wp];
			int nRes = (int)(std::min<size_t>)((size_t)maxBuf, ln.len);
			if (nRes > 0) memcpy(out, a->buf.data() + ln.off, (size_t)nRes * sizeof(wchar_t));
			if (nRes < maxBuf) out[nRes++] = L'\r'; // exact AkelEdit.c behavior (includes '\r', no extra NUL)
			return nRes;
		}
		}
		return DefWindowProcW(hwnd, msg, wp, lp);
	};

	const HINSTANCE inst = GetModuleHandleW(nullptr);
	WNDCLASSEXW sciCls{ sizeof(sciCls) };
	sciCls.lpfnWndProc = scintillaProc;
	sciCls.hInstance = inst;
	sciCls.lpszClassName = L"Scintilla";
	RegisterClassExW(&sciCls);

	WNDCLASSEXW akelCls{ sizeof(akelCls) };
	akelCls.lpfnWndProc = akelProc;
	akelCls.hInstance = inst;
	akelCls.lpszClassName = L"AkelEditW";
	RegisterClassExW(&akelCls);

	HWND sci = nullptr, akel = nullptr;
	std::atomic<bool> ready = false;
	DWORD tid = 0;
	std::thread ui([&] {
		tid = GetCurrentThreadId();
		HWND top = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"custom editor test",
		                           WS_POPUP | WS_VISIBLE, -3000, 0, 600, 200, nullptr, nullptr, nullptr, nullptr);
		sci = CreateWindowExW(0, L"Scintilla", L"", WS_CHILD | WS_VISIBLE, 0, 0, 600, 90, top, nullptr, inst, nullptr);
		akel = CreateWindowExW(0, L"AkelEditW", L"", WS_CHILD | WS_VISIBLE, 0, 100, 600, 90, top, nullptr, inst, nullptr);
		ready = true;
		MSG msg;
		while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		DestroyWindow(top);
	});
	while (!ready) Sleep(10);

	auto toUtf8 = [](const std::wstring& s) {
		if (s.empty()) return std::string{};
		std::string out(WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr), '\0');
		WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), (int)out.size(), nullptr, nullptr);
		return out;
	};
	auto setSci = [&](const std::wstring& text, int caretChars = -1, int anchorChars = -1) {
		auto* s = (ScintillaState*)GetWindowLongPtrW(sci, GWLP_USERDATA);
		s->buf = toUtf8(text);
		s->cp = 65001;
		s->pos = caretChars < 0 ? s->buf.size() : toUtf8(text.substr(0, (size_t)caretChars)).size();
		s->anchor = anchorChars < 0 ? s->pos : toUtf8(text.substr(0, (size_t)anchorChars)).size();
	};
	auto setAkel = [&](const std::wstring& text, int caret = -1, int anchor = -1) {
		SendMessageW(akel, WM_SETTEXT, 0, (LPARAM)text.c_str());
		const int end = caret < 0 ? (int)text.size() : caret;
		const int anc = anchor < 0 ? end : anchor;
		SendMessageW(akel, EM_SETSEL, end, anc);
	};

	CComPtr<IUIAutomationElement> elSci, elAkel;
	Expect(SUCCEEDED(uia->ElementFromHandle(sci, &elSci)) && elSci, "Scintilla: UIA element");
	Expect(SUCCEEDED(uia->ElementFromHandle(akel, &elAkel)) && elAkel, "AkelEditW: UIA element");
	UIA_HWND natSci = nullptr, natAkel = nullptr;
	Expect(elSci && SUCCEEDED(elSci->get_CurrentNativeWindowHandle(&natSci)) && natSci != nullptr, "Scintilla: native hwnd");
	Expect(elAkel && SUCCEEDED(elAkel->get_CurrentNativeWindowHandle(&natAkel)) && natAkel != nullptr, "AkelEditW: native hwnd");

	for (int kind = 0; kind < 2; kind++) {
		IUIAutomationElement* el = kind == 0 ? elSci.p : elAkel.p;
		const char* name = kind == 0 ? "Scintilla" : "AkelEditW";
		auto set = [&](const std::wstring& text, int caret = -1, int anchor = -1) {
			if (kind == 0) setSci(text, caret, anchor);
			else setAkel(text, caret, anchor);
		};
		auto check = [&](const char* label, const std::wstring& typed, int expect) {
			std::string full = std::string(name) + ", " + label;
			Field(el, full.c_str(), typed, expect);
		};
		set(L"Hello lkz ");
		check("after a space", L"lkz", 1);
		set(L"lkz");
		check("at the start of the field", L"lkz", 1);
		set(L"First line\r\nlkz ");
		check("at the start of the second line", L"lkz", 1);
		set(L"lkz\r\n");
		check("right after Enter at start", L"lkz", 1);
		set(L"First line\r\nlkz\r\n");
		check("right after Enter on line 2", L"lkz", 1);
		set(L"Привет lkz ");
		check("after Cyrillic word and space", L"lkz", 1);
		set(L"Приветlkz ");
		check("in the middle of Cyrillic+Latin word", L"lkz", 0);
		set(L"Hello wornj");
		check("in the middle of a word", L"nj", 0);
		set(L"Hello wornj and more", 11);
		check("the caret in the middle of the text", L"nj", 0);
		set(L"GJUJLf", 5, 6);
		check("inline autocomplete selected after the caret", L"GJUJL", 1);
	}

	PostThreadMessageW(tid, WM_QUIT, 0, 0);
	ui.join();
	UnregisterClassW(L"Scintilla", inst);
	UnregisterClassW(L"AkelEditW", inst);
}

static void DegenerateCompareEndpoints() {
	// Windows 10 conhost.exe: UiaTextRangeBase::CompareEndpoints returns -1 on an empty degenerate cursor,
	// while GetText(1) checks _degenerate and returns empty (GitHub #4).
	struct FakeTextRange final : IUIAutomationTextRange {
		int cmp = -1;
		const wchar_t* text = L"";
		explicit FakeTextRange(const wchar_t* t) : text(t) {}
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
			if (!ppv) return E_POINTER;
			if (riid == __uuidof(IUnknown) || riid == __uuidof(IUIAutomationTextRange)) {
				*ppv = static_cast<IUIAutomationTextRange*>(this);
				return S_OK;
			}
			*ppv = nullptr;
			return E_NOINTERFACE;
		}
		ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
		ULONG STDMETHODCALLTYPE Release() override { return 1; }
		HRESULT STDMETHODCALLTYPE Clone(IUIAutomationTextRange**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE Compare(IUIAutomationTextRange*, BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE CompareEndpoints(TextPatternRangeEndpoint, IUIAutomationTextRange*, TextPatternRangeEndpoint, int* compVal) override {
			*compVal = cmp;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE ExpandToEnclosingUnit(TextUnit) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE FindAttribute(TEXTATTRIBUTEID, VARIANT, BOOL, IUIAutomationTextRange**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE FindText(BSTR, BOOL, BOOL, IUIAutomationTextRange**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetAttributeValue(TEXTATTRIBUTEID, VARIANT*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetBoundingRectangles(SAFEARRAY**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetEnclosingElement(IUIAutomationElement**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetText(int, BSTR* out) override {
			*out = SysAllocString(text);
			return *out ? S_OK : E_OUTOFMEMORY;
		}
		HRESULT STDMETHODCALLTYPE Move(TextUnit, int, int*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE MoveEndpointByUnit(TextPatternRangeEndpoint, TextUnit, int, int*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE MoveEndpointByRange(TextPatternRangeEndpoint, IUIAutomationTextRange*, TextPatternRangeEndpoint) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE Select() override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE AddToSelection() override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE RemoveFromSelection() override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE ScrollIntoView(BOOL) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetChildren(IUIAutomationElementArray**) override { return E_NOTIMPL; }
	};
	struct FakeTextRangeArray final : IUIAutomationTextRangeArray {
		FakeTextRange* range = nullptr;
		explicit FakeTextRangeArray(FakeTextRange* r) : range(r) {}
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
			if (!ppv) return E_POINTER;
			if (riid == __uuidof(IUnknown) || riid == __uuidof(IUIAutomationTextRangeArray)) {
				*ppv = static_cast<IUIAutomationTextRangeArray*>(this);
				return S_OK;
			}
			*ppv = nullptr;
			return E_NOINTERFACE;
		}
		ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
		ULONG STDMETHODCALLTYPE Release() override { return 1; }
		HRESULT STDMETHODCALLTYPE get_Length(int* len) override { *len = 1; return S_OK; }
		HRESULT STDMETHODCALLTYPE GetElement(int idx, IUIAutomationTextRange** el) override {
			if (idx != 0) return E_INVALIDARG;
			*el = range;
			return S_OK;
		}
	};
	struct FakeTextPattern final : IUIAutomationTextPattern {
		FakeTextRangeArray* arr = nullptr;
		explicit FakeTextPattern(FakeTextRangeArray* a) : arr(a) {}
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
			if (!ppv) return E_POINTER;
			if (riid == __uuidof(IUnknown) || riid == __uuidof(IUIAutomationTextPattern)) {
				*ppv = static_cast<IUIAutomationTextPattern*>(this);
				return S_OK;
			}
			*ppv = nullptr;
			return E_NOINTERFACE;
		}
		ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
		ULONG STDMETHODCALLTYPE Release() override { return 1; }
		HRESULT STDMETHODCALLTYPE RangeFromPoint(POINT, IUIAutomationTextRange**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE RangeFromChild(IUIAutomationElement*, IUIAutomationTextRange**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetSelection(IUIAutomationTextRangeArray** ranges) override {
			*ranges = arr;
			return S_OK;
		}
		HRESULT STDMETHODCALLTYPE GetVisibleRanges(IUIAutomationTextRangeArray**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_DocumentRange(IUIAutomationTextRange**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_SupportedTextSelection(SupportedTextSelection*) override { return E_NOTIMPL; }
	};
	struct FakeElement final : IUIAutomationElement {
		FakeTextPattern* pat = nullptr;
		explicit FakeElement(FakeTextPattern* p) : pat(p) {}
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
			if (!ppv) return E_POINTER;
			if (riid == __uuidof(IUnknown) || riid == __uuidof(IUIAutomationElement)) {
				*ppv = static_cast<IUIAutomationElement*>(this);
				return S_OK;
			}
			*ppv = nullptr;
			return E_NOINTERFACE;
		}
		ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
		ULONG STDMETHODCALLTYPE Release() override { return 1; }
		HRESULT STDMETHODCALLTYPE SetFocus() override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE FindFirst(TreeScope, IUIAutomationCondition*, IUIAutomationElement**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE FindAll(TreeScope, IUIAutomationCondition*, IUIAutomationElementArray**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE FindFirstBuildCache(TreeScope, IUIAutomationCondition*, IUIAutomationCacheRequest*, IUIAutomationElement**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE FindAllBuildCache(TreeScope, IUIAutomationCondition*, IUIAutomationCacheRequest*, IUIAutomationElementArray**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE BuildUpdatedCache(IUIAutomationCacheRequest*, IUIAutomationElement**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetCurrentPropertyValue(PROPERTYID, VARIANT*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetCurrentPropertyValueEx(PROPERTYID, BOOL, VARIANT*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetCachedPropertyValue(PROPERTYID, VARIANT*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetCachedPropertyValueEx(PROPERTYID, BOOL, VARIANT*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetCurrentPatternAs(PATTERNID id, REFIID riid, void** obj) override {
			if (id == UIA_TextPatternId) return pat->QueryInterface(riid, obj);
			*obj = nullptr;
			return E_NOINTERFACE;
		}
		HRESULT STDMETHODCALLTYPE GetCachedPatternAs(PATTERNID, REFIID, void**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetCurrentPattern(PATTERNID, IUnknown**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetCachedPattern(PATTERNID, IUnknown**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetCachedParent(IUIAutomationElement**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetCachedChildren(IUIAutomationElementArray**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentProcessId(int*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentControlType(CONTROLTYPEID*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentLocalizedControlType(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentName(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentAcceleratorKey(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentAccessKey(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentHasKeyboardFocus(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentIsKeyboardFocusable(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentIsEnabled(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentAutomationId(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentClassName(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentHelpText(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentCulture(int*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentIsControlElement(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentIsContentElement(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentIsPassword(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentNativeWindowHandle(UIA_HWND*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentItemType(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentIsOffscreen(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentOrientation(OrientationType*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentFrameworkId(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentIsRequiredForForm(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentItemStatus(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentBoundingRectangle(RECT*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentLabeledBy(IUIAutomationElement**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentAriaRole(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentAriaProperties(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentIsDataValidForForm(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentControllerFor(IUIAutomationElementArray**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentDescribedBy(IUIAutomationElementArray**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentFlowsTo(IUIAutomationElementArray**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CurrentProviderDescription(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedProcessId(int*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedControlType(CONTROLTYPEID*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedLocalizedControlType(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedName(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedAcceleratorKey(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedAccessKey(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedHasKeyboardFocus(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedIsKeyboardFocusable(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedIsEnabled(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedAutomationId(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedClassName(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedHelpText(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedCulture(int*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedIsControlElement(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedIsContentElement(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedIsPassword(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedNativeWindowHandle(UIA_HWND*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedItemType(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedIsOffscreen(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedOrientation(OrientationType*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedFrameworkId(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedIsRequiredForForm(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedItemStatus(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedBoundingRectangle(RECT*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedLabeledBy(IUIAutomationElement**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedAriaRole(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedAriaProperties(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedIsDataValidForForm(BOOL*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedControllerFor(IUIAutomationElementArray**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedDescribedBy(IUIAutomationElementArray**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedFlowsTo(IUIAutomationElementArray**) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE get_CachedProviderDescription(BSTR*) override { return E_NOTIMPL; }
		HRESULT STDMETHODCALLTYPE GetClickablePoint(POINT*, BOOL*) override { return E_NOTIMPL; }
	};

	FakeTextRange emptyRange(L"");
	FakeTextRangeArray emptyArr(&emptyRange);
	FakeTextPattern emptyPat(&emptyArr);
	FakeElement emptyEl(&emptyPat);
	Expect(FieldText::HasSelection(&emptyEl, L"ghbdtn") == false, "CompareEndpoints -1 with empty GetText: no selection");

	FakeTextRange nonEmptyRange(L"x");
	FakeTextRangeArray nonEmptyArr(&nonEmptyRange);
	FakeTextPattern nonEmptyPat(&nonEmptyArr);
	FakeElement nonEmptyEl(&nonEmptyPat);
	Expect(FieldText::HasSelection(&nonEmptyEl, L"ghbdtn") == true, "CompareEndpoints -1 with non-empty GetText: selection");
	Expect(!FieldText::HasSelection(nullptr).has_value(), "null element: unknown (nullopt)");
}

int main(int argc, char** argv) {
	SetConsoleOutputCP(CP_UTF8);
	CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	if (FAILED(uia.CoCreateInstance(CLSID_CUIAutomation8))) uia.CoCreateInstance(CLSID_CUIAutomation);
	Rule();
	DegenerateCompareEndpoints();
	OwnFields();
	CustomEditorFields();
	// The field in focus now (any program): what it tells about its caret - not the text, only its length and the kind
	// of the character before the caret.
	if (argc > 1 && strcmp(argv[1], "--focused") == 0) {
		CComPtr<IUIAutomationElement> el;
		uia->GetFocusedElement(&el);
		CComBSTR fw, cls;
		CONTROLTYPEID ct = 0;
		int pid = 0;
		if (el) {
			el->get_CurrentFrameworkId(&fw);
			el->get_CurrentClassName(&cls);
			el->get_CurrentControlType(&ct);
			el->get_CurrentProcessId(&pid);
		}
		CComPtr<IUIAutomationTextPattern2> tp2;
		CComPtr<IUIAutomationTextRange> caret;
		BOOL active = FALSE;
		if (el && SUCCEEDED(el->GetCurrentPatternAs(UIA_TextPattern2Id, IID_PPV_ARGS(&tp2))) && tp2)
			tp2->GetCaretRange(&active, &caret);
		std::wstring before;
		bool atStart = false;
		const bool ok = FieldText::BeforeCaret(el, 20, before, atStart);
		const wchar_t last = before.empty() ? 0 : before.back();
		printf("focused: pid %d, framework %ls, class %ls, type %d; TextPattern2 %d, caret %d, active %d; BeforeCaret %d, "
		       "%zu characters%s, the last %s\n",
		       pid, fw ? (const wchar_t*)fw : L"", cls ? (const wchar_t*)cls : L"", ct, tp2 != nullptr, caret != nullptr,
		       active, ok, before.size(), atStart ? " (the whole text before it)" : "",
		       !last ? "-" : iswspace(last) ? "a space" : TwoCaps::IsLetter(last) ? "a letter" : "a sign");
	}
	printf(failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
	return failures ? 1 : 0;
}
