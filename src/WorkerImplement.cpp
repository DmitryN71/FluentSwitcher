#include "WorkerImplement.h"
#include "ParseSnippet.h"
#include "LayoutConvert.h"
#include "AutoSwitch.h"
#include "WordStart.h"
#include "FieldText.h"
#include "Translit.h"

#include <atlbase.h>
#include <UIAutomation.h>
#include <fstream>

// Переключено посреди слова: к его тексту в записи (m_autoSwitched) и в журнале - "…" (дальше слово не набрано).
static constexpr wchar_t kUnfinished = L'…';

// Слово окну движка (gui2/main.cpp - его счёт, списки): не дошло (окно уже закрыто - выход) - удалить здесь, как строку
// журнала (Journal), а не потерять (ревью 11.10.2026).
static void PostWord(UINT msg, const std::wstring& word) {
    auto* copy = new std::wstring(word);
    if (!PostGuiMessage(msg, 0, (LPARAM)copy)) delete copy;
}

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

void toUpper(std::wstring& buf) {
    auto copy = buf;
    StrUtils::ToUpper(buf);
    if (copy == buf) {
        StrUtils::ToLower(buf);
    }
}

void InvertCase(std::wstring& buf) {
    for (auto& c : buf) {
        if (std::iswupper(c)) {
            c = std::towlower(c);
        } else {
            c = std::towupper(c);
        }
    }
}

// Пауза между стиранием и набором исправленного: новый Блокнот Windows 11, получив букву сразу за Backspace (и за
// сменой раскладки), иногда её теряет ("Stop" -> "top"). С журналом отладки, который чуть замедляет отправку, - нет.
static const DWORD c_afterErase = 40;

namespace {
// Поле пароля (обычное поле Windows с ES_PASSWORD): там ничего не исправляем.
bool IsPasswordFocus() {
    GUITHREADINFO gti{ sizeof(gti) };
    HWND fg = GetForegroundWindow();
    if (!fg || !GetGUIThreadInfo(GetWindowThreadProcessId(fg, nullptr), &gti) || !gti.hwndFocus) return false;
    wchar_t cls[64] = {};
    GetClassNameW(gti.hwndFocus, cls, 64);
    _wcslwr_s(cls);
    return wcsstr(cls, L"edit") && (GetWindowLongW(gti.hwndFocus, GWL_STYLE) & ES_PASSWORD);
}

IUIAutomation* Uia() {
    static CComPtr<IUIAutomation> uia = [] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED); // уже (словари) - не страшно
        CComPtr<IUIAutomation> u;
        if (FAILED(u.CoCreateInstance(CLSID_CUIAutomation8))) u.CoCreateInstance(CLSID_CUIAutomation);
        CComPtr<IUIAutomation2> u2;
        if (u && SUCCEEDED(u->QueryInterface(IID_PPV_ARGS(&u2))) && u2) {
            u2->put_ConnectionTimeout(500); // зависшая программа держит не дольше полсекунды
            u2->put_TransactionTimeout(500);
        }
        return u;
    }();
    return uia;
}

// Короткоживущий кэш элемента UIA в фокусе (только рабочий поток): IsPasswordUia и HasSelectionUia идут подряд в
// одном цикле переключения, поэтому не делаем два кросс-процессных COM-запроса GetFocusedElement.
struct UiaFocusCache {
    CComPtr<IUIAutomationElement> el;
    HWND fg = nullptr;
    ULONGLONG at = 0;
};
UiaFocusCache& FocusCache() {
    static UiaFocusCache cache;
    return cache;
}
CComPtr<IUIAutomationElement> FocusedUiaElement() {
    IUIAutomation* uia = Uia();
    CComPtr<IUIAutomationElement> el;
    if (uia && SUCCEEDED(uia->GetFocusedElement(&el))) return el;
    return {};
}

// Поле пароля там, где оно не окно Edit (браузеры, программы на Electron, WinUI): UI Automation, IsPassword у
// элемента в фокусе. Спрашиваем, только когда уже решили переключать, - это поход в чужую программу.
bool IsPasswordUia() {
    auto& cache = FocusCache();
    cache.el = FocusedUiaElement();
    cache.fg = GetForegroundWindow();
    cache.at = GetTickCount64();
    BOOL password = FALSE;
    const bool isPwd = cache.el && SUCCEEDED(cache.el->get_CurrentIsPassword(&password)) && password;
    if (isPwd) cache.el.Release();
    return isPwd;
}

// После щелчка или стрелок в том же окне: перед набранным словом в поле в фокусе не буква - слово набрано с начала
// (AutoSwitch::StartedAfterBoundary: 1 - да, 0 - нет, -1 - не узнать: поле ещё не показало набранного). -2 - поле не
// скажет совсем (не отдаёт текста): в этом слове не спрашивать снова - с придержанными клавишами (ревью 1.5.19).
int StartedAfterBoundary(const std::wstring& typed) {
    CComPtr<IUIAutomationElement> el = FocusedUiaElement();
    std::wstring before;
    bool atStart = false;
    if (!el || !FieldText::BeforeCaret(el, (int)typed.size() + 8, before, atStart))
        return -2;
    return AutoSwitch::StartedAfterBoundary(before, typed, atStart);
}

// Консоль (командная строка, Windows Terminal, ConEmu, mintty): там команды и пути, а не слова.
bool IsConsole() { return KeyHold::IsConsoleWindow(GetForegroundWindow()); }

// В поле в фокусе сейчас выделен текст (подставленное продолжение в адресной строке браузера: "ЦУФЕР[ук]", "GJUJL[f]"):
// первое нажатие Backspace сотрёт его, и чтобы стереть само набранное слово, нужен ещё один Backspace. В консоли
// встроенного автодополнения выделением нет, не спрашиваем UIA (GitHub #4).
std::optional<bool> HasSelectionUia(const std::wstring& typed, bool checkAllRanges = false) {
    if (IsConsole()) return std::nullopt;
    auto& cache = FocusCache();
    CComPtr<IUIAutomationElement> el;
    if (cache.el && cache.fg == GetForegroundWindow() && GetTickCount64() - cache.at < 200) {
        el = std::move(cache.el);
    }
    else {
        cache.el.Release();
        el = FocusedUiaElement();
    }
    if (!el) return std::nullopt;
    return FieldText::HasSelection(el, typed, checkAllRanges);
}

// Программа впереди: имя файла (для журнала автопереключения).
std::wstring ForegroundProgram() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    std::wstring path, name;
    if (!pid || Utils::GetProcLowerNameByPid(pid, path, name) != SW_ERR_SUCCESS) return L"?";
    return name;
}

// Консоль, где не переключаем: не из списка autoswitch_console (ConsolePrograms.h).
bool ConsoleBlocked() {
    const HWND fg = GetForegroundWindow();
    return KeyHold::IsConsoleWindow(fg) && !ConsolePrograms::Allowed(fg, conf_get_unsafe()->autoswitch_console);
}

// Редактор кода впереди: там i - переменная (for i in, int i = 0), а не местоимение (fix_lone_i), а ILogger, QString -
// имена (ДВе ЗАглавные). И программа из "Без автопереключения" (autoswitch_off): туда кладут редакторы, которых нет в
// этом списке (kate, gvim, geany).
bool IsCodeEditor() {
    if (conf_get_unsafe()->IsAutoSwitchOffTop(false)) return true;
    static const wchar_t* const editors[] = {
        L"code.exe", L"code - insiders.exe", L"cursor.exe", L"windsurf.exe", L"devenv.exe", L"idea64.exe",
        L"pycharm64.exe", L"clion64.exe", L"rider64.exe", L"webstorm64.exe", L"goland64.exe", L"phpstorm64.exe",
        L"rubymine64.exe", L"datagrip64.exe", L"studio64.exe", L"fleet.exe", L"sublime_text.exe", L"notepad++.exe",
        L"zed.exe", L"atom.exe",
    };
    const std::wstring name = ForegroundProgram();
    for (const wchar_t* e : editors)
        if (name == e) return true;
    return false;
}
}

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

namespace {
// Текст клавиш набранного [begin, end) в раскладке lay; клавиша - не один знак - пусто.
std::wstring TailText(const CycleRevertList& list, size_t begin, size_t end, HKL lay) {
    std::wstring text;
    for (size_t i = begin; i < end; i++) {
        const auto& k = list.KeyAt(i);
        auto c = InputSender::KeyText(k, lay, k.is_caps);
        if (c.size() != 1) return {};
        text += c;
    }
    return text;
}

// Контекст слова tail[0] (AutoSwitch::ContextOf) - по слову перед ним; lay - раскладка, в которой набрано слово.
AutoSwitch::Context ContextBefore(const CycleRevertList& list, const std::vector<CycleRevertList::TailWord>& tail,
                                  bool fixedBefore, const CycleRevertList::TailWord& fixedWord, HKL lay) {
    using AutoSwitch::Context;
    auto fromWord = [&](const CycleRevertList::TailWord& prev, bool fixed) -> Context {
        if (prev.begin >= prev.end) return fixed ? Context::Same : Context::Start;
        if ((fixed ? list.LayAt(prev.end - 1) : prev.lay) != lay) return Context::Start; // сменили раскладку руками
        const std::wstring text = TailText(list, prev.begin, prev.end, lay);
        if (text.empty()) return fixed ? Context::Same : Context::Unknown;
        if (AutoSwitch::EndsSentence(text)) return Context::Start;
        if (prev.lay != lay) return Context::Same; // смешанная раскладка (переведён хвост после дефиса)
        const std::wstring lang = Utils::GetNameForHKL_simple(lay);
        return AutoSwitch::ContextOf(
            text, lang, [&](const std::wstring& w) { return WordStart::CheckWord(w, lang); }, true);
    };
    if (tail.size() < 2) return fixedBefore ? fromWord(fixedWord, true) : Context::Start;
    return fromWord(tail[1], false);
}

// Клавиша - "\" во всех включённых раскладках (буфер считает её границей слова): после неё - сокращение шаблона
// ("\рекв" в FluentClipper), путь, команда - не наше слово (AfterBackslash, RetroBegin; KeyHold.h - то же в хуке).
bool IsBackslashKey(const TKeyBaseInfo& key) {
    bool any = false;
    for (HKL l : conf_get_unsafe()->layouts_info.EnabledLayouts()) {
        if (InputSender::KeyText(key, l, false) != L"\\") return false;
        any = true;
    }
    return any;
}

// Слово tail[0] переключается из lay в other: с какой клавиши переводить вместе с короткими словами перед ним
// (AutoSwitch::Retro, до трёх слов, подряд); tail[0].begin - только само слово. Слово сразу после "\" - не наше: на
// нём (и дальше назад) - стоп ("\ns ghbdtn" - не "\ты привет"; ревью 25.10.2026).
size_t RetroBegin(const CycleRevertList& list, const std::vector<CycleRevertList::TailWord>& tail, bool fixedBefore,
                  const CycleRevertList::TailWord& fixedWord, HKL lay, HKL other,
                  const std::vector<std::wstring>& exceptions, size_t selfLetters = 4, bool log = true) {
    if (tail.empty()) return list.Size();
    const std::wstring lang = Utils::GetNameForHKL_simple(lay), otherLang = Utils::GetNameForHKL_simple(other);
    bool currentCaps = false;
    for (size_t k = tail[0].begin; k < tail[0].end; k++) currentCaps = currentCaps || list.KeyAt(k).is_caps;
    std::vector<AutoSwitch::RetroWord> words;
    for (size_t i = 1; i < tail.size(); i++) {
        const auto& word = tail[i];
        AutoSwitch::RetroWord w{ TailText(list, word.begin, word.end, lay), TailText(list, word.begin, word.end, other) };
        bool caps = false;
        for (size_t k = word.begin; k < word.end; k++) caps = caps || list.KeyAt(k).is_caps;
        w.sameLayout = word.lay == lay && (!caps || currentCaps) && !w.typed.empty() && !w.there.empty();
        w.capsLock = caps && currentCaps;
        w.fixedAfter = fixedBefore && i + 1 == tail.size();
        if (w.fixedAfter && fixedWord.begin < fixedWord.end && list.LayAt(fixedWord.end - 1) == lay)
            w.sentenceBefore = AutoSwitch::BreaksDesignation(TailText(list, fixedWord.begin, fixedWord.end, lay));
        if (word.begin > 0 && IsBackslashKey(list.KeyAt(word.begin - 1))) w.sameLayout = false;
        words.push_back(w);
        if (!w.sameLayout) break;
    }
    const size_t count = AutoSwitch::RetroCount(
        words, lang, otherLang, exceptions, [&](const std::wstring& w) { return WordStart::CheckWord(w, lang); },
        selfLetters);
    if (count && log) LOG_ANY(L"autoswitch: and {} words before it", count);
    return count ? tail[count].begin : tail[0].begin;
}
}

