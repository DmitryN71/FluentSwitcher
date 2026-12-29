#include "CaretProbe.h"

void CaretProbe::Run(std::shared_ptr<State> st) {
	CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	{
		CComPtr<IUIAutomation> uia;
		if (FAILED(uia.CoCreateInstance(CLSID_CUIAutomation8))) {
			uia.CoCreateInstance(CLSID_CUIAutomation);
		}
		CComPtr<IUIAutomation2> uia2;
		if (uia && SUCCEEDED(uia->QueryInterface(IID_PPV_ARGS(&uia2))) && uia2) {
			// Зависшая программа держит нас не дольше полсекунды.
			uia2->put_ConnectionTimeout(500);
			uia2->put_TransactionTimeout(500);
		}
		while (true) {
			Request req;
			{
				std::unique_lock lock(st->mtx);
				st->cv.wait(lock, [&] { return st->has || st->stop; });
				if (st->stop) break;
				req = st->req;
				st->has = false;
			}
			Result res{ .seq = req.seq };
			RECT rc{};
			CComPtr<IUIAutomationElement> focused;
			if (req.browser) {
				res = BrowserCaret(uia, req);
			}
			else if (req.qt && uia && Editable(uia, req, res.type, res.state, focused) != 1) {
				res.how = "not a text field (Qt)";
			}
			else if (req.qt && req.system) {
				res = { req.seq, true, req.systemRc, "caret (Qt text field)" };
			}
			else if (!req.uiaFirst && Msaa(req.focus, rc)) {
				res = { req.seq, true, rc, "msaa" };
			}
			else if (uia) {
				DWORD elPid = 0;
				HWND elHwnd = nullptr;
				if (ResolveFocus(uia, req, focused, elPid, &elHwnd)) {
					if (Chromium(focused)) {
						res = BrowserCaret(uia, req, focused, elPid, elHwnd);
					}
					else if (UiaCaret(focused, rc, false, uia)) {
						res = { req.seq, true, rc, "uia" };
						res.elPid = elPid;
					}
				}
				if (!res.ok && !res.browser && req.uiaFirst && !req.uiaOnly && Msaa(req.focus, rc)) {
					res = { req.seq, true, rc, "msaa" };
				}
			}
			else if (req.uiaFirst && !req.uiaOnly && Msaa(req.focus, rc)) {
				res = { req.seq, true, rc, "msaa" };
			}
			{
				std::lock_guard lock(st->mtx);
				st->res = res;
			}
			PostMessage(st->notify, CaretFlagDetails::WM_ProbeDone, 0, 0);
		}
		s_focusCache = {};
	}
	CoUninitialize();
	{
		std::lock_guard lock(st->mtx);
		st->done = true;
	}
	st->doneCv.notify_all();
}

