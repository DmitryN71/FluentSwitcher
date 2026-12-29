#include "pages_internal.h"
#include <shlobj.h>
#include <tlhelp32.h>
#include <wbemidl.h>
#pragma comment(lib, "wbemuuid.lib")
#include <mapi.h>

wxString WindowsVersion()
{
    auto read = [](const wchar_t* name) {
        wchar_t value[128] = {};
        DWORD size = sizeof(value);
        return RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", name, RRF_RT_REG_SZ,
                            nullptr, value, &size) == ERROR_SUCCESS
            ? wxString(value)
            : wxString();
    };
    wxString product = read(L"ProductName");
    const wxString display = read(L"DisplayVersion"), build = read(L"CurrentBuild");
    long number = 0;
    if (build.ToLong(&number) && number >= 22000)
        product.Replace("Windows 10", "Windows 11"); // Windows 11 still calls itself 10 there
    return wxString::Format("%s %s (%s)", product, display, build);
}

// The layouts of Windows: "en-US, ru-RU" (a variant of a language - with its number: "ru-RU (0419-f0a5)" is not usual).
wxString LayoutList()
{
    HKL list[32];
    const int n = GetKeyboardLayoutList(32, list);
    wxString names;
    for (int i = 0; i < n; i++)
    {
        const UINT_PTR value = (UINT_PTR)list[i];
        wchar_t locale[LOCALE_NAME_MAX_LENGTH] = {};
        wxString name = LCIDToLocaleName(MAKELCID(LOWORD(value), SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0)
            ? wxString(locale)
            : wxString::Format("%04x", (unsigned)LOWORD(value));
        if (HIWORD(value) != LOWORD(value))
            name += wxString::Format(" (%04x-%04x)", (unsigned)LOWORD(value), (unsigned)HIWORD(value));
        names += (names.empty() ? "" : ", ") + name;
    }
    return names;
}

// The report: the version, Windows, the layouts, the switches; how many lines of each kind the journal has; and its
// errors - "switched back" (switched by mistake) and "by hand" (missed), at most the last 200. errors - how many there
// are; -1 - no journal.
// UTF-8 with broken bytes (a line cut off by a power loss, a file saved again in another encoding): the broken ones as
// replacement characters - wxConvUTF8 gave nothing for the whole file, and the report said there were no errors.
wxString FromUtf8Lenient(const std::string& bytes)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
    std::wstring text(n, L'\0');
    if (n > 0)
        MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)bytes.size(), text.data(), n);
    return wxString(text);
}

