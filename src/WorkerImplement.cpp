#include "WorkerInternal.h"
#include "AutoSwitch.h"
#include "WordStart.h"

using namespace WorkerDetail;

void WorkerImplement::ProcessKeyMsg(const Message_KeyType& keyData) {
    // Придержанный Enter / Tab ещё не дошёл до программы - ждать после него нечего (SettleBeforeErase).
    if (!keyData.held_end) m_keyAt = GetTickCount64();
    m_holdId = keyData.hold || keyData.held_end ? keyData.holdId : 0;
    m_caretBase = KeyHold::caretMoves;
    struct Release {
        unsigned id;
        ~Release() { KeyHold::RequestRelease(id); }
    };
    if (keyData.held_end) {
        m_cleanSingleKey = false;
        // Хук придержал Enter / Tab после слова (и Shift+Enter, Ctrl+Enter): исправить и отпустить. Сама клавиша придёт
        // потом, как обычный набор. Модификатор, отпущенный на время исправления (LiftHeldMods), - нажать снова до того:
        // придержанный Enter уйдёт с ним, а отпускание его пальцем придёт за ним (хук держит и его).
        Release release{ keyData.holdId };
        m_heldMods.clear();
        for (TKeyCode k : keyData.cur_hotKey)
            if (CHotKey::IsKnownMods(k)) m_heldMods.push_back(k);
        const bool ended = AutoSwitchLastWord(false);
        if (!ended) FixTwoCaps(false);
        // Enter после слова, которое движок переключил (сейчас или посреди набора; и число - FixNumberSigns): Backspace сразу
        // после него стирает это переключение (m_lastSwitchTotal). Tab - в другое поле: там стирают своё.
        const bool switchedWord = ended || (m_autoSwitched.early && m_autoSwitched.ends == m_wordEnds);
        m_lastSwitchTotal = keyData.vkCode == VK_RETURN && switchedWord ? m_cycleList.Total() : SIZE_MAX;
        // Только пока придержка наша: отнятую (щелчок, другое окно, таймаут) хук уже отпускает сам, и нажатый снова
        // модификатор мог бы остаться нажатым - его отпускание пальцем уже ушло.
        if (m_heldModsUp && KeyHold::Allowed(keyData.holdId)) {
            InputSender sender;
            for (TKeyCode k : m_heldMods) sender.Add(k, KEY_STATE_DOWN);
            sender.Send();
        }
        m_heldMods.clear();
        m_heldModsUp = false;
        AutoWordEnd();
        return;
    }
    TKeyCode vkCode = keyData.vkCode;
    auto scan_ext = keyData.scan_ext;

    const auto& cur_hotkey = keyData.cur_hotKey;

    LOG_ANY("ProcessKeyMsg {} curState={}", LogKey(vkCode), LogHotKey(cur_hotkey));

    m_is_last_caps =
        keyData.is_caps;  // сохраним последнее известное значение. Нажатие caps по идее должно нам привести сюда.

    if (CHotKey::IsKnownMods(vkCode)) {
        if (CHotKey::Normalize(vkCode) != VK_SHIFT) m_cleanSingleKey = false;
        if (keyData.hold) KeyHold::RequestRelease(keyData.holdId); // не бывает (держат после буквы и пробела), но не держать зря
        return;  // не очищаем текущий буфер нажатых клавиш так как они могут быть частью наших хот-кеев
    }

    // if (keyData.hk != hk_NULL) { // это событие down для нашей hot key up.
    //	if (!IsNeedSavedWords(keyData.hk)) {
    //		ClearAllWords();
    //	}
    //	return; // пропуск.
    // }

    TKeyBaseInfo key{
        .vk_code = vkCode,
        .scan_code = scan_ext,
        .is_shift = cur_hotkey.HasMod(VK_SHIFT),
        .is_caps = keyData.is_caps,
    };
    auto get_lay = [this] {
        CheckCurLay();  // попробуем добавить получение текущей раскладки на каждое нажатие для более точного
                        // определения символа (ради capslock handle).
        return topWndInfo2.lay;
    };
    key.type = AnalizeTyped(cur_hotkey, vkCode, scan_ext, get_lay, key);

    switch (key.type) {
        case KEYTYPE_BACKSPACE: {
            // Опечатку поправили в набираемом слове - оно проверяется как обычно: буфер стёр ту же букву (Дмитрий,
            // 13.10.2026: "афсс", Backspace, "удшаею" - "facelift." не переключалось никогда). Не проверяется слово, где
            // Backspace стёр больше него (пробел, Tab, слово перед ним: на экране может быть не то, что в буфере; Tab мог
            // увести в другое поле), или то, что движок в нём уже переключил посреди набора (стирают, может быть, его
            // ошибку). Буфер пуст - стёрто то, чего здесь не набирали (после щелчка, в новом поле: выделенный адрес в
            // браузере): как после щелчка - спросить поле, что перед курсором (WorldTroll на форуме, 26.10.2026: стёр адрес
            // Backspace - первое слово до пробела не переключалось). Кроме стирания сразу после Enter, которым кончилось
            // переключённое слово (Enter очистил буфер, после него ничего не набирали, курсор не уходил): стирают его.
            const bool empty = !m_cycleList.HasAnySymbol();
            const bool switchedHere = m_autoSwitched.early && m_autoSwitched.ends == m_wordEnds;
            if (switchedHere || m_cycleList.EndsWithBoundary() || (empty && m_cycleList.Total() == m_lastSwitchTotal))
                m_autoWord.backspace = true;
            else if (empty) {
                m_autoWord.moved = true;
                m_autoWord.boundary = -1;
            }
            const ULONGLONG now = GetTickCount64();
            m_backtrack.OnBackspace(now);
            // Пункт 2.3: отменил автопереключение по Shift×2 и тут же стер слово Backspace-ом (<= 5 с) -
            // значит это была опечатка, а не нужное слово: снять засчёт, чтобы опечатки не лезли в "Не переключать".
            if (!m_lastUndo.word.empty() && !m_lastUndo.unlearned && !m_lastUndo.typedAfter &&
                now - m_lastUndo.at <= 5000) {
                m_lastUndo.backspaces++;
                const size_t threshold = (std::max<size_t>)(2, m_lastUndo.len > 0 ? m_lastUndo.len - 1 : 2);
                if (m_lastUndo.backspaces >= threshold) {
                    m_lastUndo.unlearned = true;
                    LOG_ANY(L"autoswitch: undo of {} cancelled (erased by Backspace)", m_lastUndo.word);
                    PostWord(WM_AutoSwitchUnlearn, m_lastUndo.word);
                }
            }
            if (m_pendingEarlyUndo.active) {
                m_pendingEarlyUndo.backspaces++;
                if (m_pendingEarlyUndo.backspaces >= 2) m_pendingEarlyUndo = {};
            }
            m_cleanSingleKey = false;
            m_cycleList.DeleteLastSymbol();
            break;
        }
        default: {
            bool is_shift = cur_hotkey.HasMod(VK_SHIFT);

            // todo: так это не работает. Нужно добавлять Shift только буквам (сложно) или временно включать/отключать
            // capslock.
            // if (keyData.is_caps) is_shift = !is_shift;

            m_cycleList.AddKeyToList(key, topWndInfo2.lay);
            if (!m_lastUndo.word.empty() && key.type != KEYTYPE_SPACE)
                m_lastUndo.typedAfter = true;
            m_cleanSingleKey = m_cycleList.Size() == 1 &&
                Utils::is_in(key.type, KEYTYPE_LETTER, KEYTYPE_LETTER_OR_CUSTOM) &&
                !cur_hotkey.HasMod(VK_CONTROL) && !cur_hotkey.HasMod(VK_MENU) && !cur_hotkey.HasMod(VKE_WIN);
            break;
        }
        case KEYTYPE_COMMAND_NO_CLEAR:
            m_cleanSingleKey = false;
            break;
        case KEYTYPE_NONE:
        case KEYTYPE_COMMAND_CLEAR: {
            // Enter после слова, переключённого посреди набора (не придержанный: в конце проверять было нечего) - как
            // придержанный (held_end); после придержанного сам он и пришёл - метка уже есть.
            if (vkCode == VK_RETURN && m_autoSwitched.early && m_autoSwitched.ends == m_wordEnds)
                m_lastSwitchTotal = m_cycleList.Total();
            ClearAllWords();
            // Enter, Esc - конец слова; стрелки, Home, End, Delete, сочетания - курсор мог переехать.
            if (Utils::is_in(vkCode, VK_RETURN, VK_ESCAPE))
                AutoWordEnd();
            else
                CaretMoved();
            break;
        }
    }
    if (key.type == KEYTYPE_SPACE && vkCode == VK_SPACE) KeepUndoOverSpace();

    if (keyData.hold) {
        // Хук придерживает нажатия после этого пробела (или буквы посреди слова): решить и отпустить, что бы ни случилось.
        // Нажатый модификатор (Shift при наборе ПРОПИСНЫМИ: "ЦУФЕРУК" - "WEATHER", "GJUJLF" - "ПОГОДА"; Дмитрий, 30.10.2026)
        // на время стирания и смены раскладки отпускается (LiftHeldMods) и нажимается снова до отпускания придержки.
        Release release{ keyData.holdId };
        m_heldMods.clear();
        for (TKeyCode k : keyData.cur_hotKey)
            if (CHotKey::IsKnownMods(k)) m_heldMods.push_back(k);
        if (keyData.sign || keyData.early) {
            // Знак после слова в другой раскладке - слово целиком; не он - посреди слова, если это буква там.
            const bool switched = keyData.sign && AutoSwitchAtSign();
            // ДВе ЗАглавные - и на знаке после слова, не дожидаясь пробела: "OLd." - "Old." (Дмитрий 08.10.2026).
            if (!switched && keyData.sign) FixTwoCaps(false, true);
            if (!switched && keyData.early) AutoSwitchEarly();
        }
        else if (!AutoSwitchLastWord())
            FixTwoCaps();
        if (m_heldModsUp && KeyHold::Allowed(keyData.holdId)) {
            InputSender sender;
            for (TKeyCode k : m_heldMods) sender.Add(k, KEY_STATE_DOWN);
            sender.Send();
        }
        m_heldMods.clear();
        m_heldModsUp = false;
    }
    if (key.type == KEYTYPE_SPACE) AutoWordEnd();
}