CaretProbe::Result CaretProbe::BrowserCaret(IUIAutomation* uia, const Request& req, CComPtr<IUIAutomationElement> preEl, DWORD prePid, HWND preHwnd) {
	Result res{ .seq = req.seq, .browser = true, .elPid = prePid };
	RECT rc{};
	CComPtr<IUIAutomationElement> el = preEl;
	HWND elHwnd = preHwnd;
	int editable = uia ? Editable(uia, req, res.type, res.state, el, &res.elPid, &elHwnd) : -1;
	// Редактор на странице в Firefox (contenteditable - группа без значения): поле, если у него системная каретка -
	// Firefox заводит её только там, где можно печатать (и в тексте страницы при F7, но страница - Document "только
	// для чтения").
	// Chromium (браузеры, eM Client, Electron) редактор (contenteditable) описывает так же, а всё, где печатать
	// нельзя, - "только для чтения" (страница, текст): группа без этого - поле; каретка внутри неё проверяется ниже.
	if (editable == 2) editable = req.system || Chromium(el) ? 1 : 0;
	// Поиск со списком под ним (aria-activedescendant): страница называет фокусом подсвеченный пункт списка, а
	// печатают в поле над ним (поиск разговоров в Antigravity - Дмитрий 19.11.2026: флажка не было, появлялся на миг,
	// пока список перерисовывался). Поле - то, где каретка, и оно управляет списком с этим пунктом (ComboOfItem).
	bool listBox = false;
	if (editable == 0 && el && res.type == UIA_ListItemControlTypeId && !req.system && Chromium(el)) {
		CComPtr<IUIAutomationElement> box;
		if (ComboOfItem(uia, el, req.focus, box)) {
			el = box;
			editable = 1;
			listBox = true;
		}
	}
	// Firefox без специальных возможностей ("Запретить службам специальных возможностей доступ к браузеру",
	// accessibility.force_disabled - бывает в "усиленных" настройках): про страницу он ничего не говорит, в фокусе
	// для UI Automation - само окно. Тогда, как до 1.4.2, - его системная каретка, без проверки поля.
	const bool blind = editable != 1 && req.system && !Speaks(el);
	const char* how = nullptr;
	if (blind) {
		rc = req.systemRc;
		res = { req.seq, true, rc, "caret, no accessibility", res.type, res.state, {}, true, res.elPid };
	}
	else if (editable != 1) {
		res.how = editable == 0 ? "not a text field" : "no focus";
	}
	else if (req.system) {
		rc = req.systemRc;
		how = "caret";
	}
	else if (Msaa(req.focus, rc)) {
		how = listBox ? "msaa, the box of the list" : "msaa";
	}
	else if (elHwnd && elHwnd != req.focus && Msaa(elHwnd, rc)) {
		how = "msaa";
	}
	else if (UiaCaret(el, rc, true, uia)) {
		how = "uia";
	}
	else {
		res.how = "text field, no caret";
	}
	if (how) {
		if (Inside(uia, el, rc)) res = { req.seq, true, rc, how, res.type, res.state, {}, true, res.elPid };
		// Поле поиска на домашней странице Firefox - кнопка с нарисованной кареткой: набор Firefox отдаёт адресной
		// строке, а системную каретку ставит в то поле на странице. Фокус в адресной строке, своя каретка Firefox - не
		// в ней: это оно (в адресной строке, куда щёлкнули, каретка всегда внутри).
		else if (req.system && Handoff(el)) res = { req.seq, true, rc, "caret (search on the page)", res.type, res.state, {}, true, res.elPid };
		else res.how = "caret outside the field or the page";
	}
	// Что браузер считает фокусом и где каретка - в журнал (по нему видно, почему флажок есть или нет).
	wchar_t cls[64] = {};
	GetClassNameW(req.focus, cls, 64);
	RECT box{};
	BOOL kb = FALSE;
	CComBSTR fw;
	if (el) {
		el->get_CurrentBoundingRectangle(&box);
		el->get_CurrentHasKeyboardFocus(&kb);
		el->get_CurrentFrameworkId(&fw);
	}
	res.detail = std::format("browser {}: {} type {} state 0x{:x} keyboard {} field ({},{})-({},{}) caret ({},{})-({},{}) -> {}",
		StrUtils::Convert(std::wstring(cls)), StrUtils::Convert(std::wstring(fw ? (const wchar_t*)fw : L"")), res.type,
		res.state, kb != FALSE, box.left, box.top, box.right, box.bottom, rc.left, rc.top, rc.right, rc.bottom,
		res.ok ? res.how : (*res.how ? res.how : "no caret"));
	return res;
}

bool CaretProbe::Speaks(IUIAutomationElement* el) {
	CComBSTR fw;
	if (!el || FAILED(el->get_CurrentFrameworkId(&fw)) || !fw) return false;
	return wcscmp(fw, L"Gecko") == 0 || wcscmp(fw, L"Chrome") == 0;
}

bool CaretProbe::Handoff(IUIAutomationElement* el) {
	CComBSTR fw, cls;
	return el && SUCCEEDED(el->get_CurrentFrameworkId(&fw)) && fw && wcscmp(fw, L"Gecko") == 0 &&
		SUCCEEDED(el->get_CurrentClassName(&cls)) && cls && wcsstr(cls, L"urlbar") != nullptr;
}

bool CaretProbe::Chromium(IUIAutomationElement* el) {
	CComBSTR fw;
	return el && SUCCEEDED(el->get_CurrentFrameworkId(&fw)) && fw && wcscmp(fw, L"Chrome") == 0;
}