// [begin, middle) - обратно в first, как набрано (Shift - набранный: "I will" после i - I возвращается "ш will", а не
// "Ш will"; ревью 25.10.2026), остальное - в rest, как на экране.
void WorkerImplement::RetypeTail(size_t begin, size_t middle, HKL first, HKL rest) {
    TKeyRevert a, b;
    for (size_t i = begin; i < middle && i < m_cycleList.Size(); i++) a.push_back(m_cycleList.TypedAt(i));
    for (size_t i = middle; i < m_cycleList.Size(); i++) b.push_back(m_cycleList.KeyAt(i));
    if (a.empty() && b.empty()) return;
    const int delay = RetypeDelay();
    m_twoCaps = {}; // слово перепечатано заново - отменять прежнее исправление уже нечего
    TextFixed();
    SettleBeforeErase();
    LiftHeldMods();
    const auto stop = CaretStop();
    InputSender::SendVkKeyPaced(VK_BACK, (int)(a.size() + b.size()), delay, stop);
    PauseAfterErase(); // новый Блокнот теряет первую букву, если она приходит сразу за стиранием
    InputSender::SendKeysAsText(a, first, m_is_last_caps, delay, stop, true);
    InputSender::SendKeysAsText(b, rest, m_is_last_caps, delay, stop, true);
    if (stop()) LOG_ANY("retype stopped: the caret moved");
    m_cycleList.SetShiftFrom(begin, a);
    m_cycleList.SetLayFrom(begin, first);
    m_cycleList.SetLayFrom(middle, rest);
    m_cycleList.SetSeparateLast();
}

// Дмитрий, 22.10.2026: сокращения его шаблонов в FluentClipper начинаются с "\", и "\htrd" на последней букве становилось
// "\рекв" ("рекв" - начало "реквизит"): черта одинакова в раскладках, буфер считает её границей слова, а слово после неё -
// обычным. Последнюю букву FluentClipper не получал (её держал хук, вместо неё напечатано своё) - шаблон не раскрывался.
bool WorkerImplement::AfterBackslash(size_t wordBegin) const {
    return wordBegin > 0 && wordBegin <= m_cycleList.Size() && IsBackslashKey(m_cycleList.KeyAt(wordBegin - 1));
}

bool WorkerImplement::ByHandAfterOurs(const std::wstring& typed, bool partial) const {
    if (!m_autoWord.lay || topWndInfo2.lay == m_autoWord.lay || !m_lastAutoSwitch ||
        GetTickCount64() - m_lastAutoSwitch >= 30000 || m_lastSwitchedTyped.empty())
        return false;
    const std::wstring now = AutoSwitch::Lower(AutoSwitch::Letters(typed).core);
    if (now.empty()) return false;
    if (now == m_lastSwitchedTyped) return true;
    // Переключённое посреди слова - его начало: набирают дальше; посреди слова сейчас - набрано начало того.
    return (m_lastSwitchedEarly && now.starts_with(m_lastSwitchedTyped)) ||
        (partial && m_lastSwitchedTyped.starts_with(now));
}

// Слова перепечатываемого с двумя заглавными в начале ("ЕРу еуые" - "THe test", "ЕРуку" - "THere": Shift отпустили
// поздно) - по правилу "ДВух ЗАглавных": вторая буква строчная (так же FixText при "Исправить последнее слово";
// автопереключение переводит слово раньше, чем его увидело бы правило). Латинское слово из трёх букв, которого нет в
// частых (TwoCaps::Matches), - ещё и по словарю: исправляем, если словарь знает его так ("Oxo"), а с двумя заглавными
// нет (PCs, IDs, IPs словарь знает так и есть). Встроенные исключения - и здесь.
// Буфер слов потом - как на экране (ProcessRevert, bufferBegin): иначе правило на конце слова исправило бы его ещё раз.
void WorkerImplement::TwoCapsInKeys(TKeyRevert& keys, HKL to) {
    if (!conf_get_unsafe()->two_caps) return;
    const auto exceptions = TwoCapsExceptions();
    const std::wstring lang = Utils::GetNameForHKL_simple(to);
    std::optional<bool> codeEditor; // латинские имена там не трогаем (как в FixTwoCaps)
    for (size_t i = 0; i < keys.size();) {
        const size_t b = i;
        std::wstring w;
        for (; i < keys.size(); i++) {
            const auto c = InputSender::KeyText(keys[i], to, keys[i].is_caps);
            if (c.size() != 1 || !TwoCaps::IsLetter(c[0])) break;
            w += c;
        }
        if (i == b) {
            i++;
            continue;
        }
        if (TwoCaps::ScriptOf(w[0]) == TwoCaps::Script::Latin) {
            if (!codeEditor) codeEditor = IsCodeEditor();
            if (*codeEditor) continue;
        }
        bool fix = TwoCaps::Matches(w, exceptions);
        if (!fix && w.size() == 3 && TwoCaps::IsUpper(w[0]) && TwoCaps::IsUpper(w[1]) && TwoCaps::IsLower(w[2]) &&
            !TwoCaps::Excepted(w, exceptions)) {
            std::wstring one = w;
            one[1] = TwoCaps::ToLower(one[1]);
            fix = SpellCheck::Check(w, lang, true) == SpellCheck::Result::NotWord &&
                SpellCheck::Check(one, lang, true) == SpellCheck::Result::Word;
        }
        if (fix) {
            LOG_ANY(L"autoswitch: two capitals in {}", w);
            keys[b + 1].is_shift = false;
        }
    }
}

bool WorkerImplement::SwitchTail(size_t begin, HKL to, bool wordEnded) {
    TKeyRevert list = m_cycleList.KeysFrom(begin);
    if (list.empty()) return false;
    TwoCapsInKeys(list, to);
    m_twoCaps = {}; // слово перепечатано заново - отменять прежнее исправление уже нечего
    TextFixed();
    IFS_LOG(ProcessRevert({ .keylist = std::move(list), .lay = to,
                            .flags = SW_CLIENT_PUTTEXT | SW_CLIENT_SetLang | SW_CLIENT_BACKSPACE, .bufferBegin = begin }));
    // Щелчок или другое окно посреди перепечатки: её бросили (ProcessRevert) - не записывать как переключение.
    if (CaretStop()()) {
        LOG_ANY("autoswitch: the retyping was stopped, not counted");
        return false;
    }
    m_cycleList.SetLayFrom(begin, to);
    if (wordEnded) m_cycleList.SetSeparateLast();
    AutoLayoutIsOurs();
    return true;
}

// Число с точками и запятыми, набранными клавишами-буквами ("1ю5ю3", AutoSwitch::NumberFix): напечатать знаками
// раскладки as, раскладку не трогать - пишут на своём языке, промахнулись только точкой (форум, Maz, 11.10.2026).
bool WorkerImplement::FixNumberSigns(size_t begin, HKL as) {
    TKeyRevert list = m_cycleList.KeysFrom(begin);
    if (list.empty()) return false;
    TextFixed();
    IFS_LOG(ProcessRevert({ .keylist = std::move(list), .lay = as, .flags = SW_CLIENT_PUTTEXT | SW_CLIENT_BACKSPACE,
                            .bufferBegin = begin }));
    if (CaretStop()()) {
        LOG_ANY("autoswitch: the retyping was stopped");
        return false;
    }
    m_cycleList.SetLayFrom(begin, as); // на экране - знаки той раскладки: исправлять вручную - от них
    m_cycleList.SetSeparateLast();
    return true;
}