wxString JournalReport(const wxString& folder, const Config& config, int* errors)
{
    // The journal in Russian or Ukrainian ("вручну" begins "вручную" too).
    const wxString back = wxString::FromUTF8("вернули"), backUk = wxString::FromUTF8("повернули"),
                   hand = wxString::FromUTF8("вручну");
    wxArrayString found;
    wxString first, last;
    int switched = 0, backs = 0, hands = 0;
    bool any = false;
    wxString journalDir = folder + "\\log";
    if (!wxFileExists(journalDir + "\\autoswitch.log") && !wxFileExists(journalDir + "\\autoswitch.old.log"))
    {
        wxString local;
        if (wxGetEnv("LOCALAPPDATA", &local) && !local.empty())
        {
            const wxString fb = local + "\\FluentSwitcher\\log";
            if (wxFileExists(fb + "\\autoswitch.log") || wxFileExists(fb + "\\autoswitch.old.log"))
                journalDir = fb;
        }
    }
    for (const char* name : { "autoswitch.old.log", "autoswitch.log" })
    {
        const wxString path = journalDir + "\\" + name;
        if (!wxFileExists(path)) // the old one is there only after the journal grew over a megabyte
            continue;
        wxLogNull quiet; // a file being written by the engine: no message boxes of wxWidgets
        wxFFile file(path, "rb");
        if (!file.IsOpened())
            continue;
        std::string bytes((size_t)std::max<wxFileOffset>(file.Length(), 0), '\0');
        bytes.resize(file.Read(bytes.data(), bytes.size()));
        const wxString content = FromUtf8Lenient(bytes);
        any = true;
        // "06.10.2026 18:56:14  by hand    еру → the  (claude.exe)  [a short word alone]": the kind from the 22nd character.
        for (wxString line : wxSplit(content, '\n', '\0'))
        {
            line.Trim();
            if (line.length() < 22)
                continue;
            const wxString kind = line.Mid(21);
            const bool isBack = kind.StartsWith("switched back") || kind.StartsWith(back) || kind.StartsWith(backUk);
            const bool isHand = kind.StartsWith("by hand") || kind.StartsWith(hand);
            (isBack ? backs : isHand ? hands : switched)++;
            if (first.empty())
                first = line.Left(10);
            last = line.Left(10);
            if (isBack || isHand)
            {
                line.Replace(wxString::FromUTF8("→"), "->"); // the forum is in windows-1251, it has no arrow
                found.Add(line);
            }
        }
    }
    *errors = any ? (int)found.size() : -1;
    const size_t kMax = 200;
    const size_t skip = found.size() > kMax ? found.size() - kMax : 0;
    auto onOff = [&config](const char* key, bool def) { return config.GetBool(key, def) ? T("вкл.") : T("выкл."); };
    wxString text = wxString::Format("FluentSwitcher %s, %s\n", kVersion, WindowsVersion());
    text += T("Раскладки: ") + LayoutList() + "\n";
    text += wxString::Format(T("Автопереключение: %s, не ждать конца слова: %s, ДВе ЗАглавные: %s"),
                             onOff("autoswitch", false), onOff("autoswitch_early", true), onOff("two_caps", false)) + "\n";
    text += wxString::Format(T("Журнал с %s по %s: само – %d, вернули – %d, вручную – %d"), first, last, switched, backs,
                             hands) + "\n";
    if (skip)
        text += wxString::Format(T("Последние %zu ошибок из %zu"), kMax, found.size()) + "\n";
    text += "\n";
    for (size_t i = skip; i < found.size(); i++)
        text += found[i] + "\n";
    return text;
}

// ----- The report to the developer (1.5.2; Dmitry, 11.10.2026: a debug log people can turn on "не опасаясь, что пароли и
// т.д. в логе будут", sent by mail) -----
// The engine records what it does with no typed text (its safe log, Logger.h: log\FluentSwitcher-report.log); the window
// adds what is needed around it, saves it as a text file on the desktop, shows it in Explorer and opens a new letter to
// the developer. The user may read the file first and attaches it; nothing is sent by itself.

// "+fluentswitcher": the same mailbox, Gmail sorts the reports by it.
// kReportMail is defined in pages_internal.h.

// The report to the developer is in English whatever the window's language: a mail app may save the attached file
// again in its own code page, and Cyrillic came as "????" (Maz's reports, 11.10 and 14.10.2026; Dmitry: "Да, давай").

// Windows' own hotkeys for switching (HKCU\Keyboard Layout\Toggle): between languages and between the layouts of one.
wxString WindowsSwitchHotkeys()
{
    auto read = [](const wchar_t* name) -> wxString {
        wchar_t value[16] = {};
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Keyboard Layout\\Toggle", name, RRF_RT_REG_SZ, nullptr, value, &size) !=
            ERROR_SUCCESS)
            return wxString("default");
        const wxString v(value);
        return v == "1" ? wxString("Alt + Shift") : v == "2" ? wxString("Ctrl + Shift") : v == "3" ? wxString("none")
             : v == "4" ? wxString("`") : v;
    };
    return wxString::Format("language %s, layout %s", read(L"Language Hotkey"), read(L"Layout Hotkey"));
}

// Running programs whose names contain one of `known` (lower case), by name; none - "none".
wxString RunningPrograms(std::initializer_list<const char*> known)
{
    wxArrayString found;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return wxString();
    PROCESSENTRY32W entry = { sizeof(entry) };
    for (BOOL ok = Process32FirstW(snap, &entry); ok; ok = Process32NextW(snap, &entry))
    {
        const wxString name = wxString(entry.szExeFile).Lower();
        for (const char* k : known)
            if (name.Contains(k) && found.Index(name) == wxNOT_FOUND)
            {
                found.Add(name);
                break;
            }
    }
    CloseHandle(snap);
    wxString list;
    for (const wxString& name : found)
        list += (list.empty() ? "" : ", ") + name;
    return list.empty() ? wxString("none") : list;
}

