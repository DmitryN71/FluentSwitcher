#include "hotkeys.h"

#include "i18n.h"

#include <wx/tokenzr.h>

#include <algorithm>

const std::vector<HotkeyAction>& HotkeyActions()
{
    static const std::vector<HotkeyAction> actions = {
        { "hk_RevertLastWord", N_("Исправить последнее слово"),
          N_("Набранное не в той раскладке: стирает последнее слово, печатает его в другой раскладке и переключает её") },
        { "hk_RevertLine", N_("Исправить текст с начала строки"),
          N_("Выделяет от курсора до начала строки (Shift+Home) и исправляет, как выделенный текст") },
        { "hk_RevertSeveralWords", N_("Исправить несколько слов"),
          N_("Каждое следующее нажатие захватывает ещё одно слово назад. Способ SimpleSwitcher, в новом Блокноте "
          "путает текст – лучше «с начала строки»") },
        { "hk_RevertAllRecentText", N_("Исправить весь недавний текст"),
          N_("Всё, что набрано подряд в этом окне: до Enter, стрелок или смены окна") },
        { "hk_RevertSelelected", N_("Исправить выделенный текст"),
          N_("Выделенное в любом приложении печатается в другой раскладке") },
        { "hk_toUpperSelected", N_("Выделенное ПРОПИСНЫМИ / строчными"),
          N_("Если выделенное уже прописными – строчными") },
        { "hk_InvertCaseSelected", N_("Выделенное иНВЕРСИЕЙ рЕГИСТРА"), N_("Для текста, набранного с нажатым CapsLock") },
        { "hk_TranslitSelected", N_("Выделенное транслитом"),
          N_("Кириллица латиницей – например, для имён файлов и папок: «Отчёт за май» – «Otchet za may». "
             "Украинский – по официальной таблице: «Київ» – «Kyiv». Латиница без кириллицы – обратно: «ZIMA» – «ЗИМА»") },
        { "hk_CycleSwitchLayout", N_("Следующая раскладка"),
          N_("Переключает раскладку без исправления текста. Можно и одним Shift, как в Punto: он срабатывает при "
             "отпускании, а с буквой – нет") },
        { "hk_EmulateCapsLock", N_("Нажать CapsLock"), N_("Если CapsLock занят под сочетание, включить его можно так") },
        { "hk_ToggleEnabled", N_("Включить / выключить FluentSwitcher"), N_("Работает и когда приложение выключено") },
        { "hk_ToggleAutoswitch", N_("Включить / выключить автопереключение"),
          N_("Включено ли – видно в меню значка в трее, там же его можно и переключить") },
        { "hk_AddToNeverSwitch", N_("Добавить слово в «Не переключать»"),
          N_("Берет выделенное слово или последнее набранное и сразу добавляет в исключения автопереключения") },
        { "hk_AddToAlwaysSwitch", N_("Добавить слово в «Переключать всегда»"),
          N_("Берет выделенное слово или последнее набранное и сразу добавляет в «Переключать всегда»") },
        { "hk_ShowMainWindow", N_("Открыть настройки"), N_("Это окно") },
    };
    return actions;
}

// A key as the keyboard calls it: the multimedia keys by what they do (the file keeps the engine's names, VkNames.h).
static wxString KeyDisplay(const wxString& key)
{
    static const std::pair<const char*, const char*> names[] = {
        { "BROWSER_BACK", N_("Браузер: назад") },
        { "BROWSER_FORWARD", N_("Браузер: вперёд") },
        { "BROWSER_REFRESH", N_("Браузер: обновить") },
        { "BROWSER_STOP", N_("Браузер: стоп") },
        { "BROWSER_SEARCH", N_("Поиск") },
        { "BROWSER_FAVORITES", N_("Избранное") },
        { "BROWSER_HOME", N_("Домой") },
        { "VOLUME_MUTE", N_("Без звука") },
        { "VOLUME_DOWN", N_("Тише") },
        { "VOLUME_UP", N_("Громче") },
        { "MEDIA_NEXT_TRACK", N_("Следующий трек") },
        { "MEDIA_PREV_TRACK", N_("Предыдущий трек") },
        { "MEDIA_STOP", N_("Стоп") },
        { "MEDIA_PLAY_PAUSE", N_("Воспроизведение / пауза") },
        { "LAUNCH_MAIL", N_("Почта") },
        { "LAUNCH_MEDIA_SELECT", N_("Медиаплеер") },
        { "LAUNCH_APP1", N_("Этот компьютер") },
        { "LAUNCH_APP2", N_("Калькулятор") },
    };
    for (const auto& [stored, shown] : names)
        if (key == stored)
            return T(shown);
    return key;
}