bool WorkerImplement::AutoSwitchLastWord(bool afterSpace, bool atSign) {
    GETCONF;
    if (!cfg->autoswitch || !KeyHold::Allowed(m_holdId)) return false;
    auto keys = afterSpace ? m_cycleList.LastWordKeys() : m_cycleList.TrailingWordKeys();
    if (keys.empty()) return false;
    // record - запомнить слово и причину для журнала (не пароль).
    auto no = [this, &keys](const char* why, bool record = true) {
        LOG_ANY("autoswitch: no, {}", why);
        if (record) {
            std::wstring text;
            for (auto* key : keys) text += InputSender::KeyText(*key, CurLay(), key->is_caps);
            m_autoNo = { text, why };
        }
        return false;
    };
    if (cfg->IsSkipProgramTop() || IsPasswordFocus() || ConsoleBlocked() || cfg->IsAutoSwitchOffTop())
        return no("a password, a console or an excluded program", false);
    if (m_autoWord.backspace) return no("Backspace past the word or in what was switched in it");
    if (m_autoWord.undone) return no("fixed or switched back by hand in this word");
    CheckCurLay();
    const HKL lay = CurLay();
    if (m_cycleList.WordLay(afterSpace) != lay) return no("the layout was switched in this word");
    const std::wstring lang = Utils::GetNameForHKL_simple(lay);
    // С CapsLock - как на экране, ПРОПИСНЫМИ: такое слово - от четырёх букв (AutoSwitch::CapsWord), короче - аббревиатура.
    std::wstring typed;
    for (auto* key : keys) {
        auto c = InputSender::KeyText(*key, lay, key->is_caps);
        if (c.size() != 1) return no("a key that is not one letter");
        typed += c;
    }
    if (ByHandAfterOurs(typed, false)) return no("typed again after the layout was switched back by hand");
    if (AfterBackslash(m_cycleList.Size() - keys.size() - (afterSpace ? 1 : 0)))
        return no("after a backslash: a template, a path or a command");
    const auto exceptions = AutoSwitchExceptions();
    const auto forced = AutoSwitchForced();
    // После щелчка или стрелок в том же окне могли дописывать середину слова: короткие куски (там меньше четырёх букв) не
    // трогаем - если только перед словом в поле не пробел, начало строки или знак (Дмитрий 06.10: щёлкнул в поле ответа,
    // набрал "nj - "Это" ждало соседа). Поле спрашиваем раз за слово и только когда нужно: о коротком и о том, что не
    // может быть русским (AutoSwitch::NotRussian); что уже ответило посреди этого слова (AutoSwitchEarly) - не снова.
    std::optional<int> boundary;
    auto afterBoundary = [&] {
        if (!m_autoWord.moved) return true;
        if (!boundary) {
            if (m_autoWord.boundary != -1)
                boundary = m_autoWord.boundary;
            else {
                boundary = StartedAfterBoundary(typed);
                LOG_ANY(L"autoswitch: {} after a click or arrows, before it in the field: {}", typed,
                        boundary == 1 ? L"not a letter" : boundary == 0 ? L"a letter" : L"unknown");
            }
        }
        return boundary == 1;
    };
    auto minLetters = [&](const std::wstring& there) -> size_t {
        if (!m_autoWord.moved) return 2;
        const size_t n = AutoSwitch::Letters(there).core.size();
        if (n < 2 || n >= 4) return 4;
        return afterBoundary() ? 2 : 4;
    };
    auto dictionary = [](HKL l) {
        return [lang = Utils::GetNameForHKL_simple(l)](const std::wstring& w) { return WordStart::CheckWord(w, lang); };
    };
    auto suggestions = [](HKL l) {
        return [lang = Utils::GetNameForHKL_simple(l)](const std::wstring& w) { return SpellCheck::Suggest(w, lang); };
    };
    // Словарь своего языка и для прописных (словарь Windows прописные принимает любые).
    auto spellEvenCaps = [&lang](const std::wstring& w) { return WordStart::CheckWordEvenCaps(w, lang); };
    // Слово перед этим - контекст коротких слов (AutoSwitch.h); слова перед ним - их переводят вместе с этим.
    bool fixedBefore = false;
    CycleRevertList::TailWord fixedWord;
    const auto tail = m_cycleList.TailWords(afterSpace, 6, &fixedBefore, &fixedWord);
    // Контекст нужен только коротким словам - и считается тогда (в нём поход в словарь за словом перед этим).
    std::optional<AutoSwitch::Context> contextCache;
    auto context = [&]() -> const AutoSwitch::Context& {
        if (!contextCache) contextCache = ContextBefore(m_cycleList, tail, fixedBefore, fixedWord, lay);
        return *contextCache;
    };
    const size_t total = m_cycleList.Size();
    const size_t wordBegin = tail.empty() ? total - keys.size() - (afterSpace ? 1 : 0) : tail[0].begin;
    const size_t wordEnd = wordBegin + keys.size();
    for (HKL other : cfg->layouts_info.EnabledLayouts()) {
        if (other == lay) continue;
        const std::wstring otherLang = Utils::GetNameForHKL_simple(other);
        std::wstring there;
        for (auto* key : keys) {
            auto c = InputSender::KeyText(*key, other, key->is_caps);
            if (c.size() != 1) {
                there.clear();
                break;
            }
            there += c;
        }
        if (there.empty()) continue;
        // Те же буквы и там (русская и украинская раскладки - почти одни клавиши): переключить значило бы сменить только
        // раскладку посреди текста.
        if (AutoSwitch::Lower(there) == AutoSwitch::Lower(typed)) continue;
        // Число с точками и запятыми на клавишах-буквах ("1ю5ю3" - 1.5.3, "м1ю5ю4" - v1.5.4): знаки - той раскладки,
        // раскладка остаётся; русское сокращение впереди ("пю1ю2" - п.1.2) - как набрано (AutoSwitch::NumberFix).
        if (const int keep = AutoSwitch::NumberFix(typed, there); keep >= 0) {
            if (IsPasswordUia()) return no("a password field", false);
            if (!KeyHold::Claim(m_holdId)) return no("too late: the keys went on", false);
            KeyHold::Claimed claimed{ m_holdId };
            LOG_ANY(L"autoswitch: {} -> {}: a number, its signs only (keeping {}), the layout stays", typed, there, keep);
            m_autoNo = {};
            if (FixNumberSigns(wordBegin + keep, other))
                Journal("switched", typed, typed.substr(0, keep) + there.substr(keep), "a number: its signs only, the layout stays");
            return true;
        }
        // "Переключать всегда" - без словаря и правил (кроме исключений): "еру" - the, "ф" - a. Так же - адрес, набранный не
        // в той раскладке, если набранное не слово своего языка: "еюьу" - t.me (AutoSwitch::Address; "июля" там - "b.kz").
        const bool address = AutoSwitch::Address(typed, there) &&
                             (std::any_of(typed.begin(), typed.end(), iswdigit) || dictionary(lay)(typed) != SpellCheck::Result::Word);
        // И сокращение из встроенного списка, которое словарь не решит: "ГЫИ" - USB, "BYY" - ИНН, "Секд" - Ctrl, "зды" - pls,
        // "АИЩ" - FBO (AutoSwitch::KnownShort).
        const bool known = !address && AutoSwitch::KnownShort(typed, there, lang, otherLang, spellEvenCaps);
        const bool userForced = AutoSwitch::Forced(typed, there, forced);
        const bool ruleExcept = AutoSwitch::RuleExcepted(typed, there);
        const bool force = (userForced || ((address || known) && !ruleExcept)) &&
                           !AutoSwitch::Excepted(typed, there, exceptions);
        const char* foreign = nullptr; // там не слово, но набранное - не своего языка: почему (для журнала)
        auto shortWord = AutoSwitch::Short::No;
        if (!force) {
            // ПРОПИСНЫМИ от четырёх букв ("DJPVTPLBZ" - "ВОЗМЕЗДИЯ") - по слову с заглавной, не аббревиатура.
            const bool caps = AutoSwitch::CapsWord(typed, there);
            const std::wstring typedAs = caps ? AutoSwitch::Titled(typed) : typed;
            const std::wstring thereAs = caps ? AutoSwitch::Titled(there) : there;
            const char* why = AutoSwitch::Skip(typedAs, thereAs, 2, exceptions);
            if (!why)
                why = AutoSwitch::DecideWhy(typedAs, thereAs, dictionary(lay), dictionary(other), suggestions(lay),
                                            suggestions(other), ShortWords::TrustDictionary(lang), lang);
            if (why && strcmp(why, "looks like a typo") == 0 && context() != AutoSwitch::Context::Same &&
                (afterBoundary() || boundary != 0)) {
                const bool partner = tail.size() >= 2 &&
                    AutoSwitch::Letters(TailText(m_cycleList, tail[1].begin, tail[1].end, lay)).core.size() >= 2 &&
                    RetroBegin(m_cycleList, tail, fixedBefore, fixedWord, lay, other, exceptions,
                               AutoSwitch::Letters(thereAs).core.size(), false) < tail[0].begin;
                if (AutoSwitch::FrequentThereNotTypo(thereAs, otherLang, context(), partner))
                    why = nullptr;
            }
            // Аббревиатура своего языка перед дефисом ("PHP-yt"): целиком - нет, разве что часть после дефиса (ниже).
            if (!why && AutoSwitch::OwnAbbreviationPart(typed, there, lang, otherLang))
                why = "an abbreviation of its own language before a hyphen";
            if (!why && AutoSwitch::Letters(there).core.size() < minLetters(there))
                why = "too short";
            // Там не слово (или после щелчка/стрелок в поле без TextPattern три буквы сочли короткими) - но с Ы, Ь в начале
            // по-русски не пишут ("Ыфин" - Saby; AutoSwitch::NotRussian), или в набранном сочетания букв, каких в своём языке
            // не бывает, а там - обычные ("ФЗЛЬшккщк" - APKMirror, "фив" - abd; AutoSwitch::Implausible).
            // После щелчка или стрелок - если перед словом в поле не буква: могли дописывать середину слова.
            if (why && (strcmp(why, "not a word in the other layout") == 0 || strcmp(why, "too short") == 0)) {
                const bool wasNotWord = strcmp(why, "not a word in the other layout") == 0;
                if (AutoSwitch::NotRussian(typed, there, lang, otherLang, spellEvenCaps, suggestions(lay)))
                    foreign = "not a Russian word";
                else if (AutoSwitch::Implausible(typed, there, lang, otherLang, spellEvenCaps, suggestions(lay)))
                    foreign = "letters unusual for its language";
                if (foreign && !afterBoundary() && boundary == 0) foreign = nullptr;
                if (foreign) {
                    why = nullptr;
                    if (!wasNotWord) foreign = nullptr;
                }
            }
            // ПРОПИСНЫЕ в три-четыре буквы, каких по-русски не бывает ("ЫЙЕ" - SQT; AutoSwitch::CapsNotRussian): сокращение
            // не из списка. После клика или стрелок - как выше.
            if (why && (strcmp(why, "abbreviation") == 0 || strcmp(why, "no vowels (an abbreviation)") == 0 ||
                        strcmp(why, "not a word in the other layout") == 0) &&
                !AutoSwitch::Excepted(typed, there, exceptions) && !ruleExcept &&
                AutoSwitch::CapsNotRussian(typed, there, lang, otherLang, spellEvenCaps, suggestions(lay)) &&
                (afterBoundary() || boundary != 0)) {
                foreign = "capitals no Russian word has";
                why = nullptr;
            }
            // На знаке посреди набора: буква там стала знаком после редкого слова ("Нуцж" - "Yew;") - опечатка в своём слове,
            // которое пишут дальше, а не слово там. Языку без списков частых слов - не судим.
            auto frequentThere = [&otherLang](const std::wstring& w) {
                return !WordStart::Available(otherLang) ||
                    (w.size() <= 3 ? ShortWords::Frequent(w, otherLang) : WordStart::IsWord(w, otherLang, true));
            };
            if (!why && atSign && AutoSwitch::RareBeforeSign(typedAs, thereAs, frequentThere))
                why = "a letter is a sign after a rare word there";
            // Частое короткое слово своего языка ("шт", "руб", "ул", "gb") словарь может и не знать: "5 шт" - не "5 in".
            if (!why && AutoSwitch::FrequentAsTyped(typed, lang, there))
                why = "a frequent short word as typed";
            // Короткое слово, которое словарь пропускает (ns - "ты", tot - "еще", "f&" - "а?"): по частоте и соседям.
            if (why && !AutoSwitch::Excepted(typed, there, exceptions) && !ruleExcept &&
                (strcmp(why, "too short") == 0 || strcmp(why, "a word as typed") == 0 ||
                 strcmp(why, "a short word with a sign after it") == 0)) {
                shortWord = AutoSwitch::ShortWord(typed, there, lang, otherLang, context(), dictionary(lay));
                if (shortWord != AutoSwitch::Short::No) {
                    LOG_ANY(L"autoswitch: {} / {}: a short word, {}", typed, there, LogPlain(std::wstring(why, why + strlen(why))));
                    why = nullptr;
                }
            }
            if (why) {
                LOG_ANY(L"autoswitch: {} / {}: no, {}", typed, there, LogPlain(std::wstring(why, why + strlen(why))));
                // Целиком - нет, но не в той раскладке только часть после дефиса ("legacy-yfcnhjqrb" - "legacy-настройки",
                // "PHP-yt" - "PHP-не"; AutoSwitch::HyphenTail) или только часть до дефиса ("ШЗ-адрес" - "IP-адрес",
                // "ПшеРги-репозиторий" - "GitHub-репозиторий"; AutoSwitch::HyphenHead).
                auto partSwitches = [&](const std::wstring& ty, const std::wstring& th, bool allowShort) {
                    if (AutoSwitch::Excepted(ty, th, exceptions)) return false;
                    if (AutoSwitch::Forced(ty, th, forced)) return true;
                    if (AutoSwitch::RuleExcepted(ty, th)) return false;
                    if (AutoSwitch::KnownShort(ty, th, lang, otherLang, spellEvenCaps))
                        return true;
                    if (!allowShort && AutoSwitch::Letters(th).core.size() < 3) return false;
                    const bool partCaps = AutoSwitch::CapsWord(ty, th);
                    const std::wstring tyAs = partCaps ? AutoSwitch::Titled(ty) : ty;
                    const std::wstring thAs = partCaps ? AutoSwitch::Titled(th) : th;
                    const char* w = AutoSwitch::Skip(tyAs, thAs, allowShort ? 2 : 3, exceptions);
                    if (!w)
                        w = AutoSwitch::DecideWhy(tyAs, thAs, dictionary(lay), dictionary(other), suggestions(lay),
                                                  suggestions(other), ShortWords::TrustDictionary(lang), lang);
                    if (!w) return !AutoSwitch::FrequentAsTyped(ty, lang, th);
                    if (strcmp(w, "not a word in the other layout") == 0 &&
                        (AutoSwitch::NotRussian(ty, th, lang, otherLang, spellEvenCaps, suggestions(lay)) ||
                         AutoSwitch::Implausible(ty, th, lang, otherLang, spellEvenCaps, suggestions(lay))))
                        return true;
                    if ((strcmp(w, "abbreviation") == 0 || strcmp(w, "no vowels (an abbreviation)") == 0 ||
                         strcmp(w, "not a word in the other layout") == 0) &&
                        AutoSwitch::CapsNotRussian(ty, th, lang, otherLang, spellEvenCaps, suggestions(lay)))
                        return true;
                    return allowShort && AutoSwitch::ShortTail(ty, th, lang, otherLang);
                };
                const size_t tailAt = AutoSwitch::HyphenTail(
                    typed, there, lang, spellEvenCaps,
                    [&](const std::wstring& ty, const std::wstring& th) { return partSwitches(ty, th, true); }, otherLang);
                if (!tailAt) {
                    const size_t headEnd = !atSign
                        ? AutoSwitch::HyphenHead(
                              typed, there, lang, spellEvenCaps,
                              [&](const std::wstring& ty, const std::wstring& th) { return partSwitches(ty, th, false); },
                              otherLang)
                        : 0;
                    if (!headEnd) {
                        m_autoNo = { typed, why };
                        continue;
                    }
                    if (IsPasswordUia()) return no("a password field", false);
                    if (!KeyHold::Claim(m_holdId)) return no("too late: the keys went on", false);
                    KeyHold::Claimed claimed{ m_holdId };
                    const std::wstring from = TailText(m_cycleList, wordBegin, wordBegin + headEnd, lay);
                    LOG_ANY(L"autoswitch: {} -> the part before the hyphen, {}", typed, there.substr(0, headEnd));
                    m_autoNo = {};
                    RetypeTail(wordBegin, wordBegin + headEnd, other, lay);
                    if (!CaretStop()()) {
                        const std::wstring to = TailText(m_cycleList, wordBegin, wordBegin + headEnd, other);
                        m_autoSwitched = { .word = AutoSwitch::Lower(AutoSwitch::Letters(from).core), .at = GetTickCount64(),
                                           .size = m_cycleList.Size(), .typed = from, .there = to, .wordTyped = from,
                                           .wordThere = to, .from = lay, .to = lay, .span = total - wordBegin,
                                           .retro = headEnd, .pair = true, .total = m_cycleList.Total(),
                                           .changes = m_cycleList.Changes() };
                        RememberSwitch(from, to);
                        Journal("switched", from, to, "the part before a hyphen");
                    }
                    return true;
                }
                if (IsPasswordUia()) return no("a password field", false);
                if (!KeyHold::Claim(m_holdId)) return no("too late: the keys went on", false);
                KeyHold::Claimed claimed{ m_holdId };
                const size_t first = wordBegin + tailAt;
                const std::wstring from = TailText(m_cycleList, first, wordEnd, lay);
                LOG_ANY(L"autoswitch: {} -> the part after the hyphen, {}", typed, there.substr(tailAt));
                m_autoNo = {};
                if (!SwitchTail(first, other, true)) return true;
                const std::wstring to = TailText(m_cycleList, first, wordEnd, other);
                m_autoSwitched = { .word = AutoSwitch::Lower(AutoSwitch::Letters(from).core), .at = GetTickCount64(),
                                   .size = m_cycleList.Size(), .typed = from, .there = to, .wordTyped = from, .wordThere = to,
                                   .from = lay, .to = other, .span = total - first, .total = m_cycleList.Total(),
                                   .changes = m_cycleList.Changes() };
                m_lastAutoSwitch = GetTickCount64();
                m_lastSwitchedTyped = AutoSwitch::Lower(AutoSwitch::Letters(from).core);
                m_lastSwitchedEarly = false;
                RememberSwitch(from, to);
                Journal("switched", from, to, "the part after a hyphen");
                return true;
            }
        }
        // Короткие слова перед ним, набранные так же ("f" перед "vj;yj"), - вместе с ним.
        const size_t begin = RetroBegin(m_cycleList, tail, fixedBefore, fixedWord, lay, other, exceptions,
                                        AutoSwitch::Letters(there).core.size());
        const bool retro = !tail.empty() && begin < tail[0].begin;
        // Одно короткое слово без соседа-подтверждения ждёт: его переведёт следующее слово, если переключится.
        if (shortWord == AutoSwitch::Short::WithPartner && !retro) {
            LOG_ANY(L"autoswitch: {} / {}: a short word alone, waits for the next word", typed, there);
            m_autoNo = { typed, "a short word alone" };
            continue;
        }
        if (IsPasswordUia()) return no("a password field", false);
        if (!KeyHold::Claim(m_holdId)) return no("too late: the keys went on", false);
        KeyHold::Claimed claimed{ m_holdId };
        LOG_ANY(L"autoswitch: {} -> {}{}", typed, there,
                !force ? (foreign ? L" (" + StrUtils::Convert(std::string(foreign)) + L")" : std::wstring()) :
                address ? L" (an address)" : known ? L" (a known abbreviation)" : L" (switch always)");
        m_autoNo = {};
        // Переводятся те же клавиши, что проверены (слово до пробела), с короткими словами перед ним.
        const size_t first = retro ? begin : wordBegin;
        auto trimmed = [](std::wstring s) {
            while (!s.empty() && s.back() == L' ') s.pop_back();
            return s;
        };
        const std::wstring from = TailText(m_cycleList, first, wordEnd, lay);
        const std::wstring retroFrom = trimmed(TailText(m_cycleList, first, wordBegin, lay));
        if (!SwitchTail(first, other, true)) return true;
        // В журнал - как на экране (буфер - тоже): перепечатка могла сделать i заглавной, исправить ДВе ЗАглавные.
        const std::wstring to = TailText(m_cycleList, first, wordEnd, other);
        const std::wstring retroTo = trimmed(TailText(m_cycleList, first, wordBegin, other));
        m_autoSwitched = { .word = AutoSwitch::Lower(AutoSwitch::Letters(typed).core), .at = GetTickCount64(),
                           .size = m_cycleList.Size(), .typed = from, .there = to, .wordTyped = typed,
                           .wordThere = TailText(m_cycleList, wordBegin, wordEnd, other), .retroTyped = retroFrom,
                           .retroThere = retroTo, .from = lay, .to = other, .span = total - first,
                           .retro = wordBegin - first, .pair = shortWord == AutoSwitch::Short::WithPartner,
                           .total = m_cycleList.Total(), .changes = m_cycleList.Changes() };
        m_lastAutoSwitch = GetTickCount64();
        m_lastSwitchedTyped = AutoSwitch::Lower(AutoSwitch::Letters(typed).core);
        m_lastSwitchedEarly = false;
        RememberSwitch(typed, there);
        Journal("switched", from, to, foreign ? foreign : "");
        return true;
    }
    if (!atSign && !(m_autoSwitched.early && m_autoSwitched.ends == m_wordEnds)) {
        m_lastAutoSwitch = 0;
        m_lastSwitchedTyped.clear();
        m_lastSwitchedEarly = false;
    }
    return false;
}