// Running programs that also take the keyboard (switchers, remappers, keyboard and mouse software): one of them may
// catch the keys first (forum, 10.10.2026: hotkeys did not work after Caramba).
wxString KeyboardPrograms()
{
    return RunningPrograms({ "caramba", "punto", "ps64ldr", "autohotkey", "everylang", "orfo", "keyboardninja",
                             "arumswitcher", "simpleswitcher", "langbar", "keyran", "sharpkeys", "keytweak",
                             "powertoys.keyboardmanager", "logioptions", "logi_", "lghub", "setpoint", "icue", "razer",
                             "steelseries", "x-mouse", "mahou" });
}

// Installed third-party antivirus products via Windows Security Center (WMI ROOT\SecurityCenter2), queried only when
// building the report: avoids embedding a static list of AV process names inside a binary with a keyboard hook.
wxString AntivirusPrograms()
{
    wxArrayString found;
    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool needUninit = SUCCEEDED(hrInit);
    if (SUCCEEDED(hrInit) || hrInit == RPC_E_CHANGED_MODE)
    {
        IWbemLocator* locator = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator,
                                       (void**)&locator)) &&
            locator)
        {
            IWbemServices* services = nullptr;
            BSTR ns = SysAllocString(L"ROOT\\SecurityCenter2");
            if (ns && SUCCEEDED(locator->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &services)) &&
                services)
            {
                CoSetProxyBlanket(services, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                                  RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
                BSTR lang = SysAllocString(L"WQL");
                BSTR query = SysAllocString(L"SELECT displayName FROM AntiVirusProduct");
                IEnumWbemClassObject* enumerator = nullptr;
                if (lang && query &&
                    SUCCEEDED(services->ExecQuery(lang, query, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                                  nullptr, &enumerator)) &&
                    enumerator)
                {
                    IWbemClassObject* obj = nullptr;
                    ULONG returned = 0;
                    while (enumerator->Next(2000, 1, &obj, &returned) == S_OK && returned == 1)
                    {
                        VARIANT v{};
                        if (SUCCEEDED(obj->Get(L"displayName", 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR && v.bstrVal)
                        {
                            const wxString name(v.bstrVal);
                            const wxString lower = name.Lower();
                            if (!name.empty() && !lower.Contains("windows defender") && !lower.Contains("microsoft defender") &&
                                found.Index(name) == wxNOT_FOUND)
                                found.Add(name);
                        }
                        VariantClear(&v);
                        obj->Release();
                    }
                    enumerator->Release();
                }
                if (lang) SysFreeString(lang);
                if (query) SysFreeString(query);
                services->Release();
            }
            if (ns) SysFreeString(ns);
            locator->Release();
        }
    }
    if (needUninit)
        CoUninitialize();
    wxString list;
    for (const wxString& name : found)
        list += (list.empty() ? "" : ", ") + name;
    return list.empty() ? wxString("none") : list;
}