bool CaretProbe::ComboOfItem(IUIAutomation* uia, IUIAutomationElement* item, HWND focus, CComPtr<IUIAutomationElement>& box) {
	RECT caret{}, itemRc{};
	int itemPid = 0;
	if (!uia || !Msaa(focus, caret) || FAILED(item->get_CurrentBoundingRectangle(&itemRc)) ||
		FAILED(item->get_CurrentProcessId(&itemPid)))
		return false;
	CComPtr<IUIAutomationElement> at;
	if (FAILED(uia->ElementFromPoint({ caret.left, (caret.top + caret.bottom) / 2 }, &at)) || !at) return false;
	CONTROLTYPEID ct = 0;
	int pid = 0;
	if (FAILED(at->get_CurrentControlType(&ct)) || (ct != UIA_EditControlTypeId && ct != UIA_ComboBoxControlTypeId) ||
		FAILED(at->get_CurrentProcessId(&pid)) || pid != itemPid)
		return false;
	CComPtr<IUIAutomationValuePattern> value;
	BOOL readOnly = TRUE;
	if (FAILED(at->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(&value))) || !value ||
		FAILED(value->get_CurrentIsReadOnly(&readOnly)) || readOnly)
		return false;
	CComPtr<IUIAutomationElementArray> controls;
	int n = 0;
	if (FAILED(at->get_CurrentControllerFor(&controls)) || !controls || FAILED(controls->get_Length(&n))) return false;
	for (int i = 0; i < n && i < 8; i++) {
		CComPtr<IUIAutomationElement> list;
		RECT r{};
		if (SUCCEEDED(controls->GetElement(i, &list)) && list && SUCCEEDED(list->get_CurrentBoundingRectangle(&r)) &&
			itemRc.left >= r.left - 2 && itemRc.right <= r.right + 2 && itemRc.top >= r.top - 2 && itemRc.bottom <= r.bottom + 2) {
			box = at;
			return true;
		}
	}
	return false;
}

bool CaretProbe::Msaa(HWND focus, RECT& rc) {
	if (!focus) return false;
	// Защита от зависшего окна: AccessibleObjectFromWindow не имеет таймаута и вешал бы флажок везде.
	if (!SendMessageTimeoutW(focus, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 150, nullptr)) return false;
	CComPtr<IAccessible> acc;
	if (FAILED(AccessibleObjectFromWindow(focus, (DWORD)OBJID_CARET, IID_IAccessible, (void**)&acc)) || !acc) {
		return false;
	}
	long x = 0, y = 0, w = 0, h = 0;
	VARIANT self;
	self.vt = VT_I4;
	self.lVal = CHILDID_SELF;
	// Каретка в 2-3 точки - не каретка текста: Telegram (Qt) ставит такую над строкой для окна ввода иероглифов, а его
	// каретку говорит UI Automation (Дмитрий 08.10.2026: флажок прыгал из-под каретки на строку).
	if (FAILED(acc->accLocation(&x, &y, &w, &h, self)) || h < 4 || (x == 0 && y == 0)) {
		return false;
	}
	rc = { x, y, x + 1, y + h };
	return true;
}

bool CaretProbe::Rects(IUIAutomationTextRange* range, RECT& out, bool last) {
	SAFEARRAY* sa = nullptr;
	if (FAILED(range->GetBoundingRectangles(&sa)) || !sa) return false;
	bool ok = false;
	double* d = nullptr;
	LONG lo = 0, hi = -1;
	SafeArrayGetLBound(sa, 1, &lo);
	SafeArrayGetUBound(sa, 1, &hi);
	LONG count = (hi - lo + 1) / 4;
	if (count > 0 && SUCCEEDED(SafeArrayAccessData(sa, (void**)&d))) {
		double* r = d + (last ? (count - 1) * 4 : 0);
		if (r[3] > 1) {
			out = { (LONG)r[0], (LONG)r[1], (LONG)(r[0] + r[2]), (LONG)(r[1] + r[3]) };
			ok = true;
		}
		SafeArrayUnaccessData(sa);
	}
	SafeArrayDestroy(sa);
	return ok;
}