bool WorkerImplement::AutoSwitchAtSign() {
    GETCONF;
    if (!cfg->autoswitch || !KeyHold::Allowed(m_holdId)) return false;
    // Знак, одинаковый во всех раскладках и не буква ни в одной (Shift+1 - "!", Shift+0 - ")"), буфер считает границей
    // слова, как пробел: слово перед ним - в конце, проверить как перед пробелом. Здесь оно искалось бы за знаком, где
    // ничего нет, а пробел после знака кончал уже пустое слово: "Щщзы!" после щелчка (посреди слова - буквой позже) не
    // проверялось вовсе (Дмитрий 07.10, журнал отладки).
    if (m_cycleList.EndsWithBoundary()) {
        LOG_ANY("autoswitch: a sign that ends a word in every layout: checked as at its end");
        return AutoSwitchLastWord(true);
    }
    auto keys = m_cycleList.TrailingWordKeys();
    if (keys.size() < 3) return false;
    CheckCurLay();
    const HKL lay = CurLay();
    if (m_cycleList.WordLay(false) != lay) return false;
    const auto& last = *keys.back();
    const std::wstring here = InputSender::KeyText(last, lay, last.is_caps);
    bool sign = false;
    for (HKL other : cfg->layouts_info.EnabledLayouts()) {
        if (other == lay) continue;
        const std::wstring there = InputSender::KeyText(last, other, last.is_caps);
        sign = sign || (there.size() == 1 && there != here && wcschr(L".,;:?!\"'", there[0]));
    }
    if (!sign) return false;
    std::wstring typed;
    for (auto* key : keys) typed += InputSender::KeyText(*key, lay, key->is_caps);
    // Набранное - слово или начало слова своего языка: оно, скорее, ещё пишется ("шаб" - "шаблон", хотя там "if,").
    // Для ПРОПИСНЫХ - как с заглавной ("РЕЕЗЖ" - "HTTP:": словарь Windows любые прописные считает словом).
    const std::wstring core = AutoSwitch::Letters(typed).core;
    if (core.size() < 2) return false;
    if (WordStart::TypedEvenCaps(core, Utils::GetNameForHKL_simple(lay))) {
        LOG_ANY(L"autoswitch: {} at a sign: a word or the beginning of one as typed", typed);
        return false;
    }
    LOG_ANY(L"autoswitch: {} at a sign that ends a word in the other layout: checked as at its end", typed);
    return AutoSwitchLastWord(false, true);
}

void WorkerImplement::AutoSwitchEarly() {
    GETCONF;
    // Посреди этого слова больше не решать: хук до конца слова пропускает буквы без задержки.
    auto never = [this](const char* why) {
        if (KeyHold::Allowed(m_holdId)) KeyHold::earlyDone = true; // запоздалый ответ - уже не об этом слове
        LOG_ANY("autoswitch early: not in this word, {}", why);
    };
    // Без "Не ждать конца слова" сюда приходит только слово "Переключать всегда", набранное целиком (KeyHold::ForcedPoint).
    if (!cfg->autoswitch || !KeyHold::Allowed(m_holdId)) return never("off or too late");
    if (cfg->IsSkipProgramTop() || IsPasswordFocus() || ConsoleBlocked() || cfg->IsAutoSwitchOffTop())
        return never("a password, a console or an excluded program");
    if (m_autoWord.backspace) return never("Backspace past the word or in what was switched in it");
    if (m_autoWord.undone) return never("fixed or switched back by hand in this word");
    CheckCurLay();
    const HKL lay = CurLay();
    if (m_cycleList.WordLay(false) != lay) return never("the layout was switched in this word");
    auto keys = m_cycleList.TrailingWordKeys();
    if (keys.empty()) return;
    std::wstring typed;
    for (auto* key : keys) {
        // С CapsLock - как на экране, ПРОПИСНЫМИ: такое слово - с пятой буквы (AutoSwitch::kCapsEarlyMin).
        auto c = InputSender::KeyText(*key, lay, key->is_caps);
        if (c.size() != 1) return never("a key that is not one letter");
        typed += c;
    }
    if (ByHandAfterOurs(typed, true)) return never("typed again after the layout was switched back by hand");
    if (AfterBackslash(m_cycleList.Size() - keys.size()))
        return never("after a backslash: a template, a path or a command");
    const auto exceptions = AutoSwitchExceptions();
    const auto forced = AutoSwitchForced();
    bool fixedBefore = false;
    CycleRevertList::TailWord fixedWord;
    const auto tail = m_cycleList.TailWords(false, 6, &fixedBefore, &fixedWord);
    // После щелчка или стрелок в том же окне могли дописывать середину слова: на букву позже - если только поле не
    // говорит, что перед словом пробел, начало строки или знак (Дмитрий 07.10: вернулся в окно, щёлкнул в пустое поле,
    // "Щщзы" - четыре буквы - не стало "Oops"). Поле спрашиваем, пока оно не ответит, ответ - на всё слово (и что оно не
    // скажет совсем).
    size_t minLetters = AutoSwitch::kEarlyMin;
    if (m_autoWord.moved) {
        if (m_autoWord.boundary == -1 && keys.size() <= AutoSwitch::kEarlyMin) {
            m_autoWord.boundary = StartedAfterBoundary(typed);
            LOG_ANY(L"autoswitch early: {} after a click or arrows, before it in the field: {}", typed, m_autoWord.boundary);
        }
        if (m_autoWord.boundary != 1) minLetters++;
    }
    const std::wstring lang = Utils::GetNameForHKL_simple(lay);
    bool later = false;
    for (HKL other : cfg->layouts_info.EnabledLayouts()) {
        if (other == lay) continue;
        std::wstring there;
        for (auto* key : keys) {
            auto c = InputSender::KeyText(*key, other, key->is_caps);
            if (c.size() != 1) {
                there.clear();
                break;
            }
            there += c;
        }
        if (there.empty()) continue;
        // Те же буквы и там (русская и украинская раскладки): ждать буквы, которая их различит (ы - і).
        if (AutoSwitch::Lower(there) == AutoSwitch::Lower(typed)) {
            later = true;
            continue;
        }
        const std::wstring otherLang = Utils::GetNameForHKL_simple(other);
        // Свои слова ("Переключать всегда", в нужном виде: mofii) - тоже начала слов: "ьщаш" - mofi…
        auto forcedStarts = [&](const std::wstring& w) {
            const std::wstring l = WordStart::Lower(w);
            for (const auto& f : forced) {
                const std::wstring fl = WordStart::Lower(f);
                if (fl.size() > l.size() && fl.compare(0, l.size(), l) == 0) return true;
            }
            return false;
        };
        auto thereStarts = [&](const std::wstring& w) { return WordStart::There(w, otherLang) || forcedStarts(w); };
        // Слово из "Переключать всегда" набрано целиком - сейчас, не дожидаясь пробела, если так не начинается ни одно
        // слово своего языка. Правило ниже смотрит и на букву раньше, а "рее" - начало "реестр": выученное "http"
        // ("реез") переключалось только на пробеле (Дмитрий 07.10). Прописные - как с заглавной: "АИЩ" словарь считает
        // словом, и выученное FBO ждало пробела (Дмитрий, 22.10.2026; WordStart::TypedEvenCaps). Начало более длинного
        // слова из "Не переключать" - тоже ждёт пробела (ExceptionAhead).
        const bool forcedWhole = AutoSwitch::Forced(typed, there, forced) &&
            !AutoSwitch::Excepted(typed, there, exceptions) && !AutoSwitch::ExceptionAhead(typed, there, exceptions) &&
            !WordStart::TypedEvenCaps(AutoSwitch::Letters(typed).core, lang);
        auto spellEvenCaps = [&](const std::wstring& w) { return WordStart::CheckWordEvenCaps(w, lang); };
        // И сокращение или слово за которым дефис ("ЕСЗ-" - "TCP-", "ШЗ-" - "IP-", "ПшеРги-" - "GitHub-"): часть до
        // дефиса кончилась (KnownShortBeforeHyphen, WordBeforeHyphen).
        const bool shortWhole = !forcedWhole && cfg->autoswitch_early &&
            (AutoSwitch::KnownShortEarly(typed, there, lang, otherLang, minLetters, exceptions, spellEvenCaps) ||
             AutoSwitch::KnownShortBeforeHyphen(typed, there, lang, otherLang, minLetters, exceptions, spellEvenCaps) ||
             AutoSwitch::WordBeforeHyphen(typed, there, lang, otherLang, minLetters, exceptions));
        auto verdict = (forcedWhole || shortWhole) ? AutoSwitch::EarlyVerdict{ AutoSwitch::Early::Switch, nullptr }
            : !cfg->autoswitch_early ? AutoSwitch::EarlyVerdict{ AutoSwitch::Early::Never, "a word of Always switch only" }
            : AutoSwitch::DecideEarly(typed, there, minLetters, exceptions,
                                      [&](const std::wstring& w) { return WordStart::Typed(w, lang); }, thereStarts);
        // "Не в этом слове" (заглавная внутри, аббревиатура) - но там начало слова из "Переключать всегда" или встроенного
        // списка (четыре и больше букв: "РЕЬД" - HTML): ждать его целиком. "ЬЩАш" - заглавная внутри, решение "никогда" на
        // четвёртой букве, и "ЬЩАшш" - MOFii переключалось только на пробеле, а "реез" - http сразу (Дмитрий 07.10).
        auto shortStarts = [&](const std::wstring& w) {
            const std::wstring l = WordStart::Lower(w), code = WordStart::Lower(otherLang.substr(0, 2));
            auto in = [&](const Rules::Words& list) {
                return std::ranges::any_of(list, [&](const std::wstring& v) {
                    return v.size() > l.size() && v.starts_with(l);
                });
            };
            const Rules::Lists& rules = Rules::Current();
            return code == L"en" ? in(rules.shortEn) : code == L"ru" ? in(rules.shortRu) : false;
        };
        if (verdict.what == AutoSwitch::Early::Never && (forcedStarts(there) || shortStarts(there)) &&
            !AutoSwitch::Excepted(typed, there, exceptions))
            verdict = { AutoSwitch::Early::NotYet, "a beginning of a word of Always switch" };
        if (verdict.what != AutoSwitch::Early::Switch) {
            later = later || verdict.what == AutoSwitch::Early::NotYet;
            LOG_ANY(L"autoswitch early: {} / {}: {}, {}", typed, there,
                    verdict.what == AutoSwitch::Early::NotYet ? L"not yet" : L"no",
                    LogPlain(std::wstring(verdict.why, verdict.why + strlen(verdict.why))));
            continue;
        }
        if (IsPasswordUia()) return never("a password field");
        if (!KeyHold::Claim(m_holdId)) return; // пока решали, придержку отпустили (3 с): пальцы печатают дальше
        KeyHold::Claimed claimed{ m_holdId };
        LOG_ANY(L"autoswitch early: {} -> {}", typed, there);
        KeyHold::earlyDone = true;
        // Короткие слова перед ним, набранные так же ("f" перед "vj;y"), - вместе с ним.
        const size_t total = m_cycleList.Size(), wordBegin = tail.empty() ? total - keys.size() : tail[0].begin;
        const size_t begin = tail.empty() ? wordBegin : RetroBegin(m_cycleList, tail, fixedBefore, fixedWord, lay, other, exceptions);
        const std::wstring more(1, kUnfinished);
        const std::wstring from = TailText(m_cycleList, begin, total, lay) + more;
        std::wstring retroFrom = TailText(m_cycleList, begin, wordBegin, lay);
        while (!retroFrom.empty() && retroFrom.back() == L' ') retroFrom.pop_back();
        // Как "Исправить последнее слово", но слово не кончилось: его буквы в буфере остаются одним словом (без
        // SetSeparateLast) - конец слова проверит его целиком, "Исправить последнее слово" вернёт целиком.
        if (!SwitchTail(begin, other, false)) return;
        // В журнал - как на экране (i заглавная, ДВе ЗАглавные исправлены).
        const std::wstring to = TailText(m_cycleList, begin, total, other) + more;
        std::wstring retroTo = TailText(m_cycleList, begin, wordBegin, other);
        while (!retroTo.empty() && retroTo.back() == L' ') retroTo.pop_back();
        m_autoSwitched = { .word = AutoSwitch::Lower(AutoSwitch::Letters(typed).core), .at = GetTickCount64(),
                           .size = m_cycleList.Size(), .typed = from, .there = to, .wordTyped = typed + more,
                           .wordThere = TailText(m_cycleList, wordBegin, total, other) + more, .retroTyped = retroFrom,
                           .retroThere = retroTo, .early = true,
                           .ends = m_wordEnds, .from = lay, .to = other, .span = total - begin, .retro = wordBegin - begin,
                           .total = m_cycleList.Total(), .changes = m_cycleList.Changes() };
        m_lastAutoSwitch = GetTickCount64();
        m_lastSwitchedTyped = AutoSwitch::Lower(AutoSwitch::Letters(typed).core);
        m_lastSwitchedEarly = true;
        RememberSwitch(typed, there);
        Journal("switched", from, to);
        return;
    }
    if (!later) never("nothing to switch to");
}