// The settings without what is personal: the learned words and the lists of words, the commands' programs and texts,
// the place of the window; the user's folder in paths as %USERPROFILE%.
wxString SettingsForReport(const wxString& path)
{
    Config config;
    wxString error;
    if (!config.Load(path, &error))
        return "not read: " + error;
    nlohmann::json json = std::as_const(config).Json();
    for (const char* key : { "autoswitch_exceptions", "autoswitch_force", "autoswitch_fix", "autoswitch_undo",
                             "two_caps_exceptions", "two_caps_undo", "learned", "settings_window" })
        json.erase(key);
    if (json.contains("run_programs") && json["run_programs"].is_array())
        for (auto& command : json["run_programs"])
            if (command.is_object())
                for (const char* key : { "cmd", "args" })
                    if (command.contains(key))
                        command[key] = "...";
    wchar_t profile[MAX_PATH] = {};
    std::wstring home = GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH) ? std::wstring(profile) : std::wstring();
    CharLowerBuffW(home.data(), (DWORD)home.size());
    std::function<void(nlohmann::json&)> hide = [&](nlohmann::json& j) {
        if (j.is_string() && !home.empty())
        {
            std::wstring s = wxString::FromUTF8(j.get<std::string>()).ToStdWstring(), lower = s;
            CharLowerBuffW(lower.data(), (DWORD)lower.size());
            for (size_t at = lower.find(home); at != std::wstring::npos; at = lower.find(home))
            {
                s.replace(at, home.size(), L"%USERPROFILE%");
                lower.replace(at, home.size(), L"%userprofile%");
            }
            j = std::string(wxString(s).utf8_str());
        }
        else if (j.is_array() || j.is_object())
            for (auto& item : j)
                hide(item);
    };
    hide(json);
    // Letters of other alphabets as \u codes: a mail app may resave the attachment in its code page (Maz's report came in
    // Western, Cyrillic as "?") - the settings stay readable.
    return wxString::FromUTF8(json.dump(1, ' ', true));
}

// The engine's log folders: next to the exe, and %LOCALAPPDATA%\FluentSwitcher\log when that one is closed for writing
// (Logger.h, FallbackFolder; bdvrt's portable copy, 07.11.2026). The one next to the exe first.
std::vector<wxString> LogFolders(const wxString& folder)
{
    std::vector<wxString> folders{ folder + "\\log" };
    wxString local;
    if (wxGetEnv("LOCALAPPDATA", &local) && !local.empty())
        folders.push_back(local + "\\FluentSwitcher\\log");
    return folders;
}

// The recording for the report: the newest not empty FluentSwitcher-report.log of the log folders; empty - none.
wxString ReportFile(const wxString& folder)
{
    wxLogNull quiet;
    wxString best;
    wxDateTime bestTime;
    for (const wxString& dir : LogFolders(folder))
    {
        const wxFileName file(dir, "FluentSwitcher-report.log");
        if (!file.FileExists() || file.GetSize() == 0)
            continue;
        const wxDateTime time = file.GetModificationTime();
        if (best.empty() || (time.IsValid() && bestTime.IsValid() && time > bestTime))
        {
            best = file.GetFullPath();
            bestTime = time;
        }
    }
    return best;
}

// The report: what, where, the settings and the engine's recording (only its end if it is huge).
wxString DeveloperReport(const wxString& folder, const wxString& configPath)
{
    wxString log;
    const wxString path = ReportFile(folder);
    if (!path.empty())
    {
        wxLogNull quiet;
        wxFFile file(path, "rb");
        if (file.IsOpened())
        {
            std::string bytes((size_t)std::max<wxFileOffset>(file.Length(), 0), '\0');
            bytes.resize(file.Read(bytes.data(), bytes.size()));
            const size_t kMax = 8 * 1024 * 1024;
            if (bytes.size() > kMax)
            {
                bytes.erase(0, bytes.size() - kMax);
                bytes.erase(0, bytes.find('\n') + 1); // from a whole line
            }
            if (bytes.starts_with("\xEF\xBB\xBF"))
                bytes.erase(0, 3);
            log = FromUtf8Lenient(bytes);
        }
    }
    if (log.Strip(wxString::both).empty())
        return wxString();
    wxString text = wxString::Format("Send this file to %s", kReportMail) + "\n\n";
    text += wxString::Format("FluentSwitcher %s - report to the developer, %s, window language %s\n", kVersion,
                             wxDateTime::Now().Format("%d.%m.%Y %H:%M"),
                             CurrentLanguage() == Language::Russian ? "Russian" : IsEnglish() ? "English" : "Ukrainian");
    text += "Windows: " + WindowsVersion() + ", account: " + (CanElevateSelf() ? "administrator" : "standard") + "\n";
    text += "Layouts: " + LayoutList() + "\n";
    text += "Windows hotkeys to switch: " + WindowsSwitchHotkeys() + "\n";
    text += "Other programs that work with the keyboard: " + KeyboardPrograms() + "\n";
    text += "Antivirus programs besides Windows' own: " + AntivirusPrograms() + "\n";
    text += "\n--- Settings (without the word lists and the commands' texts) ---\n" + SettingsForReport(configPath) + "\n";
    text += "\n--- Recording (no typed text: the number of letters instead) ---\n" + log;
    return text;
}