wxString HotkeyDisplay(const wxString& stored)
{
    wxString shown;
    wxStringTokenizer parts(stored, ",");
    while (parts.HasMoreTokens())
    {
        wxString one = parts.GetNextToken().Strip(wxString::both);
        if (one.empty())
            continue;
        wxString suffix;
        if (one.Replace("#double", "") > 0)
            suffix = T(" дважды");
        if (one.Replace("#up", "") > 0)
            suffix = T(", при отпускании");
        wxString keys;
        wxStringTokenizer plus(one, "+");
        while (plus.HasMoreTokens())
        {
            const wxString key = plus.GetNextToken().Strip(wxString::both);
            if (key.empty())
                continue;
            if (!keys.empty())
                keys += " + ";
            keys += KeyDisplay(key);
        }
        one = keys + suffix;
        if (!shown.empty())
            shown += T("   или   ");
        shown += one;
    }
    return shown;
}

std::vector<wxString> SplitHotkeys(const wxString& stored)
{
    std::vector<wxString> list;
    wxStringTokenizer parts(stored, ",");
    while (parts.HasMoreTokens())
    {
        wxString one = parts.GetNextToken().Strip(wxString::both);
        if (!one.empty())
            list.push_back(one);
    }
    return list;
}

// ---------------------------------------------------------------------------------------------
// HotkeyEditor
// ---------------------------------------------------------------------------------------------

HotkeyEditor* HotkeyEditor::s_recording = nullptr;
HHOOK HotkeyEditor::s_hook = nullptr;

namespace
{
// The marks of the keys FluentSwitcher sends itself (the engine's dwExtraInfo: its process id ^ 0xACE1F345AABBCCDD,
// the keys it holds and sends again - that ^ 0x5EB1A7ED; src/consts.h, src/KeyHold.h) - of every engine running, taken
// when recording starts. Only these keys are not recorded.
std::vector<ULONG_PTR> s_engineMarks;

void TakeEngineMarks()
{
    s_engineMarks.clear();
    HWND engine = nullptr;
    while ((engine = FindWindowExW(HWND_MESSAGE, engine, L"SimpleSwitcher_Timer_001", nullptr)) != nullptr)
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(engine, &pid);
        const ULONG_PTR mark = (ULONG_PTR)(pid ^ 0xACE1F345AABBCCDD);
        s_engineMarks.push_back(mark);
        s_engineMarks.push_back(mark ^ (ULONG_PTR)0x5EB1A7EDu);
    }
}
}
unsigned long HotkeyEditor::s_doubleMs = 280;

namespace
{
const int kMaxRecordMs = 10000; // no keys for this long: the recording gives up (the hook holds all keys)
// The keys held down when the recording began (Record): their presses reached Windows before the hook, so their
// releases must too, and their auto-repeats are no new press (HookProc).
bool g_heldBefore[256] = {};

// Combinations Windows keeps for itself: taken for an action, they would stop doing their own job - Alt+Tab would no
// longer switch windows (Dmitry, 11.10.2026: "мы легко принимаем в качестве сочетаний клавиш Alt+Tab!").
bool WindowsOwn(const wxString& hotkey)
{
    wxString keys = hotkey;
    keys.Replace(" #up", "");
    keys.Replace(" #double", "");
    bool ctrl = false, alt = false, shift = false, win = false;
    wxString key;
    for (wxString part : wxSplit(keys, '+'))
    {
        part.Trim(true).Trim(false);
        if (part == "Ctrl" || part == "LCtrl" || part == "RCtrl")
            ctrl = true;
        else if (part == "Alt" || part == "LAlt" || part == "RAlt")
            alt = true;
        else if (part == "Shift" || part == "LShift" || part == "RShift")
            shift = true;
        else if (part == "Win" || part == "LWin" || part == "RWin")
            win = true;
        else
            key = part;
    }
    if (key == "Tab")
        return (alt && !win) || (win && !ctrl && !alt); // Alt+Tab, Alt+Shift+Tab, Ctrl+Alt+Tab, Win+Tab
    if (key == "Esc")
        return (alt || ctrl) && !win;                   // Alt+Esc, Ctrl+Esc, Ctrl+Shift+Esc
    if (key == "F4")
        return alt && !ctrl && !win;                    // Alt+F4
    if (key == "L")
        return win && !ctrl && !alt && !shift;          // Win+L
    if (key == "Delete")
        return ctrl && alt;                             // Ctrl+Alt+Delete
    return false;
}

wxString Placeholder(int slot)
{
    return slot == 0 ? T("Не назначено") : T("Ещё одно сочетание");
}
}