void WorkerImplement::WarmUpEarly() {
    GETCONF;
    if (!cfg->autoswitch) return;
    Uia();
    // Словари Windows и сочетания букв (AutoSwitch::Implausible) - заранее при старте, а не на первом слове под
    // придержкой клавиш (форум, gutasiho, 29-30.10.2026: первое "GJUJLF" после загрузки системы не успевало за 200 мс).
    for (HKL l : cfg->layouts_info.EnabledLayouts()) {
        const std::wstring lang = Utils::GetNameForHKL_simple(l);
        SpellCheck::Check(L"a", lang);
        WordStart::Combos(lang);
    }
    // Начала слов нужны и словам "Переключать всегда", набранным целиком (AutoSwitchEarly: "реез" - начало "реестр").
    if (!cfg->autoswitch_early && cfg->autoswitch_force.empty()) return;
    for (HKL l : cfg->layouts_info.EnabledLayouts()) WordStart::Available(Utils::GetNameForHKL_simple(l));
}

std::vector<std::wstring> WorkerImplement::AutoSwitchExceptions() {
    std::vector<std::wstring> words;
    for (const auto& e : conf_get_unsafe()->autoswitch_exceptions) words.push_back(StrUtils::Convert(e));
    return words;
}

std::vector<std::wstring> WorkerImplement::AutoSwitchForced() {
    std::vector<std::wstring> words;
    for (const auto& e : conf_get_unsafe()->autoswitch_force) words.push_back(StrUtils::Convert(e));
    return words;
}

void WorkerImplement::Journal(const char* what, const std::wstring& from, const std::wstring& to,
                              const std::string& note) {
    GETCONF;
    if (!cfg->autoswitch || !cfg->autoswitch_journal) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const std::wstring label = StrUtils::Convert(std::string(LOC(what)));
    const std::wstring after = note.empty() ? L"" : L"  [" + StrUtils::Convert(note) + L"]";
    const std::wstring line = std::format(L"{:02}.{:02}.{:04} {:02}:{:02}:{:02}  {:<10} {} \u2192 {}  ({}){}\r\n", st.wDay,
                                          st.wMonth, st.wYear, st.wHour, st.wMinute, st.wSecond, label, from, to,
                                          ForegroundProgram(), after);
    // Пишет файл поток окна (gui2/main.cpp, WriteJournalLine): здесь, пока хук держит нажатия, диск (и антивирус на нём)
    // не ждём. Строка - с временем и программой этой минуты.
    auto* utf8 = new std::string(StrUtils::Convert(line));
    if (!PostGuiMessage(WM_JournalLine, 0, (LPARAM)utf8)) delete utf8;
}

void WriteJournalLine(const std::string& utf8) {
    namespace fs = std::filesystem;
    auto tryDir = [&](const fs::path& dir) {
        std::error_code ec;
        fs::create_directories(dir, ec);
        const fs::path file = dir / L"autoswitch.log";
        if (fs::exists(file, ec) && fs::file_size(file, ec) > 1024 * 1024) // больше мегабайта - в старый, начать заново
            fs::rename(file, dir / L"autoswitch.old.log", ec);
        std::ofstream out(file, std::ios::binary | std::ios::app);
        if (!out) return false;
        out.write(utf8.data(), (std::streamsize)utf8.size());
        return (bool)out;
    };
    if (tryDir(PathUtils::GetPath_folder_noLower2() / L"log")) return;
    wchar_t local[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) > 0)
        tryDir(fs::path(local) / L"FluentSwitcher" / L"log");
}

void WorkerImplement::RememberSwitch(const std::wstring& typed, const std::wstring& there) {
    m_recentSwitches.emplace_back(AutoSwitch::Lower(AutoSwitch::Letters(typed).core),
                                  AutoSwitch::Lower(AutoSwitch::Letters(there).core));
    if (m_recentSwitches.size() > 64) m_recentSwitches.pop_front();
}

bool WorkerImplement::HyphenTailOnly() {
    GETCONF;
    auto keys = m_cycleList.LastWordKeys();
    if (keys.empty()) keys = m_cycleList.TrailingWordKeys();
    const HKL lay = CurLay(), next = cfg->layouts_info.NextEnabledLayout(lay);
    if (keys.empty() || !lay || !next) return false;
    std::wstring typed, there;
    for (auto* key : keys) {
        const auto a = InputSender::KeyText(*key, lay, key->is_caps), b = InputSender::KeyText(*key, next, key->is_caps);
        if (a.size() != 1 || b.size() != 1) return false;
        typed += a;
        there += b;
    }
    const std::wstring lang = Utils::GetNameForHKL_simple(lay), nextLang = Utils::GetNameForHKL_simple(next);
    // Часть после дефиса - не слово своего языка, а там - слово (или частое короткое: "PHP-yt" - "PHP-не").
    auto tailSwitches = [&](const std::wstring& ty, const std::wstring& th) {
        const auto t = AutoSwitch::Letters(ty), a = AutoSwitch::Letters(th);
        if (t.core.empty() || a.core.empty()) return false;
        return (SpellCheck::CheckAnyCase(t.core, lang) == SpellCheck::Result::NotWord &&
                SpellCheck::CheckAnyCase(a.core, nextLang) == SpellCheck::Result::Word) ||
            AutoSwitch::ShortTail(ty, th, lang, nextLang);
    };
    const size_t at = AutoSwitch::HyphenTail(typed, there, lang,
        [&lang](const std::wstring& w) { return SpellCheck::CheckAnyCaseEvenCaps(w, lang); }, tailSwitches, nextLang);
    if (at) LOG_ANY(L"fix the last word: only the part after the hyphen, {}", typed.substr(at));
    return at > 0;
}

std::optional<WorkerImplement::HandFix> WorkerImplement::TakeHandFix(bool tailOnly) {
    GETCONF;
    // Где автопереключение отключено (в том числе для окна или консоли), ручные исправления не учат "Переключать всегда"
    // (форум, Ringil, 23.11.2026: PyCharm в "Без автопереключения" засорял autoswitch_force обычными словами).
    if (!cfg->autoswitch || IsPasswordFocus() || ConsoleBlocked() || cfg->IsAutoSwitchOffTop()) return std::nullopt;
    auto keys = m_cycleList.LastWordKeys();
    if (keys.empty()) keys = m_cycleList.TrailingWordKeys();
    const HKL lay = CurLay(), next = cfg->layouts_info.NextEnabledLayout(lay);
    if (keys.empty() || !lay || !next) return std::nullopt;
    // Исправляют только часть после дефиса - она и в счёт.
    if (tailOnly)
        for (size_t i = keys.size(); i-- > 0;)
            if (InputSender::KeyText(*keys[i], lay, false) == L"-") {
                keys.erase(keys.begin(), keys.begin() + i + 1);
                break;
            }
    if (keys.empty()) return std::nullopt;
    HandFix fix;
    for (auto* key : keys) {
        fix.typed += InputSender::KeyText(*key, lay, key->is_caps);
        fix.fixed += InputSender::KeyText(*key, next, key->is_caps);
    }
    fix.lang = Utils::GetNameForHKL_simple(lay);
    // Только что отменённое автопереключение исправляют снова ("Shift дважды" по привычке сразу после него - отмена, ещё
    // раз - обратно): переключение было верным, отмена не в счёт исключений (иначе на третий раз верное слово ушло бы в
    // "Не переключать").
    const auto undone = std::exchange(m_lastUndo, {});
    if (!undone.word.empty() && GetTickCount64() - undone.at < 10000 &&
        AutoSwitch::Lower(AutoSwitch::Letters(fix.typed).core) == undone.word)
        fix.undoneAgain = undone.word;
    // Почему автопереключение его не тронуло: проверяло это слово - его причина; нет - до проверки не дошло (быстрый
    // набор во время другой проверки, окно от администратора, отключено).
    fix.why = m_autoNo.typed == fix.typed ? m_autoNo.why : "not checked";
    return fix;
}