// The report as a file on the desktop. Its path; empty - not saved.
wxString SaveOnDesktop(const wxString& text)
{
    PWSTR desktop = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktop)))
        return wxString();
    const wxString path = wxString(desktop) + "\\" + wxDateTime::Now().Format("FluentSwitcher-report-%Y-%m-%d-%H%M.txt");
    CoTaskMemFree(desktop);
    wxLogNull quiet;
    wxFFile file(path, "wb");
    if (!file.IsOpened())
        return wxString();
    const wxScopedCharBuffer utf8 = text.utf8_str();
    file.Write("\xEF\xBB\xBF", 3); // UTF-8 for Notepad and mail
    file.Write(utf8.data(), utf8.length());
    return path;
}

// The mail app takes a letter with a file (Simple MAPI: Outlook, Thunderbird, eM Client - the one Windows has as the
// mail program, HKCU\Software\Clients\Mail, else HKLM). Not Mail of Windows ("PackagedMail": no Simple MAPI, Windows
// would tell an error). Not from a window run as administrator: the mail app would start so too.
bool MailAppTakesFiles()
{
    if (OpenAsUserDetails::IsElevated())
        return false;
    auto client = [](HKEY root) {
        wchar_t name[128] = {};
        DWORD size = sizeof(name);
        return RegGetValueW(root, L"Software\\Clients\\Mail", nullptr, RRF_RT_REG_SZ, nullptr, name, &size) ==
                       ERROR_SUCCESS
                   ? std::wstring(name)
                   : std::wstring();
    };
    std::wstring name = client(HKEY_CURRENT_USER);
    if (name.empty())
        name = client(HKEY_LOCAL_MACHINE);
    return !name.empty() && _wcsicmp(name.c_str(), L"PackagedMail") != 0;
}

// A new letter to the developer: the subject, what to tell, the report attached (Dmitry, 11.10.2026: "файл
// автоматически не вставляется" - mailto cannot attach). Through Simple MAPI, in a thread of its own (the mail app may
// hold it until the letter is sent or closed); the app does not take it - mailto, to attach the file by hand. The file
// is shown in Explorer either way (forum, 11.10.2026: a mail app said nothing, the letter had gone to spam - the report
// was there to send again). True - the letter goes with the file (as far as the mail app can).
bool OpenLetter(const wxString& path)
{
    const wxString name = wxFileName(path).GetFullName();
    const std::wstring subject = wxString::Format(T("FluentSwitcher %s – отчёт"), kVersion).ToStdWstring();
    const std::wstring ask = (T("Что делали:") + "\r\n\r\n" + T("Что ожидали:") + "\r\n\r\n" + T("Что получилось:") +
                              "\r\n\r\n").ToStdWstring();
    const std::wstring attachByHand =
        ask + wxString::Format(T("Отчёт – файл %s на рабочем столе, приложите его к письму."), name).ToStdWstring() + L"\r\n";
    const bool mapi = MailAppTakesFiles();
    std::thread([subject, ask, attachByHand, mapi, file = path.ToStdWstring(), fileName = name.ToStdWstring()] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (PIDLIST_ABSOLUTE item = ILCreateFromPathW(file.c_str()))
        {
            SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
            ILFree(item);
        }
        if (mapi)
        {
            ULONG result = MAPI_E_FAILURE;
            if (HMODULE lib = LoadLibraryW(L"mapi32.dll"))
            {
                if (auto send = (LPMAPISENDMAILW)GetProcAddress(lib, "MAPISendMailW"))
                {
                    const std::wstring address = std::wstring(L"SMTP:") + kReportMail;
                    MapiRecipDescW to{};
                    to.ulRecipClass = MAPI_TO;
                    to.lpszName = (PWSTR)kReportMail;
                    to.lpszAddress = (PWSTR)address.c_str();
                    MapiFileDescW attached{};
                    attached.nPosition = (ULONG)-1;
                    attached.lpszPathName = (PWSTR)file.c_str();
                    attached.lpszFileName = (PWSTR)fileName.c_str();
                    MapiMessageW letter{};
                    letter.lpszSubject = (PWSTR)subject.c_str();
                    letter.lpszNoteText = (PWSTR)ask.c_str();
                    letter.nRecipCount = 1;
                    letter.lpRecips = &to;
                    letter.nFileCount = 1;
                    letter.lpFiles = &attached;
                    // Not waiting for the letter where the app can; the others - as they can.
                    result = send(0, 0, &letter, MAPI_LOGON_UI | MAPI_DIALOG_MODELESS, 0);
                    if (result == MAPI_E_NOT_SUPPORTED)
                        result = send(0, 0, &letter, MAPI_LOGON_UI | MAPI_DIALOG, 0);
                }
                FreeLibrary(lib);
            }
            if (result == SUCCESS_SUCCESS || result == MAPI_E_USER_ABORT)
            {
                CoUninitialize();
                return;
            }
        }
        auto encode = [](const std::wstring& s) {
            std::string utf8;
            if (!s.empty())
            {
                const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
                if (n > 0)
                {
                    utf8.resize(n);
                    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), utf8.data(), n, nullptr, nullptr);
                }
            }
            std::wstring out;
            for (unsigned char c : utf8)
                out += isalnum(c) || strchr("-_.~", c) ? std::wstring(1, (wchar_t)c) : std::format(L"%{:02X}", c);
            return out;
        };
        OpenAsUser(std::wstring(L"mailto:") + kReportMail + L"?subject=" + encode(subject) + L"&body=" +
                   encode(attachByHand));
        CoUninitialize();
    }).detach();
    return mapi;
}

