#pragma once

#include "WorkerImplement.h"
#include "AutoSwitch.h"
#include "FieldText.h"

#include <atlbase.h>
#include <UIAutomation.h>

namespace WorkerDetail {

inline constexpr wchar_t kUnfinished = L'…';
inline constexpr DWORD c_afterErase = 40;

inline void PostWord(UINT msg, const std::wstring& word) {
    auto* copy = new std::wstring(word);
    if (!PostGuiMessage(msg, 0, (LPARAM)copy)) delete copy;
}

// Поле пароля (обычное поле Windows с ES_PASSWORD): там ничего не исправляем.
inline bool IsPasswordFocus() {
    GUITHREADINFO gti{ sizeof(gti) };
    HWND fg = GetForegroundWindow();
    if (!fg || !GetGUIThreadInfo(GetWindowThreadProcessId(fg, nullptr), &gti) || !gti.hwndFocus) return false;
    wchar_t cls[64] = {};
    GetClassNameW(gti.hwndFocus, cls, 64);
    _wcslwr_s(cls);
    return wcsstr(cls, L"edit") && (GetWindowLongW(gti.hwndFocus, GWL_STYLE) & ES_PASSWORD);
}

inline IUIAutomation* Uia() {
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
inline UiaFocusCache& FocusCache() {
    static UiaFocusCache cache;
    return cache;
}
inline CComPtr<IUIAutomationElement> FocusedUiaElement() {
    IUIAutomation* uia = Uia();
    CComPtr<IUIAutomationElement> el;
    if (uia && SUCCEEDED(uia->GetFocusedElement(&el))) return el;
    return {};
}

// Поле пароля там, где оно не окно Edit (браузеры, программы на Electron, WinUI): UI Automation, IsPassword у
// элемента в фокусе. Спрашиваем, только когда уже решили переключать, - это поход в чужую программу.
inline bool IsPasswordUia() {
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
inline int StartedAfterBoundary(const std::wstring& typed) {
    CComPtr<IUIAutomationElement> el = FocusedUiaElement();
    std::wstring before;
    bool atStart = false;
    if (!el || !FieldText::BeforeCaret(el, (int)typed.size() + 8, before, atStart))
        return -2;
    return AutoSwitch::StartedAfterBoundary(before, typed, atStart);
}

// Консоль (командная строка, Windows Terminal, ConEmu, mintty): там команды и пути, а не слова.
inline bool IsConsole() { return KeyHold::IsConsoleWindow(GetForegroundWindow()); }

// В поле в фокусе сейчас выделен текст (подставленное продолжение в адресной строке браузера: "ЦУФЕР[ук]", "GJUJL[f]"):
// первое нажатие Backspace сотрёт его, и чтобы стереть само набранное слово, нужен ещё один Backspace. В консоли
// встроенного автодополнения выделением нет, не спрашиваем UIA (GitHub #4).
inline std::optional<bool> HasSelectionUia(const std::wstring& typed, bool checkAllRanges = false) {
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
inline std::wstring ForegroundProgram() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    std::wstring path, name;
    if (!pid || Utils::GetProcLowerNameByPid(pid, path, name) != SW_ERR_SUCCESS) return L"?";
    return name;
}

// Консоль, где не переключаем: не из списка autoswitch_console (ConsolePrograms.h).
inline bool ConsoleBlocked() {
    const HWND fg = GetForegroundWindow();
    return KeyHold::IsConsoleWindow(fg) && !ConsolePrograms::Allowed(fg, conf_get_unsafe()->autoswitch_console);
}

// Редактор кода впереди: там i - переменная (for i in, int i = 0), а не местоимение (fix_lone_i), а ILogger, QString -
// имена (ДВе ЗАглавные). И программа из "Без автопереключения" (autoswitch_off): туда кладут редакторы, которых нет в
// этом списке (kate, gvim, geany).
inline bool IsCodeEditor() {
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

} // namespace WorkerDetail