// Слово, которое автопереключение не тронуло, исправили вручную: в счёт "Переключать всегда" (на третий раз - туда,
// gui2/main.cpp) - в нужном виде, строчными. Не в счёт:
//   - одна буква, знак внутри (кроме дефисов на тех же клавишах: "у-Куышвутсн" - e-Residency) или цифры (адрес, код) -
//     кроме цифр впереди трёх и больше букв: "4звф" - 4pda (Дмитрий, 18.10.2026), в список - с ними;
//   - набранное - слово своего языка (или словаря нет): "Переключать всегда" обходит словарь, и выученное "ты" (из
//     "ns") переключало бы каждое английское ns; набранное ПРОПИСНЫМИ словарь проверяет строчными и с заглавной
//     ("DC{D-DLY{-DDW" - ВСХВ-ВДНХ-ВВЦ, Maz на форуме, 10.10: как набрано, он пропускает любые прописные);
//   - поздняя отмена автопереключения (больше 10 с после него): возвращают то, что оно переключило ("лог" - "kju"),
//     и выученное "kju" ломало бы правильно набранное "лог";
//   - слово из "Не переключать" и слово, которое и так в "Переключать всегда".
std::wstring WorkerImplement::LearnableFix(const HandFix& fix) {
    if (!fix.undoneAgain.empty()) return {};
    const auto part = AutoSwitch::Letters(fix.fixed);
    const std::wstring word = AutoSwitch::Lower(part.core);
    const auto typedPart = AutoSwitch::Letters(fix.typed);
    const std::wstring typedCore = typedPart.core, typed = AutoSwitch::Lower(typedCore);
    const auto digit = [](wchar_t c) { return iswdigit(c) != 0; };
    const std::wstring lead = fix.typed.substr(0, typedPart.begin);
    const bool digitsLead = !lead.empty() && std::ranges::all_of(lead, digit) &&
        !std::ranges::any_of(fix.typed.substr(typedPart.begin), digit) && word.size() >= 3;
    if (word.size() < 2 || (part.inner && !AutoSwitch::HyphensKept(fix.typed, fix.fixed, part)) ||
        (std::ranges::any_of(fix.typed, digit) && !digitsLead))
        return {};
    if (SpellCheck::CheckAnyCaseEvenCaps(typedCore, fix.lang) != SpellCheck::Result::NotWord) return {};
    for (const auto& [was, became] : m_recentSwitches)
        if (!became.empty() && typed.starts_with(became) && word.starts_with(was)) return {};
    if (AutoSwitch::Excepted(fix.typed, fix.fixed, AutoSwitchExceptions()) ||
        AutoSwitch::Forced(fix.typed, fix.fixed, AutoSwitchForced()))
        return {};
    return digitsLead ? lead + word : word;
}

void WorkerImplement::HandFixDone(const HandFix& fix) {
    GETCONF;
    if (!fix.undoneAgain.empty()) PostWord(WM_AutoSwitchUnlearn, fix.undoneAgain);
    // Исправили обратно то, что только что исправили вручную (случайное нажатие - и ещё одно, назад): оба - не слова для
    // "Переключать всегда"; ушедшее в счёт - снять.
    const auto prev = std::exchange(m_lastHandFix, {});
    const bool back = !prev.fixed.empty() && GetTickCount64() - prev.at < 10000 &&
        AutoSwitch::Lower(AutoSwitch::Letters(fix.fixed).core) == prev.typed &&
        AutoSwitch::Lower(AutoSwitch::Letters(fix.typed).core) == prev.fixed;
    if (back && prev.counted)
        PostWord(WM_AutoSwitchUnlearnForce, prev.fixed);
    const std::wstring learn = back ? std::wstring() : LearnableFix(fix);
    // Пароль - ни в счёт, ни в журнал. Спрашиваем поле (UI Automation) только когда есть что записать; исправление уже
    // напечатано - вопрос его не задерживает.
    if (learn.empty() && !cfg->autoswitch_journal) {
        if (!back) m_lastHandFix = { AutoSwitch::Lower(AutoSwitch::Letters(fix.fixed).core),
                                     AutoSwitch::Lower(AutoSwitch::Letters(fix.typed).core), false, GetTickCount64() };
        return;
    }
    if (IsPasswordFocus() || IsPasswordUia()) return;
    if (!learn.empty()) PostWord(WM_AutoSwitchLearnForce, learn);
    if (!back) m_lastHandFix = { AutoSwitch::Lower(AutoSwitch::Letters(fix.fixed).core),
                                 AutoSwitch::Lower(AutoSwitch::Letters(fix.typed).core), !learn.empty(), GetTickCount64() };
    if (!cfg->autoswitch_journal) return;
    Journal("by hand", fix.typed, fix.fixed,
            !fix.undoneAgain.empty() ? "fixed again right after switching back: the switch was right"
            : back                   ? "fixed back right after a fix by hand: not counted"
                                     : fix.why);
}

bool WorkerImplement::CountAutoSwitchUndo(AutoUndo* undo) {
    auto last = std::exchange(m_autoSwitched, {});
    if (last.word.empty() || GetTickCount64() - last.at > 10000) return false;
    if (last.early) {
        // Посреди слова: исправляют то же слово - его ещё набирают или только что кончили пробелом.
        const bool same = m_wordEnds == last.ends ? !m_cycleList.TrailingWordKeys().empty()
                                                  : m_wordEnds == last.ends + 1 && !m_cycleList.LastWordKeys().empty();
        if (!same) return false;
        if (m_wordEnds == last.ends) m_autoWord.undone = true; // слово ещё набирают: в нём больше не переключать
    }
    // После переключения ничего не набирали и не стирали (Changes() - и после 90 клавиш, когда Size() уже не растёт; и
    // стёрли 4 клавиши, набрали 4 другие - отменилось бы уже не то).
    else if (m_cycleList.Size() != last.size || m_cycleList.Changes() != last.changes)
        return false;
    // Переведённое - всё, что с него начинается (набранное после переключения посреди слова - тоже: Total() вырос на
    // столько). Стёрли больше, чем набрали, - уже не то: как обычно, вернётся последнее слово.
    const size_t keys = last.span && m_cycleList.Total() >= last.total ? last.span + (m_cycleList.Total() - last.total) : 0;
    const bool span = keys && keys <= m_cycleList.Size() && last.retro < keys;
    if (span && last.retro && !last.pair) {
        // Слово переключено уверенно, а короткие перед ним - по соседству: сначала вернуть только их (ошибиться могли в
        // них); слово остаётся, и следующее нажатие вернёт его - уже в счёт исключений.
        LOG_ANY(L"autoswitch: {} switched back", last.retroTyped);
        Journal("switched back", last.retroThere, last.retroTyped);
        auto rest = last;
        rest.at = GetTickCount64();
        rest.typed = last.wordTyped;
        rest.there = last.wordThere;
        rest.retroTyped.clear();
        rest.retroThere.clear();
        rest.span = last.span - last.retro;
        rest.retro = 0;
        m_autoSwitched = rest;
        if (undo) *undo = { .tail = keys, .retro = last.retro, .all = false, .from = last.from, .to = last.to };
        return true;
    }
    LOG_ANY(L"autoswitch: {} switched back", last.word);
    Journal("switched back", last.there, last.typed);
    // Переключено по записям "Переключать всегда" - и те, что исключение закроет (AutoSwitch::ForcedCoveredBy): уйдёт слово
    // в "Не переключать" - они уйдут из того списка. "слово\tзапись\tзапись". Посреди слова к тексту приписано "…" - без
    // него (запись со знаками, "4pda", ".NET", сравнивается целиком).
    auto bare = [](std::wstring s) {
        if (!s.empty() && s.back() == kUnfinished) s.pop_back();
        return s;
    };
    std::wstring learn = last.word;
    for (const auto& f : AutoSwitch::ForcedCoveredBy(bare(last.wordTyped), bare(last.wordThere), last.word, AutoSwitchForced()))
        learn += L'\t' + f;
    PostWord(WM_AutoSwitchLearn, learn);
    m_lastUndo = { .word = last.word, .at = GetTickCount64() };
    if (undo && span) {
        const bool headOnly = last.from == last.to && last.retro > 0;
        *undo = { .tail = keys, .retro = headOnly ? last.retro : 0, .all = !headOnly, .from = last.from, .to = last.to };
    }
    return true;
}

void WorkerImplement::AutoWordEnd() {
    m_wordEnds++;
    m_autoWord.backspace = m_autoWord.moved = m_autoWord.undone = m_autoWord.twoCapsUndone = false;
    m_autoWord.boundary = -1;
    if (!conf_get_unsafe()->autoswitch) return;
    CheckCurLay();
    m_autoWord.lay = CurLay();
}

void WorkerImplement::FixTwoCaps(bool afterSpace, bool atSign) {
    GETCONF;
    if ((!cfg->two_caps && !cfg->fix_lone_i) || !KeyHold::Allowed(m_holdId) || cfg->IsSkipProgramTop() || IsPasswordFocus() ||
        ProgramConfig::OwnWindowTop())
        return;
    // Это слово исправили на знаке после него, и исправление отменили: так и оставить - иначе пробел или Enter исправили
    // бы его снова.
    if (m_autoWord.twoCapsUndone) return;
    std::wstring space = afterSpace ? L" " : L"";
    auto keys = afterSpace ? m_cycleList.LastWordKeys() : m_cycleList.TrailingWordKeys();
    // Знак, одинаковый во всех раскладках ("!", ")"), - граница слова (AnalyzeTyped): слово - перед ним, а знак стереть и
    // напечатать вместе с ним, как пробел ("НЕт!" - "Нет!").
    const bool boundary = atSign && keys.empty() && m_cycleList.EndsWithBoundary();
    if (boundary) keys = m_cycleList.LastWordKeys();
    if (keys.empty()) return;
    const HKL lay = CurLay();
    if (boundary) {
        space = InputSender::KeyText(m_cycleList.KeyAt(m_cycleList.Size() - 1), lay, false);
        if (space.size() != 1) return;
    }
    std::wstring text;
    for (auto* key : keys) {
        if (key->is_caps) return; // с CapsLock регистр значит другое
        auto c = InputSender::KeyText(*key, lay, false);
        if (c.size() != 1) return; // клавиша = один символ, иначе не сосчитать, что стирать
        text += c;
    }
    // На знаке: эта клавиша в этой раскладке - знак, а не буква (в русской на месте ". , ; '" - ю б ж э): слово ещё пишется.
    if (atSign && !boundary && (TwoCaps::IsLetter(text.back()) || iswdigit(text.back()))) return;
    std::optional<bool> codeEditor;
    auto inCodeEditor = [&] {
        if (!codeEditor) codeEditor = IsCodeEditor();
        return *codeEditor;
    };
    auto fix = cfg->two_caps ? TwoCaps::Analyze(text, TwoCapsExceptions()) : TwoCaps::Fix{};
    // В редакторе кода латинское слово с двумя заглавными - имя (ILogger, IEnumerable, QString, TForm): не трогаем.
    // Русское (комментарий) - исправляем.
    if (!fix.tail.empty() && TwoCaps::ScriptOf(fix.word[0]) == TwoCaps::Script::Latin && inCodeEditor()) {
        LOG_ANY("two caps: a Latin word in a code editor, left as typed");
        fix = {};
    }
    // На знаке, который бывает и внутри слова ("IList.Count", "NUnit.Framework", "VKontakte.ru"): исправляем, только
    // если исправленное знает словарь ("OLd." - "Old.", "ЧТо," - "Что,"); нет - на пробеле, когда видно всё слово.
    if (!fix.tail.empty() && atSign && !boundary && !fix.upper) {
        std::wstring fixedWord = fix.word;
        fixedWord[1] = TwoCaps::ToLower(fixedWord[1]);
        if (SpellCheck::Check(fixedWord, Utils::GetNameForHKL_simple(lay)) != SpellCheck::Result::Word) {
            LOG_ANY(L"two caps: {} at a sign is not a known word, left for the word end", fixedWord);
            fix = {};
        }
    }
    // Английское i отдельным словом - I; только в английской раскладке и не в консоли или редакторе кода (там i -
    // переменная: for i in, int i = 0). Не на знаке: "i." может быть началом "i.e.", "i.txt" - решит пробел ("!" и ")" -
    // граница, слово кончилось).
    if (fix.tail.empty() && (!atSign || boundary) && cfg->fix_lone_i && Utils::GetNameForHKL_simple(lay).starts_with(L"en") &&
        !IsConsole() && !inCodeEditor())
        fix = TwoCaps::LoneI(text, TwoCapsExceptions());
    if (fix.tail.empty()) return;
    // Поле пароля в браузере, программе на Electron, WinUI - не окно Edit, IsPasswordFocus его не видит: "PAssword" ушёл
    // бы "Password". Спрашиваем UI Automation, только когда исправлять уже есть что.
    if (IsPasswordUia()) {
        LOG_ANY("two caps: a password field, left as typed");
        return;
    }
    // Слово, набранное в чужой раскладке ("GJgsnrf" - не английское, "попытка" - русское): правило его не трогает, его
    // исправит перевод раскладки, и сразу с заглавными ("Попытка"). Словари - Windows (WinDictionary.h); нет словаря -
    // как раньше.
    if (!fix.upper && SpellCheck::Check(fix.word, Utils::GetNameForHKL_simple(lay)) == SpellCheck::Result::NotWord) {
        for (HKL other : cfg->layouts_info.EnabledLayouts()) {
            if (other == lay) continue;
            std::wstring there;
            for (auto* key : keys) there += InputSender::KeyText(*key, other, false);
            size_t begin = 0, end = there.size();
            while (begin < end && !TwoCaps::IsLetter(there[begin])) begin++;
            while (end > begin && !TwoCaps::IsLetter(there[end - 1])) end--;
            const std::wstring word = there.substr(begin, end - begin);
            if (!word.empty() && SpellCheck::Check(word, Utils::GetNameForHKL_simple(other)) == SpellCheck::Result::Word) {
                LOG_ANY(L"two caps: {} is {} in the other layout, left for the layout fix", fix.word, word);
                return;
            }
        }
    }
    const std::wstring typed = text.substr(fix.from);
    if (!KeyHold::Claim(m_holdId)) return; // пока решали, придержку отпустили (3 с): пальцы печатают дальше
    KeyHold::Claimed claimed{ m_holdId };
    LOG_ANY(L"two caps: {} -> {}{}", text, text.substr(0, fix.from), fix.tail);
    TextFixed();
    LiftHeldMods();
    const int delay = RetypeDelay();
    const auto stop = CaretStop();
    SettleBeforeErase();
    InputSender::SendVkKeyPaced(VK_BACK, (int)(typed.size() + space.size()), delay, stop); // со второй буквы (и пробел)
    PauseAfterErase(); // новый Блокнот теряет первую букву, если она приходит сразу за стиранием
    InputSender::SendTextPaced(fix.tail + space, delay, stop);
    if (stop()) {
        LOG_ANY("two caps stopped: the caret moved");
        m_twoCaps = {};
        return;
    }
    keys[fix.from]->is_shift = fix.upper; // и в буфере слов: вторая буква теперь строчная (i - заглавная)
    // Отмена - после пробела и знака (и пробела после него: KeepUndoOverSpace): после Enter сообщение уже ушло, после Tab
    // курсор может быть в другом поле.
    if (afterSpace || atSign)
        m_twoCaps = { fix.word, typed, fix.tail, GetTickCount64(), m_cycleList.Size(), keys[fix.from], m_cycleList.Changes(),
                      fix.upper, space };
    else
        m_twoCaps = {};
}