// Windows switches the layout only with these (Settings - Time & language - Typing - Advanced keyboard settings - Input
// language hot keys; Win + Space always). The second way of switching presses the one set here, and a key Windows has no
// use for changed nothing (forum, 11.10.2026: the right Ctrl - the engine now switches the usual way then).
bool WindowsSwitches(const wxString& hotkey)
{
    if (hotkey.empty())
        return true;
    bool alt = false, ctrl = false, shift = false, win = false;
    wxString key;
    for (wxString part : wxSplit(hotkey, '+'))
    {
        part.Trim(true).Trim(false);
        if (part == "Alt" || part == "LAlt" || part == "RAlt")
            alt = true;
        else if (part == "Ctrl" || part == "LCtrl" || part == "RCtrl")
            ctrl = true;
        else if (part == "Shift" || part == "LShift" || part == "RShift")
            shift = true;
        else if (part == "Win" || part == "LWin" || part == "RWin")
            win = true;
        else if (key.empty())
            key = part;
        else
            return false;
    }
    if (key.empty())
        return shift && alt != ctrl && !win; // Alt + Shift, Ctrl + Shift
    if (key == "Space")
        return win && !alt && !ctrl;         // Win + Space, Win + Shift + Space
    return key == "OEM_3" && !alt && !ctrl && !shift && !win; // ` (Ё)
}