bool CaretProbe::BelongsToRequest(IUIAutomation* uia, IUIAutomationElement* el, const Request& req, DWORD& outPid, HWND* outHwnd) {
	int elPid = 0;
	if (!el || FAILED(el->get_CurrentProcessId(&elPid))) return false;
	outPid = (DWORD)elPid;
	if (outPid == req.pid || (req.focusPid && outPid == req.focusPid)) return true;
	if (!req.fg) return false;
	auto inFg = [&](HWND h) {
		return h && (h == req.fg || GetAncestor(h, GA_ROOT) == req.fg);
	};
	UIA_HWND raw = nullptr;
	if (SUCCEEDED(el->get_CurrentNativeWindowHandle(&raw)) && raw) {
		HWND h = (HWND)raw;
		if (inFg(h)) {
			if (outHwnd) *outHwnd = h;
			return true;
		}
	}
	CComPtr<IUIAutomationTreeWalker> walker;
	if (!uia || FAILED(uia->get_ControlViewWalker(&walker)) || !walker) return false;
	const HWND desktop = GetDesktopWindow();
	CComPtr<IUIAutomationElement> cur = el;
	HWND foundHwnd = nullptr;
	for (int depth = 0; depth < 40 && cur; depth++) {
		CComPtr<IUIAutomationElement> parent;
		if (FAILED(walker->GetParentElement(cur, &parent)) || !parent) break;
		cur = parent;
		UIA_HWND ph = nullptr;
		if (SUCCEEDED(cur->get_CurrentNativeWindowHandle(&ph)) && ph) {
			HWND h = (HWND)ph;
			if (h == desktop) break;
			if (inFg(h)) {
				if (outHwnd) *outHwnd = foundHwnd ? foundHwnd : h;
				return true;
			}
			if (!foundHwnd) foundHwnd = h;
		}
		int ancPid = 0;
		if (SUCCEEDED(cur->get_CurrentProcessId(&ancPid)) && (DWORD)ancPid == req.pid) {
			if (ph && !inFg((HWND)ph)) return false;
			if (outHwnd && foundHwnd && inFg(foundHwnd)) *outHwnd = foundHwnd;
			return true;
		}
	}
	return false;
}

bool CaretProbe::ResolveFocus(IUIAutomation* uia, const Request& req, CComPtr<IUIAutomationElement>& el, DWORD& outPid, HWND* outHwnd) {
	if (!uia || FAILED(uia->GetFocusedElement(&el)) || !el) return false;
	// WhatsApp (WinUI 3 со страницей Chromium внутри): Windows называет фокусом рамку - мост WinUI или окно
	// Chrome_WidgetWin_0, не в фокусе и без размеров, - а поле ввода на странице есть в дереве самого окна.
	if (CComPtr<IUIAutomationElement> inner = FocusInWindow(uia, req.focus, el)) {
		el = inner;
		int innerPid = 0;
		if (SUCCEEDED(el->get_CurrentProcessId(&innerPid))) outPid = (DWORD)innerPid;
		return true;
	}
	return BelongsToRequest(uia, el, req, outPid, outHwnd);
}

int CaretProbe::Editable(IUIAutomation* uia, const Request& req, int& type, DWORD& state, CComPtr<IUIAutomationElement>& el, DWORD* outPid, HWND* outHwnd) {
	if (!el) {
		DWORD elPid = 0;
		if (!ResolveFocus(uia, req, el, elPid, outHwnd)) return -1;
		if (outPid) *outPid = elPid;
	}
	CONTROLTYPEID ct = 0;
	el->get_CurrentControlType(&ct);
	type = ct;
	bool readOnly = false, stateKnown = false;
	CComPtr<IUIAutomationLegacyIAccessiblePattern> legacy;
	if (SUCCEEDED(el->GetCurrentPatternAs(UIA_LegacyIAccessiblePatternId, IID_PPV_ARGS(&legacy))) && legacy &&
		SUCCEEDED(legacy->get_CurrentState(&state))) {
		stateKnown = true;
		readOnly = (state & STATE_SYSTEM_READONLY) != 0;
	}
	CComPtr<IUIAutomationValuePattern> value;
	BOOL valueReadOnly = TRUE;
	const bool hasValue = SUCCEEDED(el->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(&value))) && value &&
		SUCCEEDED(value->get_CurrentIsReadOnly(&valueReadOnly));
	if (readOnly || (hasValue && valueReadOnly && ct != UIA_DocumentControlTypeId)) return 0;
	// Где не печатают, а значение не "только для чтения" и каретка в тексте есть: так Firefox описывает ползунки
	// (полоса прокрутки видео и громкость на YouTube - флажок вставал у места клика: отчёт по почте, Zen, 11.10.2026)
	// и ссылки (флажок у ссылки, открывшей новое окно: форум, WinnyS, Firefox, отчёт 11.10.2026 - в фокусе Hyperlink,
	// каретка в нём).
	if (NotText(ct)) return 0;
	// Скрыт (поле закрыли) или не в фокусе на самом деле: браузер иногда ещё отдаёт прежний элемент.
	BOOL keyboard = FALSE;
	el->get_CurrentHasKeyboardFocus(&keyboard);
	if (stateKnown && (state & (STATE_SYSTEM_INVISIBLE | STATE_SYSTEM_OFFSCREEN))) return 0;
	if (stateKnown && !keyboard && !(state & STATE_SYSTEM_FOCUSED)) return 0;
	if (ct == UIA_EditControlTypeId) return 1;
	if (ct == UIA_DocumentControlTypeId) return stateKnown ? 1 : 0; // страница, которую можно править (редактор)
	// Остальное (поле с подсказками - ComboBox, contenteditable - группа): только с изменяемым значением.
	// Выпадающий список (select) - ComboBox со значением "только для чтения".
	if (hasValue) return valueReadOnly ? 0 : 1;
	CComPtr<IUIAutomationTextPattern> text;
	return ct == UIA_GroupControlTypeId && stateKnown &&
		SUCCEEDED(el->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&text))) && text ? 2 : 0;
}