// ДВе ЗАглавные: английское слово из трёх букв ("THe", "WAs") исправляется, если оно частое (TwoCaps::KnownEnglish).
static const bool s_twoCapsEnglish = (TwoCaps::KnownEnglish =
    [](const std::wstring& lower) { return WordStart::IsWord(lower, L"en", true); }, true);

std::vector<std::wstring> WorkerImplement::TwoCapsExceptions() {
    std::vector<std::wstring> words;
    for (const auto& e : conf_get_unsafe()->two_caps_exceptions) words.push_back(StrUtils::Convert(e));
    return words;
}

void WorkerImplement::FixTwoCapsInKeys(TKeyRevert& keys, HKL lay) {
    std::wstring text;
    for (const auto& key : keys) {
        if (key.is_caps) return;
        auto c = InputSender::KeyText(key, lay, false);
        if (c.size() != 1) return; // клавиша = один символ, иначе не сопоставить
        text += c;
    }
    const std::wstring fixed = TwoCaps::FixText(text, TwoCapsExceptions());
    if (fixed == text) return;
    // В редакторе кода латинские слова с двумя заглавными - имена (ILogger, QString): как в FixTwoCaps, не трогаем.
    const bool codeEditor = IsCodeEditor();
    std::wstring result = text;
    for (size_t i = 0; i < text.size(); i++) {
        if (fixed[i] == text[i]) continue;
        size_t b = i;
        while (b > 0 && TwoCaps::IsLetter(text[b - 1])) b--;
        if (codeEditor && TwoCaps::ScriptOf(text[b]) == TwoCaps::Script::Latin) continue;
        keys[i].is_shift = false;
        result[i] = fixed[i];
    }
    if (result != text) LOG_ANY(L"two caps in the layout fix: {} -> {}", text, result);
}

// Английское i отдельным словом в переводимом - I (TwoCaps::LoneIText): короткое слово, переведённое вместе со словом
// после него, - теми же клавишами, без Shift ("ш цшдд" было "i will"; Дмитрий, 22.10.2026). Как в FixTwoCaps: только в
// английскую раскладку, не в консоли и не в редакторе кода; с CapsLock регистр значит другое.
void WorkerImplement::LoneIInKeys(TKeyRevert& keys, HKL lay) {
    if (!conf_get_unsafe()->fix_lone_i || !Utils::GetNameForHKL_simple(lay).starts_with(L"en")) return;
    std::wstring text;
    for (const auto& key : keys) {
        if (key.is_caps) return;
        auto c = InputSender::KeyText(key, lay, false);
        if (c.size() != 1) return; // клавиша = один символ, иначе не сопоставить
        text += c;
    }
    const std::wstring fixed = TwoCaps::LoneIText(text, TwoCapsExceptions());
    if (fixed == text || IsConsole() || IsCodeEditor()) return;
    for (size_t i = 0; i < text.size(); i++)
        if (fixed[i] != text[i]) keys[i].is_shift = true;
    LOG_ANY(L"i alone in the layout fix: {} -> {}", text, fixed);
}

bool WorkerImplement::TwoCapsUndoReady() const {
    return !m_twoCaps.word.empty() && GetTickCount64() - m_twoCaps.at <= 10000 && m_cycleList.Size() == m_twoCaps.size &&
        m_cycleList.Changes() == m_twoCaps.changes;
}

void WorkerImplement::KeepUndoOverSpace() {
    const size_t size = m_cycleList.Size(), changes = m_cycleList.Changes();
    // Этот пробел - единственное, что набрали после исправления (Size() после 90 клавиш не растёт - Changes() растёт).
    auto onlySpace = [&](size_t was, size_t wasChanges) { return changes == wasChanges + 1 && (size == was + 1 || size == was); };
    if (!m_twoCaps.word.empty() && m_twoCaps.space.find(L' ') == std::wstring::npos &&
        onlySpace(m_twoCaps.size, m_twoCaps.changes)) {
        m_twoCaps.size = size;
        m_twoCaps.changes = changes;
        m_twoCaps.space += L" ";
    }
    // То же - переключению на знаке после слова (AutoSwitchAtSign): перед пробелом - не пробел (переключено не на пробеле).
    if (!m_autoSwitched.word.empty() && !m_autoSwitched.early && size >= 2 &&
        m_cycleList.KeyAt(size - 2).type != KEYTYPE_SPACE && onlySpace(m_autoSwitched.size, m_autoSwitched.changes)) {
        m_autoSwitched.size = size;
        m_autoSwitched.changes = changes;
    }
}

bool WorkerImplement::UndoTwoCaps() {
    // И указатель на клавишу (key) годен, только если буфер тот же (TwoCapsUndoReady).
    if (!TwoCapsUndoReady()) {
        m_twoCaps = {};
        return false;
    }
    auto last = std::exchange(m_twoCaps, {});
    LOG_ANY(L"two caps: {} back, it is an exception now", last.word);
    const int delay = RetypeDelay();
    const auto stop = CaretStop();
    InputSender::SendVkKeyPaced(VK_BACK, (int)(last.fixed.size() + last.space.size()), delay, stop);
    PauseAfterErase();
    InputSender::SendTextPaced(last.typed + last.space, delay, stop);
    if (stop()) return true; // курсор переехал: бросили, не в счёт
    last.key->is_shift = !last.upper;
    // Исправляли на знаке, слово ещё не кончилось: пробел или Enter после него не должны исправить его снова.
    if (last.space.empty()) m_autoWord.twoCapsUndone = true;
    PostWord(WM_TwoCapsLearn, last.word);
    return true;
}

TStatus WorkerImplement::GetClipStringCallback() {
    LOG_ANY(L"GetClipStringCallback");
    // Отдельное сообщение, позже сочетания: его придержка (если оно было набрано под ней) уже отпущена, и по её номеру
    // CaretStop остановил бы вставку - щелчок и смена окна считаются с этой минуты (KeyHold::caretMoves).
    m_holdId = 0;
    m_caretBase = KeyHold::caretMoves;

    auto data = m_clipWorker.getCurString();

    bool pasted = false;
    if (data.empty()) {
        LOG_ANY(L"data empty");
    } else {
        if (m_lastRevertRequest == hk_RevertLine && data.find_first_of(L"\r\n") != std::wstring::npos) {
            // Shift+Home перевода строки не выделяет. Он в буфере - значит, выделять было нечего (курсор
            // в начале строки), а программа по Ctrl+C без выделения скопировала всю строку (VS Code и др.).
            LOG_ANY(L"line: copied text has a line break, nothing was selected. skip");
        } else if (Utils::is_in(m_lastRevertRequest, hk_RevertSelelected, hk_RevertLine)) {
            // Выделенное переводится в другую раскладку в памяти и вставляется одним Ctrl+V. Раньше оно
            // перепечатывалось клавишами: Блокнот Windows 11 терял первую из них ("эта" -> "та"), а раскладка
            // определялась по каждому символу отдельно ("комбинация" -> "ком,инация"). См. LayoutConvert.h.
            GETCONF;
            std::vector<HKL> layouts{ std::from_range, cfg->layouts_info.EnabledLayouts() };
            HKL from = LayoutConvert::Source(data, layouts, CurLay());
            HKL to = cfg->layouts_info.NextEnabledLayout(from);
            // Слова другой раскладки среди текста ("Ыещз" в «NTgthm» и «Ыещз») - по словарю, каждое отдельно; больше
            // 1000 таких слов не проверяем (выделили полдокумента - не держать буфер обмена).
            int checks = 0;
            auto next = [&cfg](HKL lay) { return cfg->layouts_info.NextEnabledLayout(lay); };
            auto wrong = [&checks](const std::wstring& word, HKL lay, const std::wstring& conv, HKL to) {
                if (++checks > 1000) return false;
                if (!SpellCheck::WrongLayout(word, Utils::GetNameForHKL_simple(lay), conv, Utils::GetNameForHKL_simple(to)))
                    return false;
                LOG_ANY(L"convert: {} -> {} by the dictionary", word, conv);
                return true;
            };
            auto converted = (to == 0 || to == from) ? data : LayoutConvert::ConvertWords(data, from, to, layouts, next, wrong);
            if (to == 0 || to == from) {
                LOG_WARN(L"no layout to convert {} to", (void*)from);
            } else if (converted == data) {
                // Ни одной буквы (цифры, знаки; Excel без выделения копирует всю ячейку): текст тот же,
                // и раскладку не меняем - иначе она переключится "сама".
                LOG_ANY(L"convert: nothing changes. skip");
            } else {
                const bool code = IsCodeEditor();
                if (cfg->two_caps && !code) converted = TwoCaps::FixText(converted, TwoCapsExceptions()); // "LDe[" -> "Двух"
                if (cfg->fix_lone_i && !code && PRIMARYLANGID(LOWORD((UINT_PTR)to)) == LANG_ENGLISH)
                    converted = TwoCaps::LoneIText(converted, TwoCapsExceptions());
                LOG_ANY(L"convert selected {} -> {}, {} chars", (void*)from, (void*)to, converted.size());
                m_cycleList.Clear();
                TextFixed();
                RequestWaitClip(CLRMY_hk_INSERT);
                m_clipWorker.setString(converted);
                IFS_LOG(ProcessRevert({ .lay = to, .flags = SW_CLIENT_SetLang | SW_CLIENT_NO_WAIT_LANG | SW_CLIENT_CTRLV }));
                AutoLayoutIsOurs();
                pasted = true;
            }
        } else if (m_lastRevertRequest == hk_TranslitSelected) {
            // Транслитом (Translit.h): кириллица - латиницей. Украинский - по его буквам или по украинской раскладке.
            // Кириллицы нет - обратно, латиница кириллицей ("ZIMA" - "ЗИМА").
            const bool uk = Translit::UkrainianText(data) || PRIMARYLANGID(LOWORD((UINT_PTR)CurLay())) == LANG_UKRAINIAN;
            const std::string& name = conf_get_unsafe()->translit_table;
            const auto table = name == "wikipedia" ? Translit::Table::Wikipedia
                             : name == "passport"  ? Translit::Table::Passport
                             : name == "mosmetro"  ? Translit::Table::Mosmetro
                                                   : Translit::Table::Reversible;
            std::wstring latin = Translit::Convert(data, uk, table);
            const bool back = latin == data;
            // Неоднозначное (ts - ц или тс, e - е или э) - по русскому словарю Windows: "prigoditsya" - "пригодится".
            if (back) latin = Translit::ToCyrillic(data, [](const std::wstring& w) {
                return SpellCheck::CheckAnyCaseEvenCaps(w, L"ru-RU") == SpellCheck::Result::Word;
            });
            if (latin == data) {
                LOG_ANY(L"translit: no letters to change. skip");
            } else {
                LOG_ANY(L"translit ({}): {} -> {} chars", back ? L"back to Cyrillic" : uk ? L"Ukrainian" : L"Russian",
                        data.size(), latin.size());
                TextFixed();
                RequestWaitClip(CLRMY_hk_INSERT);
                m_clipWorker.setString(latin);
                IFS_LOG(ProcessRevert({.flags = SW_CLIENT_CTRLV}));
                pasted = true;
            }
        } else if (data.length() > 65536) {
            LOG_ANY(L"TOO MANY TO REVERT. SKIP");
        } else if (m_lastRevertRequest == hk_toUpperSelected || m_lastRevertRequest == hk_InvertCaseSelected) {
            if (m_lastRevertRequest == hk_toUpperSelected)
                toUpper(data);
            else
                InvertCase(data);

            TextFixed();
            RequestWaitClip(CLRMY_hk_INSERT);
            m_clipWorker.setString(data);

            IFS_LOG(ProcessRevert({.flags = SW_CLIENT_CTRLV}));
            pasted = true;
        }
    }

    // Старое содержимое буфера - на место. После Ctrl+V - не сразу: программа читает буфер, когда
    // обработает нажатие, и слишком раннее восстановление вставило бы старое содержимое.
    const uint64_t clipGen = m_clipGen;
    auto restore = [this, clipGen] {
        if (clipGen != m_clipGen) return; // за 250 мс уже началась новая конвертация - не перетирать буфер старым restore
        if (m_clipWorker.HasBackup()) {
            RequestWaitClip(CLRMY_hk_RESTORE);  // делаем это только чтобы не вызывалась очистка формата
            m_clipWorker.Restore();
        }
        // С буфером закончили. Сигнал "буфер занят" держим ещё 300 мс: FluentClipper читает буфер через
        // 80 мс после последнего изменения, и восстановленное содержимое тоже не должно попасть в историю.
        Worker()->PostMsg([this, busy = m_clipWorker.busy.Current()](auto) { m_clipWorker.busy.Reset(busy); }, 300);
    };
    if (pasted) {
        Worker()->PostMsg([restore](auto) { restore(); }, 250);
    } else {
        restore();
    }

    RETURN_SUCCESS;
}