// The report in a window of its own: it can be edited; "Копировать" puts it into the clipboard as a spoiler for the
// forum ([more=...]), nothing goes anywhere by itself.
void ReportDialog(wxWindow* parent, const wxString& report)
{
    wxDialog dialog(parent, wxID_ANY, T("Отчёт для форума"), wxDefaultPosition, wxDefaultSize,
                    wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dialog.SetBackgroundColour(g.bg);
    ApplyDwm(&dialog, false, &g.bg);
    const int pad = dialog.FromDIP(20);
    wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
    wxStaticText* label = new wxStaticText(&dialog, wxID_ANY, wxString());
    label->SetFont(UiFont(10));
    label->SetForegroundColour(g.text);
    SetWrappedLabel(label,
                    T("Только ошибки из журнала: что вы вернули и что исправили вручную; в скобках – причина, она для "
                      "разработчика. Вычеркните то, что не хотите показывать. Приложение ничего не отправляет: «Копировать» "
                      "положит текст в буфер обмена – вставьте его в сообщение в теме FluentSwitcher на форуме"),
                    dialog.FromDIP(640));
    sizer->Add(label, 0, wxLEFT | wxRIGHT | wxTOP, pad);

    // The box of the text: drawn like the kit's text boxes, a multi-line text control inside (as EditWordList).
    wxPanel* box = new wxPanel(&dialog);
    box->SetBackgroundStyle(wxBG_STYLE_PAINT);
    box->SetMinSize(dialog.FromDIP(wxSize(640, 360)));
    wxTextCtrl* text = new wxTextCtrl(box, wxID_ANY, report, wxDefaultPosition, wxDefaultSize,
                                      wxTE_MULTILINE | wxBORDER_NONE);
    text->SetFont(UiFont(9));
    text->SetBackgroundColour(g.input);
    text->SetForegroundColour(g.text);
    text->Bind(wxEVT_SET_FOCUS, [box](wxFocusEvent& e) { box->Refresh(); e.Skip(); });
    text->Bind(wxEVT_KILL_FOCUS, [box](wxFocusEvent& e) { box->Refresh(); e.Skip(); });
    box->Bind(wxEVT_PAINT, [box, text](wxPaintEvent&) {
        wxAutoBufferedPaintDC dc(box);
        dc.SetBackground(wxBrush(g.bg));
        dc.Clear();
        FillInput(dc, wxRect(box->GetClientSize()), box->FromDIP(4), g.input, text->HasFocus() ? &g.accent : nullptr,
                  box->FromDIP(2));
    });
    box->Bind(wxEVT_SIZE, [box, text](wxSizeEvent& e) {
        const wxSize size = box->GetClientSize();
        text->SetSize(box->FromDIP(10), box->FromDIP(8), size.x - box->FromDIP(20), size.y - box->FromDIP(16));
        e.Skip();
    });
    sizer->Add(box, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, pad);

    wxBoxSizer* buttons = new wxBoxSizer(wxHORIZONTAL);
    // The topic of FluentSwitcher on ru-board, its last page (glp): the report goes into a post at the end.
    FluentButton* topic = new FluentButton(&dialog, wxID_ANY, T("Открыть тему на форуме"));
    topic->Bind(wxEVT_BUTTON, [](wxCommandEvent&) {
        OpenAsUser(L"https://forum.ru-board.com/topic.cgi?forum=5&topic=51833&glp");
    });
    buttons->Add(topic);
    buttons->AddStretchSpacer();
    FluentButton* copy = new FluentButton(&dialog, wxID_ANY, T("Скопировано"), true);
    copy->SetText(T("Копировать")); // as wide as the longer of the two
    buttons->Add(copy);
    buttons->Add(new FluentButton(&dialog, wxID_CANCEL, T("Готово")), 0, wxLEFT, dialog.FromDIP(8));
    sizer->Add(buttons, 0, wxEXPAND | wxALL, pad);
    copy->Bind(wxEVT_BUTTON, [copy, text](wxCommandEvent&) {
        wxString body = text->GetValue();
        body.Trim();
        const wxString post = wxString::Format("[more=%s %s]\n", T("Отчёт FluentSwitcher"), kVersion) + body + "\n[/more]";
        if (wxTheClipboard->Open())
        {
            wxTheClipboard->SetData(new wxTextDataObject(post));
            wxTheClipboard->Close();
            copy->SetText(T("Скопировано"));
        }
    });
    text->Bind(wxEVT_TEXT, [copy](wxCommandEvent&) { copy->SetText(T("Копировать")); });
    dialog.SetSizerAndFit(sizer);
    dialog.Bind(wxEVT_CHAR_HOOK, [&dialog](wxKeyEvent& e) {
        if (e.GetKeyCode() == WXK_ESCAPE)
            dialog.EndModal(wxID_CANCEL);
        else
            e.Skip();
    });
    dialog.CentreOnParent();
    text->SetFocus();
    text->SetInsertionPoint(0);
    dialog.ShowModal();
}

// "English (United States)", "Русский (Россия)": a language in that language. Empty - Windows has no name for it.