// TStatus ClipHasTextFormating(bool& fres)
//{
//	fres = false;
//
//	CAutoClipBoard clip;
//	IFS_RET(Open2(clip));
//
//	UINT format = 0;
//	while (1)
//	{
//		format = EnumClipboardFormats(format);
//		//LOG_ANY(L"Found format %u", format);
//		if (format == 0)
//		{
//			break;
//		}
//		if (format >= 40000)
//		{
//			fres = true;
//			break;
//		}
//	}
//
//	RETURN_SUCCESS;
// }


bool WorkerImplement::IsNotepad() const {
    if (ForegroundProgram() != L"notepad.exe") return false;
    const HWND fg = GetForegroundWindow();
    if (!fg) return false;
    // Пауза нужна только новому XAML-Блокноту Windows 11 (NotepadTextBox / RichEditD2DPT), а не классическому Edit в Win10.
    if (FindWindowExW(fg, nullptr, L"NotepadTextBox", nullptr) ||
        FindWindowExW(fg, nullptr, L"RichEditD2DPT", nullptr))
        return true;
    if (topWndInfo2.hwnd_default) {
        wchar_t cls[64] = {};
        if (GetClassNameW(topWndInfo2.hwnd_default, cls, 64))
            return _wcsicmp(cls, L"RichEditD2DPT") == 0 || _wcsicmp(cls, L"NotepadTextBox") == 0;
    }
    return false;
}