void WorkerImplement::CliboardChanged() {
    LOG_ANY(L"ClipboardChangedInt");

    // Выключен - не выход (ревью 11.10.2026 предлагало): запрос к буферу сделан сочетанием, пока FluentSwitcher был
    // включён, и его надо довести - иначе в буфере останется выделенный текст, а прежнее содержимое не вернётся
    // (Restore - в GetClipStringCallback).
    if (!g_enabled.IsEnabled()) {
        LOG_ANY(L"disabled meanwhile: the request to the clipboard is finished anyway");
    }

    auto dwTime = GetTickCount64() - m_dwLastCtrlCReqvest;
    bool isRecent = dwTime <= 500;

    EClipRequest request = m_clipRequest;
    m_clipRequest = CLRMY_NONE;

    if (request != CLRMY_NONE) {
        if (!isRecent) {
            LOG_WARN(L"Request not recent");
            // Ctrl+C опоздал (> 500 мс), но бэкап ещё цел: вернуть старый буфер пользователя, чтобы выделение его не затёрло.
            if (request == CLRMY_GET_FROM_CLIP && m_clipWorker.HasBackup()) {
                RequestWaitClip(CLRMY_hk_RESTORE);
                m_clipWorker.Restore();
                Worker()->PostMsg([this, busy = m_clipWorker.busy.Current()](auto) { m_clipWorker.busy.Reset(busy); }, 300);
            }
        } else {
            if (request == CLRMY_GET_FROM_CLIP) {
                Worker()->PostMsg([](WorkerImplement* w) { w->GetClipStringCallback(); }, 20);
                return;
            }

            if (request == CLRMY_hk_COPY) {
                return;
            }

            return;
        }
    }

    // --- This is user request ----
    // "Убирать оформление при каждом копировании" (fClipboardClearFormat) FluentSwitcher не делает: это дело
    // менеджера буфера, а FluentClipper как раз хранит оформление.

    LOG_ANY(L"ClipboardChangedInt complete");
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

namespace {
void ProcessSnippet(const string& s) {
    if (s.empty())
        return;
    auto parts = ParseSnippet(s);
    InputSender is;
    for (const auto& it : parts) {
        // VK_CODE
        if (it.inBrackets) {
            for (const auto& hk_string : StrUtils::Split(it.text, ',')) {
                auto hk = CHotKey::FromString(hk_string);
                is.AddPressVk(hk);
            }
            continue;
        }

        // UNICODE
        auto str = StrUtils::Convert(it.text);
        for (auto c : str) {
            is.AddUnicodePress(c);
        }
    }
    is.Send();
}
}  // namespace

TStatus WorkerImplement::RunProcess(HotKeyType hk, bool after_wait) {
    GETCONF;

    int i = hk;
    ResetFlag(i, hk_RunProgram_flag);
    if (i >= cfg->run_programs.size()) {
        return SW_ERR_UNKNOWN;
    }
    const auto& it = cfg->run_programs[i];

    if (!it.enabled) {
        RETURN_SUCCESS;
    }

    if (it.delay > 0 && !after_wait) {
        Worker()->PostMsg([hk](auto p) { p->RunProcess(hk, true); }, it.delay);
        RETURN_SUCCESS;
    }

    if (it.type == CommandType::Snippet) {
        ProcessSnippet(it.cmd);
        RETURN_SUCCESS;
    }

    auto wpath = StrUtils::Convert(it.cmd);
    auto wargs = StrUtils::Convert(it.args);

    PathUtils::NormalizeDelims(wpath);

    LOG_ANY(L"run program {} {}", wpath.c_str(), wargs.c_str());

    procstart::CreateProcessParm parm;
    parm.sExe = wpath.c_str();
    parm.sCmd = wargs.c_str();

    // Всегда с правами пользователя: движок от администратора запускает через Проводник (procstart, SW_ADMIN_OFF), не
    // передавая свои права. Иначе любая программа пользователя вписала бы команду в FluentSwitcher.json и через
    // SimpleSwitcher.RunCommand получила бы запуск от администратора без вопроса Windows (ревью 11.10.2026). Нет
    // Проводника - команда не выполняется, от администратора её не запускаем. Поле elevated окно не показывает.
    parm.admin = TSWAdmin::SW_ADMIN_OFF;

    parm.mode = procstart::SW_CREATEPROC_SHELLEXE;
    CAutoHandle hProc;
    IFS_RET(procstart::SwCreateProcess(parm, hProc));

    RETURN_SUCCESS;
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
    const bool singleSwitch = hk == hk_CycleSwitchLayout && key.OnlyMods() && key.GetKeyup();
    if (!IsNeedSavedWords(hk) && hk != hk_EmulateCapsLock && !singleSwitch) {
        ClearAllWords();
    }

    m_lastRevertRequest = hk;

    LOG_ANY("Hotkey start {}({})", LogPlain(HotKeyTypeName(hk)), (int)hk);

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

    auto process = [this, hk, cfg, &key]() -> TStatus {
        // CHANGE LAYOUT WITHOUT REVERT

        IFS_RET(AnalizeTopWnd());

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
            // Нужная раскладка уже стоит (её только что переключил одиночный Shift): второй раз не переключаем.
            LOG_ANY(L"layout {} is already there, no switch", (void*)want);
            target = want;
            topWndInfo2.lay = want;
        }
        else {
            // Сразу нужную, а не "следующую": если прошлое переключение ещё не дошло, два "следующих" вернули бы назад.
            SetNewLay(want ? want : ctxRevert.lay);
            if (TestFlag(ctxRevert.flags, SW_CLIENT_NO_WAIT_LANG) && want != 0) {
                target = want;
                topWndInfo2.lay = want;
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

HKL WorkerImplement::getNextLang() {
    HKL result = (HKL)HKL_NEXT;

    GETCONF;

    // если все enabled - то обычная циклическая смена
    if (cfg->layouts_info.AllLayoutEnabled()) {
        return result;
    }

    auto lay = CurLay();
    if (lay == 0) {
        LOG_WARN(L"___ NOT FOUND CUR LAY");
        return result;
    }

    lay = cfg->layouts_info.NextEnabledLayout(lay);
    if (lay == 0) {
        LOG_WARN(L"___ NOT FOUND NEXT LAY");
    }

    return lay;
};

bool WorkerImplement::SwitchLangByEmulate(HKL lay) {
    GETCONF;

    CHotKey altshift = cfg->win_hotkey_cycle_lang;
    bool switch_until = false;

    if ((size_t)lay != HKL_NEXT) {
        auto info = cfg->layouts_info.GetLayoutInfo(lay);
        if (info != nullptr && !info->win_hotkey.IsEmpty()) {
            altshift = info->win_hotkey;
        } else {
            if (topWndInfo2.lay == lay) {  // на верх пока не выносим проверку, так как нет 100% гарантии в корректности
                                           // определения тек. раскладки, пока тестим.
                return true;
            }
            if (cfg->layouts_info.info.size() != 2)
                switch_until = true;
        }
    }

    if (altshift.IsEmpty()) {
        LOG_WARN(L"hot key not setup. skip switch");
        return false;
    }

    LOG_ANY("Emulate with {}", LogHotKey(altshift));

    const HKL before = GetKeyboardLayout(topWndInfo2.threadid_default);
    InputSender::SendHotKey(altshift);

    // Сменилась ли: Windows переключает не всяким сочетанием (правый Ctrl - нет), тогда SetNewLay ставит обычным способом.
    // Ждём с запасом: сочетание, дошедшее до медленного приложения уже после того способа, увело бы раскладку дальше.
    const ULONGLONG noSwitchMs = 150;
    if (!switch_until) {
        return before == 0 || (size_t)lay == HKL_NEXT || WaitOtherLay(before, 0, noSwitchMs) != 0;
    }
    auto cur = topWndInfo2.lay;
    for (int i = 0; i < std::ssize(cfg->layouts_info.info) - 1; i++) {
        if (i > 0)
            InputSender::SendHotKey(altshift);
        auto next = WaitOtherLay(cur, 0, i == 0 ? noSwitchMs : 40);
        if (next == 0) {
            LOG_WARN(L"cant't wait in emulate");
            return i > 0;  // сочетание переключает, это приложение медлит
        }
        if (next == lay) {
            LOG_ANY("ok. found lay");
            return true;
        }
        LOG_ANY("skip lay={}", (void*)next);
        cur = next;
    }
    LOG_WARN("not found needed lay!");
    return false;
}

TStatus WorkerImplement::AnalizeTopWnd() {
    CheckCurLay();

    IFS_LOG(Utils::GetProcLowerNameByPid(topWndInfo2.pid_top, m_sTopProcPath, m_sTopProcName));

    LOG_ANY(L"AnalizeTopWnd pid_top={}, pid_default={}, lay={:x} prg={}", topWndInfo2.pid_top, topWndInfo2.pid_default,
            (ULONGLONG)topWndInfo2.lay, LogPlain(m_sTopProcName));

    RETURN_SUCCESS;
}

TStatus WorkerImplement::FixCtrlAlt(CHotKey key) {
    IFS_RET(AnalizeTopWnd());

    GETCONF;

    auto lay = cfg->fixRAlt_lay_;
    auto curLay = CurLay();

    HKL temp = 0;
    bool just_send = false;

    if (cfg->layouts_info.GetLayoutInfo(lay) == nullptr) {
        auto str = std::format(L"{:x}", (size_t)lay);
        // const TChar* s = L"00000409";
        LOG_ANY(L"load temp layout {}", LogPlain(str));
        temp = LoadKeyboardLayout(str.c_str(), KLF_ACTIVATE);
        IFW_LOG(temp != NULL);

        if (temp == 0) {
            // не получится...
            just_send = true;
        } else {
            Utils::SetLayPost(topWndInfo2.hwnd_default, temp);
        }

    } else {
        SetNewLay(lay);
    }

    WaitOtherLay(curLay);

    // отправляем
    InputSender::SendHotKey(key);

    if (!just_send) {
        // переключаемся обратно.
        Sleep(200);
        SetNewLay(curLay);
    }

    if (temp != 0) {
        LOG_ANY(L"unload temp layout");
        IFW_LOG(UnloadKeyboardLayout(temp));
    }

    RETURN_SUCCESS;
}