HotkeyEditor::HotkeyEditor(wxWindow* parent, const wxString& stored, int slots, bool sides, bool plain)
    : wxPanel(parent), m_sides(sides), m_plain(plain), m_timer(this)
{
    SetBackgroundColour(parent->GetBackgroundColour());
    const std::vector<wxString> parsed = SplitHotkeys(stored);
    m_values.assign(parsed.begin(), parsed.begin() + std::min(parsed.size(), (size_t)slots));
    m_values.resize(slots);
    if (parsed.size() > (size_t)slots)
        m_extra.assign(parsed.begin() + slots, parsed.end());

    wxArrayString notes;
    // The longest notes it shows, for the width of the line.
    notes.Add(T("Нажмите сочетание или дважды одну клавишу. Esc – отмена"));
    notes.Add(T("Так же назначено: «") + T("Исправить текст с начала строки") + T("»"));
    notes.Add(T("Это сочетание занято Windows – выберите другое"));
    int noteWidth = 0;
    m_note = NoteLine(this, notes, &noteWidth);

    wxBoxSizer* row = new wxBoxSizer(wxHORIZONTAL);
    for (int slot = 0; slot < slots; slot++)
    {
        HotkeyView* view = new HotkeyView(this);
        view->SetMinSize(wxSize(FromDIP(240), view->GetMinSize().y));
        view->onRecord = [this, slot] { Record(slot); };
        view->onClear = [this, slot] {
            if (m_recordingSlot >= 0)
                Stop();
            m_values[slot].clear();
            ShowSlot(slot);
            SetNoteLine(m_note, wxString(), true);
            if (onChange)
                onChange();
        };
        view->Bind(wxEVT_KILL_FOCUS, [this, slot](wxFocusEvent& e) {
            if (m_recordingSlot == slot)
                Stop();
            e.Skip();
        });
        // From the keyboard too (review 11.10.2026: only the mouse could): Enter or Space records, Delete or Backspace
        // clears. The kit leaves the keys to the user of the field (fluent_controls.h). wxEVT_CHAR_HOOK - it comes before
        // Windows' dialog navigation, which took Enter away from a plain key event (Dmitry on test5: Enter did nothing).
        view->Bind(wxEVT_CHAR_HOOK, [this, slot, view](wxKeyEvent& e) {
            const int key = e.GetKeyCode();
            if (m_recordingSlot < 0 && (key == WXK_RETURN || key == WXK_NUMPAD_ENTER || key == WXK_SPACE))
                return Record(slot);
            if (m_recordingSlot < 0 && (key == WXK_DELETE || key == WXK_BACK) && !m_values[slot].empty())
                return view->onClear();
            e.Skip();
        });
        m_views.push_back(view);
        row->Add(view, 0, slot ? wxLEFT : 0, FromDIP(8));
        ShowSlot(slot);
    }
    wxBoxSizer* column = new wxBoxSizer(wxVERTICAL);
    column->Add(row);
    column->Add(m_note, 0, wxTOP, FromDIP(4));
    SetSizer(column);

    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        if (m_recordingSlot < 0)
            return;
        const unsigned long now = GetTickCount();
        m_recorder.Tick(now);
        if (m_recorder.Done())
            Finish(m_recorder.Result());
        else if (now - m_recordingSince > kMaxRecordMs)
            Stop();
    }, m_timer.GetId());
}

HotkeyEditor::~HotkeyEditor()
{
    if (s_recording == this)
        Stop();
}

wxString HotkeyEditor::Value() const
{
    wxString stored;
    auto add = [&](const wxString& one) {
        if (one.empty())
            return;
        if (!stored.empty())
            stored += ", ";
        stored += one;
    };
    for (const wxString& one : m_values)
        add(one);
    for (const wxString& one : m_extra)
        add(one);
    return stored;
}

void HotkeyEditor::ShowSlot(int slot)
{
    HotkeyView* view = m_views[slot];
    const wxString& value = m_values[slot];
    if (m_recordingSlot == slot)
    {
        view->SetText(T("Нажмите сочетание…"), true);
        view->SetClearable(false);
        return;
    }
    view->SetText(value.empty() ? Placeholder(slot) : HotkeyDisplay(value), value.empty());
    view->SetClearable(!value.empty(), T("Убрать сочетание"));
}