void WorkerImplement::ChangeForeground(HWND hwnd) {
    LOG_ANY(L"Now foreground hwnd={}", (void*)hwnd);
    // Флаг на указателе мыши "ненадолго" - и после смены окна, как флаг у текстового курсора (Дмитрий, 16.10.2026: "сразу
    // после запуска Блокнота или Word он не появляется, нужно сначала переключить раскладку").
    PostGuiMessage(WM_ForegroundChanged, 0, 0);
    // Обновляем кэш разрешённых консольных программ в фоновом потоке, чтобы WH_KEYBOARD_LL не вызывал CreateToolhelp32Snapshot.
    if (KeyHold::IsConsoleWindow(hwnd)) {
        ConsolePrograms::UpdateAsyncCache(hwnd, conf_get_unsafe()->autoswitch_console);
    }
    else {
        ConsolePrograms::InvalidateAsyncCache();
    }
    m_autoWord = {}; // другое окно: своя раскладка, свой курсор
    m_autoSwitched = {};
    m_lastSwitchTotal = SIZE_MAX;
    m_twoCaps = {};
    m_backtrack.OnWindowOrClick();
    m_pendingEarlyUndo = {};
    m_lastUndo = {};
    FocusCache().el.Release();
    DWORD procId = 0;
    DWORD threadid = GetWindowThreadProcessId(hwnd, &procId);
    if (threadid != m_dwIdThreadForeground && procId != m_dwIdProcoreground) {
        if (std::exchange(m_cleanSingleKey, false) && m_cycleList.SingleFreshLetter(std::chrono::milliseconds(150))) {
            CheckCurLay();
            if (CurLay()) m_cycleList.SetLayFrom(0, CurLay());
            LOG_ANY(L"keep 1 fresh key across foreground change");
        } else {
            // IFS_LOG(Utils::GetProcLowerNameByPid(procId, m_sTopProcPath, m_sTopProcName));
            // LOG_INFO_2(L"threadid=%d, procId=%d, sname=%s", threadid, procId, m_sTopProcName.c_str());
            ClearAllWords();
        }
    } else {
        LOG_ANY(L"skip clear words");
    }
    m_dwIdThreadForeground = threadid;
    m_dwIdProcoreground = procId;
}


// Notepad++ и другие редакторы на Scintilla без выделения копируют по Ctrl+C всю строку: "выделенное" оказывалось этой
// строкой, и исправленная вставлялась на место курсора - строка дописывалась (форум, init0, 13.10.2026: "GhbdtnПривет",
// когда набранного слова уже не было и "Shift дважды" взялся за выделенное). Выделено ли - спрашиваем сам редактор.
static std::optional<bool> NothingSelectedInScintilla(HWND focus) {
    wchar_t cls[32] = {};
    if (!focus || !GetClassNameW(focus, cls, (int)std::size(cls)) || wcsncmp(cls, L"Scintilla", 9) != 0)
        return std::nullopt;
    DWORD_PTR empty = 0;
    if (!SendMessageTimeoutW(focus, 2650 /*SCI_GETSELECTIONEMPTY*/, 0, 0, SMTO_ABORTIFHUNG, 200, &empty))
        return std::nullopt;
    return empty != 0;
}