bool CaretProbe::NotText(CONTROLTYPEID ct) {
	switch (ct) {
	case UIA_ButtonControlTypeId: case UIA_SplitButtonControlTypeId: case UIA_CheckBoxControlTypeId:
	case UIA_RadioButtonControlTypeId: case UIA_HyperlinkControlTypeId: case UIA_SliderControlTypeId:
	case UIA_ScrollBarControlTypeId: case UIA_ProgressBarControlTypeId: case UIA_ThumbControlTypeId:
	case UIA_ImageControlTypeId: case UIA_ListItemControlTypeId: case UIA_TreeItemControlTypeId:
	case UIA_TabItemControlTypeId: case UIA_MenuItemControlTypeId:
		return true;
	}
	return false;
}

CComPtr<IUIAutomationElement> CaretProbe::FocusInWindow(IUIAutomation* uia, HWND focus, IUIAutomationElement* focused) {
	CONTROLTYPEID ct = 0;
	CComBSTR fw;
	BOOL kb = FALSE;
	RECT box{};
	if (!focused || FAILED(focused->get_CurrentControlType(&ct)) || ct != UIA_PaneControlTypeId ||
		FAILED(focused->get_CurrentFrameworkId(&fw)) || !fw || wcscmp(fw, L"Win32") != 0)
		return nullptr;
	focused->get_CurrentHasKeyboardFocus(&kb);
	focused->get_CurrentBoundingRectangle(&box);
	if (kb && box.right > box.left) return nullptr;
	const HWND root = focus ? GetAncestor(focus, GA_ROOT) : nullptr;
	if (!root) return nullptr;
	auto& cache = s_focusCache;
	if (cache.root == root && cache.el) {
		BOOL still = FALSE;
		if (SUCCEEDED(cache.el->get_CurrentHasKeyboardFocus(&still)) && still) return cache.el;
		cache.el = nullptr; // фокус перешёл (поиск чатов - поле сообщения): искать сразу
		cache.missedAt = 0;
	}
	if (cache.root == root && cache.missedAt && GetTickCount64() - cache.missedAt < 500) return nullptr;
	cache.root = root;
	cache.el = nullptr;
	CComPtr<IUIAutomationElement> top;
	CComPtr<IUIAutomationCondition> cond;
	VARIANT yes;
	yes.vt = VT_BOOL;
	yes.boolVal = VARIANT_TRUE;
	CComPtr<IUIAutomationElement> found;
	if (FAILED(uia->ElementFromHandle(root, &top)) || !top ||
		FAILED(uia->CreatePropertyCondition(UIA_HasKeyboardFocusPropertyId, yes, &cond)) || !cond ||
		FAILED(top->FindFirst(TreeScope_Descendants, cond, &found)) || !found) {
		cache.missedAt = GetTickCount64(); // после поиска: он сам бывает дольше полсекунды
		return nullptr;
	}
	cache.el = found;
	cache.missedAt = 0;
	return found;
}