void HotkeyEditor::Record(int slot)
{
    CancelRecording();
    m_recordingSlot = slot;
    m_recordingSince = GetTickCount();
    m_recorder.Start(m_sides, s_doubleMs);
    TakeEngineMarks();
    for (int vk = 8; vk < 256; vk++)
        g_heldBefore[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
    s_recording = this;
    if (!s_hook)
    {
        s_hook = SetWindowsHookExW(WH_KEYBOARD_LL, HookProc, GetModuleHandleW(nullptr), 0);
        if (!s_hook)
        {
            Stop();
            SetNoteLine(m_note, T("Не удалось перехватить клавиши – попробуйте еще раз"), false);
            return;
        }
    }
    m_views[slot]->SetFocus();
    m_views[slot]->SetRecording(true);
    ShowSlot(slot);
    SetNoteLine(m_note, T("Нажмите сочетание или дважды одну клавишу. Esc – отмена"), true);
    m_timer.Start(30);
}

void HotkeyEditor::Stop()
{
    const int slot = m_recordingSlot;
    m_recordingSlot = -1;
    m_timer.Stop();
    if (s_recording == this)
    {
        s_recording = nullptr;
        if (s_hook)
        {
            UnhookWindowsHookEx(s_hook);
            s_hook = nullptr;
        }
    }
    if (slot >= 0)
    {
        m_views[slot]->SetRecording(false);
        ShowSlot(slot);
        SetNoteLine(m_note, wxString(), true);
    }
}

void HotkeyEditor::Finish(const std::string& result)
{
    const int slot = m_recordingSlot;
    Stop();
    if (slot < 0 || result.empty())
        return;
    wxString one = wxString::FromUTF8(result.c_str());
    if (m_plain) // keys to send: "LAlt + Shift", not "... #up"
    {
        one.Replace(" #up", "");
        one.Replace(" #double", "");
    }
    else if (WindowsOwn(one))
    {
        SetNoteLine(m_note, T("Это сочетание занято Windows – выберите другое"), false);
        return;
    }
    m_values[slot] = one;
    ShowSlot(slot);
    const wxString note = sameAs ? sameAs(one) : wxString();
    SetNoteLine(m_note, note, true);
    if (onChange)
        onChange();
}

void HotkeyEditor::CancelRecording()
{
    if (s_recording)
        s_recording->Stop();
}

LRESULT CALLBACK HotkeyEditor::HookProc(int code, WPARAM wParam, LPARAM lParam)
{
    // The hook runs on this window's thread (it was set from it): as short as can be, or Windows drops it.
    if (code != HC_ACTION || !s_recording)
        return CallNextHookEx(nullptr, code, wParam, lParam);
    const KBDLLHOOKSTRUCT* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
    // Sent by FluentSwitcher itself - not recorded. Sent by other programs - recorded, as the engine takes them: remote
    // access sends every key so (forum, 09.10.2026: through Lite Manager and AnyDesk no hotkey could be recorded; before,
    // all keys sent by programs were skipped), and so do the multimedia keys of many keyboards (Windows' own HID
    // service; 08.10.2026: "нельзя задействовать мультимедийные клавиши (Избранной, Домой)").
    if ((k->flags & LLKHF_INJECTED) &&
        std::find(s_engineMarks.begin(), s_engineMarks.end(), k->dwExtraInfo) != s_engineMarks.end())
        return CallNextHookEx(nullptr, code, wParam, lParam);
    const bool down = wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN;
    // Held since before the recording: let it through, not recorded. Its release swallowed, the key stayed down for
    // every program - Ctrl held while clicking the field made every click a Ctrl+click (review 11.10.2026).
    if (g_heldBefore[k->vkCode & 0xFF])
    {
        if (!down)
            g_heldBefore[k->vkCode & 0xFF] = false;
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }
    if (k->scanCode == 0x21D)
        return 1; // the made-up LCtrl that AltGr layouts add to the right Alt
    if (k->vkCode == VK_ESCAPE)
    {
        if (down)
        {
            HotkeyEditor* editor = s_recording;
            editor->CallAfter([editor] { editor->Stop(); });
        }
        return 1;
    }
    // Используем GetTickCount() как в таймере и Record(): смешивание k->time и GetTickCount() при опережении k->time
    // на 1 мс давало беззнаковое переполнение и срывало ожидание второго нажатия (#double).
    const unsigned long now = GetTickCount();
    s_recording->m_recordingSince = now;
    s_recording->m_recorder.Key(k->vkCode, down, now);
    return 1; // neither the engine nor Windows sees the keys being recorded
}