// Классические Win32-поля Edit (Total Commander, диалоги, где UIA TextPattern может не отвечать):
// EM_GETSEL без указателей безопасно работает межпроцессно и возвращает MAKELONG(start, end) до 65 535 знаков.
static std::optional<bool> HasSelectionEdit(HWND focus) {
    wchar_t cls[32] = {};
    if (!focus || !GetClassNameW(focus, cls, (int)std::size(cls)) || _wcsicmp(cls, L"Edit") != 0)
        return std::nullopt;
    DWORD_PTR len = 0;
    if (!SendMessageTimeoutW(focus, WM_GETTEXTLENGTH, 0, 0, SMTO_ABORTIFHUNG, 100, &len) || len >= 65000)
        return std::nullopt;
    DWORD_PTR sel = 0;
    if (!SendMessageTimeoutW(focus, EM_GETSEL, 0, 0, SMTO_ABORTIFHUNG, 100, &sel))
        return std::nullopt;
    return LOWORD((DWORD)sel) != HIWORD((DWORD)sel);
}

static bool IsSelectionHotKey(HotKeyType hk) {
    return Utils::is_in(hk, hk_RevertSelelected, hk_toUpperSelected, hk_InvertCaseSelected, hk_TranslitSelected);
}

void WorkerImplement::ProcessOurHotKey(Message_Hotkey&& keyData) {
    m_cleanSingleKey = false;
    // Нажато среди придержанных: отпустить их, когда сочетание сделано (или пропущено).
    struct Release {
        unsigned id;
        ~Release() {
            if (id) KeyHold::RequestRelease(id);
        }
    } release{ keyData.holdId };
    m_holdId = keyData.holdId;
    m_caretBase = KeyHold::caretMoves;
    // Движок будет печатать: таймаут придержки подождёт его (до 15 с), как при автопереключении.
    const bool late = keyData.holdId && !KeyHold::Claim(keyData.holdId);
    KeyHold::Claimed claimed{ keyData.holdId };
    auto hk = keyData.hk;
    const auto& key = keyData.hotkey;
    if (late) {
        // Пока движок был занят, придержку отпустили (3 с): набранное после сочетания уже ушло в программу. Исправлять
        // набранное теперь - стереть не то; такое сочетание пропускаем (и не считаем его отменой или исправлением).
        // Остальные (раскладка, команды) - без придержки.
        LOG_ANY("hotkey hold {} already let go", keyData.holdId);
        m_holdId = 0;
        if (IsNeedSavedWords(hk) ||
            Utils::is_in(hk, hk_RevertSelelected, hk_toUpperSelected, hk_InvertCaseSelected, hk_RevertLine, hk_TranslitSelected)) {
            LOG_ANY("skip hotkey {}: typed text went on meanwhile", LogHotKey(key));
            // Сочетание всё же было: одиночное нажатие, отложенное ради "дважды", не должно сработать вместо него.
            m_lastHotKeyTime = GetTickCount64();
            return;
        }
    }

    if (keyData.delayed_from != 0 && keyData.delayed_from <= m_lastHotKeyTime) {
        LOG_ANY("skip hotkey {} possible was double press", LogHotKey(key));
        return;
    }
    m_lastHotKeyTime = GetTickCount64();

    GETCONF;

    auto detectSelection = []() -> std::optional<bool> {
        HWND focus = nullptr;
        Utils::GetFocusWindow(focus);
        if (const auto empty = NothingSelectedInScintilla(focus); empty.has_value())
            return !*empty;
        if (const auto uia = HasSelectionUia({}, true); uia.has_value())
            return uia;
        return HasSelectionEdit(focus);
    };

    if (IsNeedSavedWords(hk) && !m_cycleList.HasAnySymbol()) {
        HotKeyType first = hk_NULL;
        HotKeyType withSelection = hk_NULL;
        HotKeyType withLine = hk_NULL;
        for (const auto& [hk2, key2] : cfg->All_hot_keys()) {
            if (!IsNeedSavedWords(hk2) && key.Compare(key2)) {
                if (first == hk_NULL) first = hk2;
                if (IsSelectionHotKey(hk2) && withSelection == hk_NULL) withSelection = hk2;
                if (hk2 == hk_RevertLine && withLine == hk_NULL) withLine = hk2;
            }
        }
        if (withSelection != hk_NULL && withLine != hk_NULL) {
            // На одном сочетании и выделение, и "с начала строки": выбираем по наличию выделения (форум, 08.12.2026).
            const auto sel = detectSelection();
            hk = sel.has_value() ? (*sel ? withSelection : withLine) : first;
        } else if (first != hk_NULL) {
            // Есть точно такой же хот-кей, не требующий сохраненных слов, используем его.
            hk = first;
        } else {
            LOG_ANY(L"skip hotkey {} because no saved word", (int)hk);
            return;
        }
    } else if (g_enabled.IsEnabled() && (IsSelectionHotKey(hk) || hk == hk_RevertLine)) {
        // Одно сочетание назначено и на выделенный текст, и на "с начала строки" (без hk_RevertLastWord):
        // есть выделение - работаем с выделенным, нет - с начала строки. Дефолтную пару RevertLastWord + RevertSelected
        // при наличии набранного слова не трогаем (автодополнение выделением в адресной строке браузера).
        HotKeyType withSelection = hk_NULL;
        HotKeyType withLine = hk_NULL;
        for (const auto& [hk2, key2] : cfg->All_hot_keys()) {
            if (!key.Compare(key2)) continue;
            if (IsSelectionHotKey(hk2) && withSelection == hk_NULL) withSelection = hk2;
            if (hk2 == hk_RevertLine && withLine == hk_NULL) withLine = hk2;
        }
        if (withSelection != hk_NULL && withLine != hk_NULL) {
            if (const auto sel = detectSelection(); sel.has_value())
                hk = *sel ? withSelection : withLine;
        }
    }

    if (key.GetKeyup()) {
        // дадим событию up время на обработку в ОС, так как для нас, она уже поднята
        // (т.е. мы ее не поднимаем и она может конфликтовать с тем, что мы собираемся ввести)
        LOG_ANY(L"pause for #up key");
        Sleep(5);
    }

    // "Следующая раскладка" одним модификатором (Shift, как в Punto) набранное не забывает: это может быть
    // первое нажатие "Shift дважды", которое исправляет слово, набранное до него.
    // Хоткеи добавления слова в списки тоже не очищают буфер, чтобы взять последнее набранное слово.
    const bool singleSwitch = hk == hk_CycleSwitchLayout && key.OnlyMods() && key.GetKeyup();
    if (!IsNeedSavedWords(hk) && hk != hk_EmulateCapsLock && !singleSwitch &&
        !Utils::is_in(hk, hk_AddToNeverSwitch, hk_AddToAlwaysSwitch)) {
        ClearAllWords();
    }

    m_lastRevertRequest = hk;

    if (TestFlag(hk, hk_SetLayout_flag)) {
        LOG_ANY("Hotkey start SetLayout #{}({})", (int)(hk & ~hk_SetLayout_flag), (int)hk);
    } else if (TestFlag(hk, hk_RunProgram_flag)) {
        LOG_ANY("Hotkey start RunProgram #{}({})", (int)(hk & ~hk_RunProgram_flag), (int)hk);
    } else {
        LOG_ANY("Hotkey start {}({})", LogPlain(HotKeyTypeName(hk)), (int)hk);
    }

    if (!g_enabled.IsEnabled() && hk != hk_ToggleEnabled) {
        LOG_ANY("Skip hk because disabled");
        return;
    }

    Fix_AltOrWin(keyData.cur_keys_down);

    if (hk == hk_ToggleEnabled) {
        try_toggle_enable();
        return;
    }

    if (hk == hk_ToggleAutoswitch) { // настройки и уведомление - на потоке окна движка (gui2/main.cpp)
        PostGuiMessage(WM_ToggleAutoswitch, 1, 0);
        return;
    }

    if (hk == hk_ShowMainWindow) {
        show_main_wind();
        return;
    }

    if (TestFlag(hk, hk_RunProgram_flag)) {
        IFS_LOG(RunProcess(hk));
        return;
    }

    // Если нам нужно самим что-то вводить, то сбросим сразу все клавиши для системы.
    // Будет двойной (или даже тройной и более) up, но пока что это не проблема...
    UpAllKeys(keyData.cur_keys_down);

    if (hk == hk_Fix_RAlt) {
        FixCtrlAlt(keyData.hotkey);
        return;
    }

    if (hk == hk_EmulateCapsLock) {
        InputSender::SendVkKey(VK_CAPITAL);
        return;
    }

    auto process = [this, hk, cfg, &key, &detectSelection]() -> TStatus {
        // CHANGE LAYOUT WITHOUT REVERT

        IFS_RET(AnalizeTopWnd());

        // Хоткеи добавления выделенного или последнего слова в "Не переключать" / "Переключать всегда" (План 10).
        if (Utils::is_in(hk, hk_AddToNeverSwitch, hk_AddToAlwaysSwitch)) {
            if (IsPasswordFocus() || IsPasswordUia()) {
                LOG_ANY("add word hotkey: password field, skip");
                RETURN_SUCCESS;
            }
            const auto sel = detectSelection();
            const bool wantSelection = sel.value_or(false) || !m_cycleList.HasAnySymbol();
            if (wantSelection && !NothingSelectedInScintilla(topWndInfo2.hwnd_top).value_or(false)) {
                const uint64_t clipGen = ++m_clipGen;
                int busy = m_clipWorker.busy.Set();
                Worker()->PostMsg([this, busy](auto) { m_clipWorker.busy.Reset(busy); }, 3000);
                RequestWaitClip(CLRMY_GET_FROM_CLIP);
                if (!m_clipWorker.HasBackup()) m_clipWorker.BackupCurrent();
                Worker()->PostMsg(
                    [this, clipGen, busy](auto) {
                        if (clipGen == m_clipGen && m_clipRequest == CLRMY_GET_FROM_CLIP) {
                            LOG_ANY(L"add word hotkey: no WM_CLIPBOARDUPDATE in 700 ms, clearing request/backup/busy");
                            m_clipRequest = CLRMY_NONE;
                            m_clipWorker.ClearBackup();
                            m_clipWorker.busy.Reset(busy);
                        }
                    },
                    700);
                IFS_RET(ProcessRevert({ .flags = SW_CLIENT_CTRLC }));
                RETURN_SUCCESS;
            }
            AddWordToListByHotkey(hk == hk_AddToAlwaysSwitch);
            RETURN_SUCCESS;
        }

        // Первое нажатие уже переключило раскладку (LShift при отпускании), а это было "Shift дважды":
        // раскладку назад, дальше как будто одного нажатия не было.
        const auto single = std::exchange(m_singleSwitch, {});
        if (key.IsDouble() && single.lay && GetTickCount64() - single.time < 1000 &&
            key.Compare(single.key, CHotKey::COMPARE_IGNORE_KEYUP | CHotKey::COMPARE_IGNORE_DOUBLE)) {
            if (hk == hk_RevertLastWord && !TwoCapsUndoReady()) {
                // Перевод слова сам поставит раскладку, и она та же, что уже дал одиночный Shift: не переключать туда
                // и обратно (новый Блокнот теряет символы, когда раскладка меняется несколько раз подряд), а только
                // считать от прежней - ProcessRevert увидит, что нужная уже стоит.
                LOG_ANY("double {} after the single press: counted from {:x}, no switch back", LogHotKey(key),
                        (ULONGLONG)single.lay);
                topWndInfo2.lay = single.lay;
            }
            else if (CurLay() != single.lay) {
                LOG_ANY("double {} after the single press: layout back to {:x}", LogHotKey(key), (ULONGLONG)single.lay);
                IFS_RET(ProcessRevert({.lay = single.lay, .flags = SW_CLIENT_SetLang}));
                // CurLay() - запомненная раскладка, сама она обновится только через 100 мс (TimerCheckLay);
                // исправление ниже должно считать от возвращённой, иначе напечатает слово как было.
                topWndInfo2.lay = single.lay;
            }
        }

        // Сразу после исправления ДВух ЗАглавных "Исправить последнее слово" возвращает слово (уже после того, как
        // возвращена раскладка одиночного Shift выше).
        if (hk == hk_RevertLastWord && UndoTwoCaps()) {
            RETURN_SUCCESS;
        }

        if (hk == hk_CycleSwitchLayout) {
            const HKL before = CurLay();
            IFS_RET(ProcessRevert({.lay = getNextLang(), .flags = SW_CLIENT_SetLang}));
            if (key.OnlyMods() && key.GetKeyup())
                m_singleSwitch = { GetTickCount64(), before, key };
            RETURN_SUCCESS;
        }

        if (TestFlag(hk, hk_SetLayout_flag)) {
            int i = hk;
            ResetFlag(i, hk_SetLayout_flag);

            auto info = cfg->layouts_info.GetLayoutIndex(i);
            if (info == nullptr) {
                LOG_WARN(L"not found hot key for set layout");
                RETURN_SUCCESS;
            }

            // Одно сочетание у нескольких раскладок (форум, Ivan_Strelec, 15.10.2026: поставил по привычке одно и то же
            // обеим - не работало, срабатывала всегда первая) - по кругу между ними: из одной из них - в следующую, из
            // другой раскладки - в первую.
            std::vector<HKL> same;
            for (const auto& l : cfg->layouts_info.info) {
                if (!l.enabled) continue;
                for (const auto& k : l.hotkey.keys)
                    if (!k.IsEmpty() && k.Compare(key, CHotKey::COMPARE_IGNORE_KEYUP | CHotKey::COMPARE_IGNORE_DOUBLE)) {
                        same.push_back(l.layout);
                        break;
                    }
            }
            HKL target = info->layout;
            if (same.size() > 1) {
                const auto at = std::ranges::find(same, CurLay());
                target = at == same.end() || at + 1 == same.end() ? same.front() : *(at + 1);
                LOG_ANY(L"one hotkey for {} layouts: the next of them", same.size());
            }

            IFS_RET(ProcessRevert({.lay = target, .flags = SW_CLIENT_SetLang | SW_CLIENT_NO_WAIT_LANG}));

            RETURN_SUCCESS;
        }

        // REVERT AND CHANGE LAYOUT

        if (IsSelectionHotKey(hk) || hk == hk_RevertLine) {
            if (hk != hk_RevertLine && NothingSelectedInScintilla(topWndInfo2.hwnd_top).value_or(false)) {
                LOG_ANY("nothing selected (Scintilla): skip");
                RETURN_SUCCESS;
            }
            // "Буфер занят" - до конца восстановления (GetClipStringCallback). Таймер-сторож на 700 мс чисто сбрасывает
            // запрос, бэкап и ClipboardBusy, если ничего не было выделено и WM_CLIPBOARDUPDATE не пришёл.
            const uint64_t clipGen = ++m_clipGen;
            int busy = m_clipWorker.busy.Set();
            Worker()->PostMsg([this, busy](auto) { m_clipWorker.busy.Reset(busy); }, 3000);
            RequestWaitClip(CLRMY_GET_FROM_CLIP);  // регистрируем запрос.
            LOG_ANY(L"save buff");
            // При быстрой повторной конвертации (чаще 250 мс) сохраняем исходный буфер до первой из них.
            if (!m_clipWorker.HasBackup()) m_clipWorker.BackupCurrent();
            Worker()->PostMsg(
                [this, clipGen, busy](auto) {
                    if (clipGen == m_clipGen && m_clipRequest == CLRMY_GET_FROM_CLIP) {
                        LOG_ANY(L"clip watchdog: no WM_CLIPBOARDUPDATE in 700 ms, clearing request/backup/busy");
                        m_clipRequest = CLRMY_NONE;
                        m_clipWorker.ClearBackup();
                        m_clipWorker.busy.Reset(busy);
                    }
                },
                700);
            if (hk == hk_RevertLine) {
                // Выделить от курсора до начала строки; короткая пауза, чтобы окно успело выделить до Ctrl+C.
                InputSender::SendWithPause(CHotKey(VK_LSHIFT, VK_HOME));
                InputSender::SleepMs(15);
            }
            IFS_RET(ProcessRevert({.flags = SW_CLIENT_CTRLC}));
            RETURN_SUCCESS;
        }

        // ---------------classic revert---------------

        if (!Utils::is_in(hk, hk_RevertLastWord, hk_RevertSeveralWords, hk_RevertAllRecentText)) {
            IFS_RET(SW_ERR_UNKNOWN, L"Unknown typerevert {}", (int)hk);
        }

        // Слово исправили вручную, а оно не кончено (после него ни пробела, ни Enter): автопереключение его больше не
        // трогает - иначе Enter вернул бы прежнее (форум, 11.10.2026: в поиске Google "гас" - Shift дважды - "ufc", Enter -
        // снова "гас": "ufc" английский словарь не знает, а "гас" русский знает).
        auto byHand = [this] {
            if (!m_cycleList.TrailingWordKeys().empty()) m_autoWord.undone = true;
        };
        if (hk == hk_RevertLastWord) {
            AutoUndo undo;
            if (!CountAutoSwitchUndo(&undo)) {
                // Исправление вручную: что исправляют - до перепечатки, счёт и журнал - после неё.
                // Слово через дефис, у которого не в той раскладке только часть после дефиса, - она одна.
                const bool tailOnly = HyphenTailOnly();
                const auto fix = TakeHandFix(tailOnly);
                RevertText(hk, false, false, tailOnly);
                byHand();
                if (fix) HandFixDone(*fix);
                RETURN_SUCCESS;
            }
            if (undo.tail && undo.from) {
                // Вернуть ровно то, что переводили (а не "последнее слово" буфера - оно может делиться иначе).
                const size_t begin = m_cycleList.Size() - undo.tail;
                if (undo.all) {
                    if (!SwitchTail(begin, undo.from, true) && !m_lastUndo.word.empty()) {
                        // Перепечатку бросили (щелчок, другое окно): отмена не случилась - и не в счёт.
                        LOG_ANY(L"autoswitch: switching {} back was stopped, not counted", m_lastUndo.word);
                        PostWord(WM_AutoSwitchUnlearn, m_lastUndo.word);
                        m_lastUndo = {};
                    }
                }
                else {
                    // "а можно" - "f можно": короткие слова - назад, слово остаётся. Раскладка - та, в которую
                    // переключили: одиночный Shift из "Shift дважды" мог её уже сменить.
                    CheckCurLay();
                    if (undo.to && CurLay() != undo.to) IFS_LOG(ProcessRevert({ .lay = undo.to, .flags = SW_CLIENT_SetLang }));
                    RetypeTail(begin, begin + undo.retro, undo.from, undo.to);
                    AutoLayoutIsOurs();
                }
                RETURN_SUCCESS;
            }
        }
        RevertText(hk);
        byHand();

        RETURN_SUCCESS;
    };

    IFS_LOG(process());
}