bool CaretProbe::Inside(IUIAutomation* uia, IUIAutomationElement* el, RECT& caret) {
	const LONG slack = std::max<LONG>(4, (caret.bottom - caret.top) / 2), x = caret.left,
	           cy = (caret.top + caret.bottom) / 2;
	auto in = [&](const RECT& r) {
		return r.right > r.left && x >= r.left - slack && x <= r.right + slack && cy >= r.top - slack && cy <= r.bottom + slack;
	};
	RECT box{};
	if (FAILED(el->get_CurrentBoundingRectangle(&box)) || !in(box)) return false;
	const RECT was = caret;
	caret.left = std::clamp(caret.left, box.left, box.right - 1);
	caret.right = caret.left + 1;
	caret.top = std::max(caret.top, box.top);
	caret.bottom = std::min(caret.bottom, box.bottom);
	if (caret.bottom - caret.top < 4) caret = was; // поле ниже строки: как было
	CComPtr<IUIAutomationTreeWalker> walker;
	if (FAILED(uia->get_ControlViewWalker(&walker)) || !walker) return true;
	CComPtr<IUIAutomationElement> cur = el;
	for (int depth = 0; depth < 40 && cur; depth++) {
		CONTROLTYPEID type = 0;
		if (depth > 0 && SUCCEEDED(cur->get_CurrentControlType(&type)) && type == UIA_DocumentControlTypeId) {
			RECT page{};
			return FAILED(cur->get_CurrentBoundingRectangle(&page)) || in(page);
		}
		CComPtr<IUIAutomationElement> parent;
		if (FAILED(walker->GetParentElement(cur, &parent))) break;
		cur = parent;
	}
	return true;
}

