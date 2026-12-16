// FluentSwitcher's settings window: FluentSwitcher.exe --settings, a process of its own next to the engine
// (the same exe). It edits FluentSwitcher.json and tells the running engine to read it again (engine.h).
//
//   FluentSwitcher.exe --settings              the settings of the engine in this folder
//   --config=<FluentSwitcher.json>             another copy's settings (the engine looked for is in that folder)
//   --engine-pid=<pid>                         that engine process exactly (tests)
//   --section=<n>                              open on that section (0 = the first); without it - on the one it
//                                              was closed on
//   --replace-pid=<pid>                        the window restarting itself (a new language or theme): that process's
//                                              window stays until this one is on the screen, then this one closes it
//
// One window at a time: a second start brings the first one forward.
#include "pages.h"

#include <wx/app.h>
#include <wx/cmdline.h>
#include <wx/filename.h>
#include <wx/settings.h>
#include <wx/stdpaths.h>

#include <dwmapi.h>

#include "../../src/FinalPath.h"

namespace
{
// The settings window of the same exe that is open already, if any.
HWND OpenWindow()
{
    struct Search
    {
        std::wstring exe;
        HWND found = nullptr;
    } search{ FinalPath::Resolve(wxStandardPaths::Get().GetExecutablePath().ToStdWstring()) };
    EnumWindows([](HWND window, LPARAM param) -> BOOL {
        Search* s = reinterpret_cast<Search*>(param);
        wchar_t title[64] = {};
        GetWindowTextW(window, title, 64);
        if (wcscmp(title, L"FluentSwitcher") != 0 || !IsWindowVisible(window))
            return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process)
            return TRUE;
        wchar_t path[MAX_PATH * 2] = {};
        DWORD size = MAX_PATH * 2;
        const bool same = QueryFullProcessImageNameW(process, 0, path, &size) && FinalPath::Same(std::wstring(path, size), s->exe);
        CloseHandle(process);
        if (same && pid != GetCurrentProcessId())
        {
            s->found = window;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

// Closes the windows of process `pid` (the settings window this one replaces) - if it is still this program: after
// "Сохранить" the old one is gone at once, and its number may already belong to another (review 11.10.2026).
void CloseWindowsOf(unsigned long pid)
{
    auto pathOf = [](HANDLE process) {
        wchar_t path[MAX_PATH * 2] = {};
        DWORD size = MAX_PATH * 2;
        return process && QueryFullProcessImageNameW(process, 0, path, &size) ? std::wstring(path, size) : std::wstring();
    };
    HANDLE other = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    const std::wstring otherPath = pathOf(other), ownPath = pathOf(GetCurrentProcess());
    if (other)
        CloseHandle(other);
    if (!FinalPath::Same(otherPath, ownPath))
        return;
    EnumWindows([](HWND window, LPARAM param) -> BOOL {
        DWORD owner = 0;
        GetWindowThreadProcessId(window, &owner);
        if (owner == (DWORD)param && IsWindowVisible(window))
            PostMessageW(window, WM_CLOSE, 0, 0);
        return TRUE;
    }, (LPARAM)pid);
}
}

class App : public wxApp
{
public:
    bool OnInit() override
    {
        wxString configPath, enginePid, section, replacePid;
        for (int i = 1; i < argc; i++)
        {
            wxString value;
            if (argv[i].StartsWith("--config=", &value))
                configPath = value;
            else if (argv[i].StartsWith("--engine-pid=", &value))
                enginePid = value;
            else if (argv[i].StartsWith("--section=", &value))
                section = value;
            else if (argv[i].StartsWith("--replace-pid=", &value))
                replacePid = value;
        }
        // The window restarting itself (a new language or theme): the old one is still on the screen and holds the
        // mutex - this one is built meanwhile and closes it when it is there itself.
        unsigned long previous = 0;
        replacePid.ToULong(&previous);
        if (configPath.empty())
        {
            m_instance = CreateMutexW(nullptr, FALSE, L"Local\\FluentSwitcher.Settings");
            if (GetLastError() == ERROR_ALREADY_EXISTS && !previous)
            {
                if (HWND open = OpenWindow())
                {
                    if (IsIconic(open))
                        ShowWindow(open, SW_RESTORE);
                    SetForegroundWindow(open);
                }
                return false;
            }
            // SimpleSwitcher.json until 7.0.6 test19: the engine renames it when it starts, and so do we
            // when the window comes first.
            const wxString folder = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath();
            configPath = folder + "\\FluentSwitcher.json";
            if (!wxFileName::FileExists(configPath) && wxFileName::FileExists(folder + "\\SimpleSwitcher.json"))
                MoveFileExW((folder + "\\SimpleSwitcher.json").wc_str(), configPath.wc_str(), MOVEFILE_WRITE_THROUGH);
        }
        unsigned long pid = 0;
        enginePid.ToULong(&pid);
        long first = -1; // the section it was closed on
        if (!section.empty())
            section.ToLong(&first);

        SetAppDisplayName("FluentSwitcher"); // the title of AskFluent

        Config config;
        wxString error;
        config.Load(configPath, &error);
        SetLanguage(LanguageFor(config.GetString("gui_lang", wxString())));

        // The theme (ui_theme): as Windows, or light or dark whatever Windows has. Dark mode also gives the
        // scroll bars and the frame; it must be on before the first window.
        const wxString theme = config.GetString("ui_theme", wxString());
        bool dark = false;
        if (theme == "Dark")
        {
            MSWEnableDarkMode(DarkMode_Always);
            dark = true;
        }
        else if (theme != "Light")
        {
            MSWEnableDarkMode(DarkMode_Auto);
            dark = wxSystemSettings::GetAppearance().IsDark();
        }
        g = MakeTheme(dark, "windows");
        SettingsFrame* frame = new SettingsFrame(config, wxFileName(configPath).GetPath(), pid, error, (int)first);
        // A new window is on the screen before it has painted anything, and for a moment it is a white
        // rectangle. Hidden from the screen (cloaked) until all of it has painted, it appears finished.
        HWND hwnd = (HWND)frame->GetHWND();
        BOOL cloak = TRUE;
        DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
        frame->Show();
        frame->Raise();
        SetForegroundWindow(hwnd); // the engine allowed it (AllowSetForegroundWindow) when it started us
        CallAfter([hwnd, previous] {
            RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
            BOOL uncloak = FALSE;
            DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &uncloak, sizeof(uncloak));
            if (previous)
            {
                SetForegroundWindow(hwnd); // over the old one, in its place
                CloseWindowsOf(previous);
            }
        });
        return true;
    }

    int OnExit() override
    {
        if (m_instance)
            CloseHandle(m_instance);
        return wxApp::OnExit();
    }

    // The focus ring shows only while the keyboard is in use, as in Windows 11.
    int FilterEvent(wxEvent& e) override
    {
        const wxEventType type = e.GetEventType();
        if (type == wxEVT_CHAR_HOOK)
        {
            const int key = static_cast<wxKeyEvent&>(e).GetKeyCode();
            if (key == WXK_TAB || key == WXK_UP || key == WXK_DOWN || key == WXK_LEFT || key == WXK_RIGHT)
                SetKeyboardCues(true);
        }
        else if (type == wxEVT_LEFT_DOWN || type == wxEVT_RIGHT_DOWN || type == wxEVT_MIDDLE_DOWN)
            SetKeyboardCues(false);
        return Event_Skip;
    }

private:
    HANDLE m_instance = nullptr;
};

// Inside FluentSwitcher.exe: its WinMain calls this for "--settings" (wxWidgets takes the command line itself).
wxIMPLEMENT_APP_NO_MAIN(App);

int RunSettingsWindow(HINSTANCE instance)
{
    return wxEntry(instance, nullptr, nullptr, SW_SHOWNORMAL);
}