TStatus WorkerImplement::ProcessRevert(ContextRevert&& ctxRevert) {
    
    bool fDels = false;

    const bool erase = TestFlag(ctxRevert.flags, SW_CLIENT_PUTTEXT) && TestFlag(ctxRevert.flags, SW_CLIENT_BACKSPACE);
    if (erase) {
        SettleBeforeErase();
        LiftHeldMods();
    }

    // Раскладка, в которой будет набран текст: новая, если её меняем, иначе текущая - или данная (lay без SetLang):
    // знаками той раскладки, а эта остаётся ("1ю5ю3" - 1.5.3, FixNumberSigns).
    const HKL fromLay = CurLay();
    const bool textOnly = !TestFlag(ctxRevert.flags, SW_CLIENT_SetLang) && ctxRevert.lay;
    HKL target = textOnly ? ctxRevert.lay : fromLay;
    if (TestFlag(ctxRevert.flags, SW_CLIENT_SetLang) && ctxRevert.lay) {
        auto prevLay = CurLay();
        const HKL want = ctxRevert.lay != (HKL)HKL_NEXT ? ctxRevert.lay
            : conf_get_unsafe()->layouts_info.NextEnabledLayout(prevLay);
        if (want && want != prevLay && GetKeyboardLayout(topWndInfo2.threadid_default) == want) {
            // Нужная раскладка уже стоит (ее только что переключил одиночный Shift): второй раз не переключаем.
            // topWndInfo2.lay здесь не переписываем: его обновит CheckCurLay() и отправит WM_LayNotif в GUI.
            LOG_ANY(L"layout {} is already there, no switch", (void*)want);
            target = want;
        }
        else {
            // Сразу нужную, а не "следующую": если прошлое переключение еще не дошло, два "следующих" вернули бы назад.
            SetNewLay(want ? want : ctxRevert.lay);
            if (TestFlag(ctxRevert.flags, SW_CLIENT_NO_WAIT_LANG) && want != 0) {
                // Не переписываем topWndInfo2.lay досрочно, иначе CheckCurLay() не увидит смену раскладки и не
                // обновит значок в трее, флаги и звук переключения; перепроверим через 15 мс.
                target = want;
                Worker()->PostMsg([](auto p) { p->CheckCurLay(); }, 15);
            }
            else {
                HKL got = WaitOtherLay(prevLay, IsNotepad() ? 15 : 2, 40);
                target = want;
                if (target == 0) target = got;
            }
        }
    }

    const int delay = RetypeDelay();
    // Щелчок или другое окно, пока печатаем: бросить - остальное ушло бы в другое место.
    const auto stop = CaretStop();
    if (erase) {
        std::wstring typed;
        for (const auto& k : ctxRevert.keylist) {
            const auto c = InputSender::KeyText(k, fromLay, k.is_caps);
            if (c.size() != 1) {
                typed.clear();
                break;
            }
            typed += c;
        }
        const bool extraBack = HasSelectionUia(typed).value_or(false);
        if (extraBack) LOG_ANY(L"revert: selection in the field, +1 Backspace");
        InputSender::SendVkKeyPaced(VK_BACK, ctxRevert.keylist.size() + (extraBack ? 1 : 0), delay, stop);
        PauseAfterErase(); // новый Блокнот теряет первую букву, если она приходит сразу за стиранием
    }
    if (stop()) {
        LOG_ANY(L"revert stopped: the caret moved");
        RETURN_SUCCESS;
    }

    const bool anyCaps = std::ranges::any_of(ctxRevert.keylist, [](const TKeyBaseInfo& k) { return k.is_caps; });
    if (TestFlag(ctxRevert.flags, SW_CLIENT_PUTTEXT) && target != 0 && conf_get_unsafe()->two_caps && !anyCaps) {
        FixTwoCapsInKeys(ctxRevert.keylist, target);
    }
    if (TestFlag(ctxRevert.flags, SW_CLIENT_PUTTEXT) && target != 0 && !anyCaps)
        LoneIInKeys(ctxRevert.keylist, target);
    // Буфер слов - как будет на экране: заглавные, исправленные при переводе (здесь и TwoCapsInKeys; i - I), - и в нём.
    // Иначе ДВе ЗАглавные в конце слова исправляли то же слово ещё раз: "ЕРщыую" - "Those." на "ю", и на Enter -
    // перепечатано снова (Дмитрий 08.10.2026).
    if (TestFlag(ctxRevert.flags, SW_CLIENT_PUTTEXT) && ctxRevert.bufferBegin != SIZE_MAX)
        m_cycleList.SetShiftFrom(ctxRevert.bufferBegin, ctxRevert.keylist);

    if (TestFlag(ctxRevert.flags, SW_CLIENT_PUTTEXT)) {
        if ((conf_get_unsafe()->retype_keys && !textOnly) || target == 0) {
            InputSender::SendKeys(ctxRevert.keylist, m_is_last_caps);
        } else {
            InputSender::SendKeysAsText(ctxRevert.keylist, target, m_is_last_caps, delay, stop, true);
        }
    }

    if (TestFlag(ctxRevert.flags, SW_CLIENT_CTRLC)) {
        LOG_ANY(L"Send ctrlc...");
        CHotKey ctrlc(VK_LCONTROL, VKE_C);
        InputSender::SendWithPause(ctrlc);
    }

    if (TestFlag(ctxRevert.flags, SW_CLIENT_CTRLV)) {
        HWND focus = nullptr;
        if (topWndInfo2.hwnd_top && (Utils::GetFocusWindow(focus) != SW_ERR_SUCCESS || focus != topWndInfo2.hwnd_top)) {
            LOG_ANY(L"paste stopped: focus changed");
            RETURN_SUCCESS;
        }
        if (TestFlag(ctxRevert.flags, SW_CLIENT_SetLang) && ctxRevert.lay) InputSender::SleepMs(15);
        CHotKey ctrlv(VK_LCONTROL, VKE_V);
        InputSender::SendWithPause(ctrlv);
    }

    LOG_ANY(L"Revert complete");

    RETURN_SUCCESS;
}