int CaretProbe::EditorCaret(IUIAutomationElement* el, IUIAutomationTextPattern* tp, IUIAutomationTextRange* caret, RECT& rc) {
	CComBSTR cls;
	if (FAILED(el->get_CurrentClassName(&cls)) || !cls || wcscmp(cls, L"WpfTextView") != 0) return 0;
	RECT box{}, first{}, line{};
	CComPtr<IUIAutomationTextRangeArray> visible;
	CComPtr<IUIAutomationTextRange> top;
	int n = 0;
	if (FAILED(el->get_CurrentBoundingRectangle(&box)) || box.right <= box.left ||
		FAILED(tp->GetVisibleRanges(&visible)) || !visible || FAILED(visible->get_Length(&n)) || n < 1 ||
		FAILED(visible->GetElement(0, &top)) || !top || !Rects(top, first)) {
		return 0;
	}
	// Первая видимая строка: у своих координат - у нуля (сверху бывает видна только её часть), у экранных - у края
	// редактора. Прокрутка вбок сдвигает строки влево.
	const LONG h = first.bottom - first.top;
	const bool own = first.left <= 8 && std::abs(first.top) <= h + 2;
	const bool screen = std::abs(first.left - box.left) <= 8 && std::abs(first.top - box.top) <= h + 2;
	if (!own || screen) return 0;

	// Строка каретки и сколько символов в ней до каретки. У пустой строки прямоугольника нет (s1n, форум 08.10: флаг
	// на пустой строке стоял у угла экрана; проверка - tools\test_ise, ISE на скрытом рабочем столе): посреди текста
	// он есть у её перевода строки - символа после каретки, в конце текста - строка под предыдущей.
	CComPtr<IUIAutomationTextRange> ln, head, doc;
	CComBSTR text, before;
	auto emptyLine = [&] {
		RECT r{};
		CComPtr<IUIAutomationTextRange> ch, prev;
		if (SUCCEEDED(caret->Clone(&ch)) && ch && SUCCEEDED(ch->ExpandToEnclosingUnit(TextUnit_Character)) && Rects(ch, r)) {
			line = r;
			return true;
		}
		int moved = 0; // ISE отвечает 1 и на шаг назад
		if (SUCCEEDED(ln->Clone(&prev)) && prev && SUCCEEDED(prev->Move(TextUnit_Line, -1, &moved)) && moved != 0 &&
			SUCCEEDED(prev->ExpandToEnclosingUnit(TextUnit_Line)) && Rects(prev, r)) {
			line = { r.left, r.bottom, r.right, r.bottom + (r.bottom - r.top) };
			return true;
		}
		return false;
	};
	if (FAILED(caret->Clone(&ln)) || !ln || FAILED(ln->ExpandToEnclosingUnit(TextUnit_Line)) ||
		!(Rects(ln, line) || emptyLine()) || FAILED(ln->Clone(&head)) || !head ||
		FAILED(head->MoveEndpointByRange(TextPatternRangeEndpoint_End, caret, TextPatternRangeEndpoint_Start)) ||
		FAILED(ln->GetText(-1, &text)) || FAILED(head->GetText(-1, &before))) {
		return -1;
	}
	auto chars = [](const CComBSTR& s) {
		UINT len = s.Length();
		while (len > 0 && (s[len - 1] == L'\r' || s[len - 1] == L'\n')) len--;
		return len;
	};
	const UINT len = chars(text), col = std::min(chars(before), len);
	// Прямоугольник строки с переводом строки в конце шире на символ; у последней строки текста его нет.
	int end = 0;
	const bool last = SUCCEEDED(tp->get_DocumentRange(&doc)) && doc &&
		SUCCEEDED(ln->CompareEndpoints(TextPatternRangeEndpoint_End, doc, TextPatternRangeEndpoint_End, &end)) && end >= 0;
	const UINT cells = len + (last ? 0 : 1);
	const double x = line.left + (cells ? double(line.right - line.left) * col / cells : 0);
	UINT dpiX = 96, dpiY = 96;
	GetDpiForMonitor(MonitorFromRect(&box, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
	const double k = dpiX / 96.0;
	const LONG cx = box.left + std::lround(x * k);
	rc = { cx, box.top + std::lround(line.top * k), cx + 1, box.top + std::lround(line.bottom * k) };
	return rc.bottom > rc.top ? 1 : -1;
}

bool CaretProbe::Placeholder(IUIAutomation* uia, IUIAutomationElement* el, const RECT& box, RECT& out) {
	CComPtr<IUIAutomationTreeWalker> walker;
	if (!uia || FAILED(uia->get_RawViewWalker(&walker)) || !walker) return false;
	bool hint = false, scroll = false;
	RECT r{}, hintRc{}, scrollRc{};
	CComPtr<IUIAutomationElement> child;
	walker->GetFirstChildElement(el, &child);
	for (int i = 0; child && i < 16 && !hint; i++) {
		CONTROLTYPEID ct = 0;
		CComBSTR cls;
		if (SUCCEEDED(child->get_CurrentBoundingRectangle(&r)) && r.bottom - r.top >= 4 && r.left >= box.left &&
			r.left < box.right && r.top >= box.top && r.bottom <= box.bottom) {
			if (SUCCEEDED(child->get_CurrentControlType(&ct)) && ct == UIA_TextControlTypeId) {
				hint = true;
				hintRc = r;
			}
			else if (!scroll && SUCCEEDED(child->get_CurrentClassName(&cls)) && cls && wcscmp(cls, L"ScrollViewer") == 0) {
				scroll = true;
				scrollRc = r;
			}
		}
		CComPtr<IUIAutomationElement> next;
		walker->GetNextSiblingElement(child, &next);
		child = next;
	}
	if (hint) {
		out = hintRc;
		return true;
	}
	CComBSTR fw;
	if (!scroll || FAILED(el->get_CurrentFrameworkId(&fw)) || !fw || wcscmp(fw, L"XAML") != 0)
		return false;
	r = scrollRc;
	UINT dpiX = 96, dpiY = 96;
	GetDpiForMonitor(MonitorFromRect(&box, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
	out = { r.left + MulDiv(10, dpiX, 96), r.top + MulDiv(5, dpiY, 96), r.left + MulDiv(10, dpiX, 96) + 1,
		r.bottom - MulDiv(5, dpiY, 96) };
	return out.bottom - out.top >= 4;
}

bool CaretProbe::UiaCaret(IUIAutomationElement* el, RECT& rc, bool editable, IUIAutomation* uia) {
	CComPtr<IUIAutomationTextRange> range;
	CComPtr<IUIAutomationTextPattern2> tp2;
	CComPtr<IUIAutomationTextPattern> tp;
	if (SUCCEEDED(el->GetCurrentPatternAs(UIA_TextPattern2Id, IID_PPV_ARGS(&tp2))) && tp2) {
		BOOL active = FALSE;
		tp2->GetCaretRange(&active, &range);
		tp = tp2;
	}
	if (!tp) {
		el->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&tp));
	}
	if (!range && tp) {
		// Без TextPattern2: конец выделения (пустое выделение - и есть каретка).
		CComPtr<IUIAutomationTextRangeArray> sel;
		int n = 0;
		if (SUCCEEDED(tp->GetSelection(&sel)) && sel && SUCCEEDED(sel->get_Length(&n)) && n > 0 &&
			SUCCEEDED(sel->GetElement(0, &range)) && range) {
			range->MoveEndpointByRange(TextPatternRangeEndpoint_Start, range, TextPatternRangeEndpoint_End);
		}
	}

	if (range && tp) {
		const int editor = EditorCaret(el, tp, range, rc);
		if (editor != 0) return editor > 0;
	}

	RECT r{};
	if (range) {
		if (Rects(range, r)) {
			rc = { r.left, r.top, r.left + 1, r.bottom };
			return true;
		}
		// Пустой диапазон часто без прямоугольника: символ после каретки - она у его левого края... В конце текста
		// символа после неё нет, и Telegram (Qt), поле поиска Проводника расширяют диапазон назад, до символа перед
		// ней: тогда она у его правого края (Дмитрий 10.10.2026: в пустом поле флажок на месте, а после первой буквы
		// не сдвигается - всё время на букву левее; форум, AlexPORTrb, s1n).
		CComPtr<IUIAutomationTextRange> ch;
		if (SUCCEEDED(range->Clone(&ch)) && ch && SUCCEEDED(ch->ExpandToEnclosingUnit(TextUnit_Character)) && Rects(ch, r)) {
			int cmp = 0;
			const bool behind = SUCCEEDED(ch->CompareEndpoints(TextPatternRangeEndpoint_Start, range,
				TextPatternRangeEndpoint_Start, &cmp)) && cmp < 0;
			rc = behind ? RECT{ r.right, r.top, r.right + 1, r.bottom } : RECT{ r.left, r.top, r.left + 1, r.bottom };
			return true;
		}
		// ...а в конце текста - символ перед ней, каретка у его правого края.
		ch.Release();
		int moved = 0;
		if (SUCCEEDED(range->Clone(&ch)) && ch &&
			SUCCEEDED(ch->MoveEndpointByUnit(TextPatternRangeEndpoint_Start, TextUnit_Character, -1, &moved)) &&
			moved == -1 && Rects(ch, r)) {
			rc = { r.right, r.top, r.right + 1, r.bottom };
			return true;
		}
	}

	// Символов у каретки нет: поле пустое или программа не говорит, где они (поля адреса и темы в eM Client).
	// Только для полей ввода: текст есть - каретка в его конце (при наборе она там); нет - у левого края.
	CONTROLTYPEID type = 0;
	if (!editable &&
		(FAILED(el->get_CurrentControlType(&type)) || (type != UIA_EditControlTypeId && type != UIA_DocumentControlTypeId))) {
		return false;
	}
	CComPtr<IUIAutomationTextRange> doc;
	if (tp && SUCCEEDED(tp->get_DocumentRange(&doc)) && doc && Rects(doc, r, true)) {
		rc = { r.right, r.top, r.right + 1, r.bottom };
		return true;
	}
	RECT box{};
	if (FAILED(el->get_CurrentBoundingRectangle(&box)) || box.bottom - box.top < 8 || box.right <= box.left) return false;
	if (Placeholder(uia, el, box, r)) {
		rc = { r.left, r.top, r.left + 1, r.bottom };
		return true;
	}
	// Высота строки: размер шрифта поля (UI Automation) с межстрочным, нет его - 20 точек при 96 dpi.
	UINT dpiX = 96, dpiY = 96;
	GetDpiForMonitor(MonitorFromRect(&box, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
	LONG line = MulDiv(20, dpiY, 96);
	VARIANT size;
	VariantInit(&size);
	if (doc && SUCCEEDED(doc->GetAttributeValue(UIA_FontSizeAttributeId, &size)) && size.vt == VT_R8 && size.dblVal > 4 &&
		size.dblVal < 100)
		line = std::lround(size.dblVal * dpiY / 72.0 * 1.3);
	VariantClear(&size);
	const LONG h = box.bottom - box.top;
	// Поле в одну строку (адрес и тема в eM Client): текст посередине. Многострочное - выше трёх строк (WeChat - около
	// семи): однострочное с отступами (40 точек при 10,5 пт) бывает выше двух, и флаг лёг бы на текст.
	if (h <= 3 * line) {
		const LONG pad = std::max<LONG>(2, h / 6);
		rc = { box.left + pad, box.top + pad, box.left + pad + 1, box.bottom - pad };
	}
	else { // в несколько строк (WeChat): первая строка сверху - а не всё поле, флажок вставал под его низ
		const LONG pad = MulDiv(3, dpiX, 96); // текст в WeChat - в 2-3 точках от края поля
		rc = { box.left + pad, box.top + pad, box.left + pad + 1, box.top + pad + line };
	}
	return true;
}
