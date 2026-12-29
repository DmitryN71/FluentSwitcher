#include "pages_internal.h"

SettingsFrame::SettingsFrame(const Config& config, const wxString& folder, unsigned long enginePid,
                             const wxString& loadError, int section)
    : wxFrame(nullptr, wxID_ANY, "FluentSwitcher"),
      m_saved(config), m_edit(config), m_folder(folder), m_enginePid(enginePid), m_canSave(loadError.empty()),
      m_highlightTimer(this), m_savedTimer(this), m_startPollTimer(this), m_elevatePollTimer(this),
      m_rulesRefreshTimer(this)
{
    SetIcon(wxICON(aaaa));
    SetBackgroundColour(g.bg);
    ApplyDwm(this, false, &g.bg);
    // The details of a card are in its tooltip (CardTip): wrapped, and up long enough to read.
    wxToolTip::SetMaxWidth(FromDIP(440));
    wxToolTip::SetAutoPop(30000);

    m_nav = new SectionNav(this);
    // The search above the sections, as in Windows' own Settings: the results replace the page while it has text.
    m_search = new TextField(this, wxString(), 160, true, 100);
    m_search->SetHint(T("Найти параметр"));
    m_search->AllowAutoSwitch(); // a query, not a word for a list (Dmitry, 26.10.2026)
    m_search->SetIcon(kIconSearch);
    m_search->onChange = [this] { Search(); };
    m_search->onEnter = [this] {
        if (!m_searching)
            Search();
        if (!m_searchHits.empty())
            ActivateSearchHit(m_searchHits.front());
    };
    m_search->onKey = [this](int key) {
        if (key != WXK_DOWN || !m_searching || m_searchHits.empty())
            return false;
        m_searchHits.front()->SetFocus();
        return true;
    };
    // Back in the field after a card was opened: its results again (made anew - the cards may have changed).
    m_search->onFocus = [this] {
        CallAfter([this] {
            if (!m_searching && !m_search->Value().empty())
                Search();
        });
    };
    m_title = FluentText(this, wxString(), 20, g.text, true);
    m_pagesSizer = new wxBoxSizer(wxVERTICAL);

    HotkeyEditor::s_doubleMs = (unsigned long)m_edit.GetInt("quick_press_ms", 280);
    InitWordListOrders(m_saved.GetString("ui_wordlist_sort", wxString()), [this](const wxString& value) {
        m_saved.SetString("ui_wordlist_sort", value);
        m_edit.SetString("ui_wordlist_sort", value);
        if (!wxFileExists(m_saved.Path()))
            return;
        ConfigLock lock;
        Config disk;
        wxString error;
        if (!disk.Load(m_saved.Path(), &error))
            return;
        disk.SetString("ui_wordlist_sort", value);
        disk.Save(&error);
    });
    RefreshEngine();
    BuildGeneral();
    BuildAutoSwitch();
    BuildTyping();
    BuildHotkeys();
    BuildLayouts();
    BuildIndicators();
    BuildSounds();
    BuildCommands();
    BuildAdvanced();
    BuildAbout();
    m_searchPage = NewSettingsPage(this, &m_searchColumn);
    m_searchPage->Hide();
    KeepFocusInSight(m_searchPage);
    m_pagesSizer->Add(m_searchPage, 1, wxEXPAND);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { EndHighlight(); }, m_highlightTimer.GetId());

    // The program's folder has no button of its own (FluentClipper's "database folder" is useful, ours is not):
    // the debug log card opens the log's folder.
    m_nav->AddAction(kIconQuit, T("Закрыть FluentSwitcher"));
    m_nav->onSelect = [this](int section) { ShowSection(section); };
    m_nav->onAction = [this](int) {
        if (!m_engine)
        {
            Close();
            return;
        }
        if (AskFluent(this, T("Закрыть FluentSwitcher? Исправление раскладки не будет работать до следующего запуска."),
                      T("Закрыть"), T("Отмена")))
        {
            Engine::Quit(m_engine);
            Close();
        }
    };

    // Bottom: a line for messages on the left, OK / Apply / Cancel on the right. OK, not "Save" (Dmitry, 25.10.2026):
    // "Save" lit up with nothing changed looked like unsaved changes (WorldTroll on the forum); OK and Cancel are always
    // on, as in the dialogs of Windows, and the three are as wide as the widest.
    wxBoxSizer* footer = new wxBoxSizer(wxHORIZONTAL);
    m_status = FluentText(this, wxString(), 9, g.text2);
    FluentButton* save = new FluentButton(this, wxID_OK, T("ОК"), true);
    m_apply = new FluentButton(this, wxID_APPLY, T("Сохранено"));
    m_apply->SetText(T("Применить")); // as wide as the longer of the two
    FluentButton* cancel = new FluentButton(this, wxID_CANCEL, T("Отмена"));
    int buttonWidth = 0;
    for (FluentButton* b : { save, m_apply, cancel })
        buttonWidth = std::max(buttonWidth, b->GetMinSize().x);
    for (FluentButton* b : { save, m_apply, cancel })
        b->SetMinSize(wxSize(buttonWidth, b->GetMinSize().y));
    footer->Add(m_status, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    footer->Add(save, 0, wxALIGN_CENTER_VERTICAL);
    footer->Add(m_apply, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));
    footer->Add(cancel, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));

    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        m_savedShown = false;
        m_apply->SetText(T("Применить"));
    }, m_savedTimer.GetId());
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        m_startPollTicks++;
        if (Engine::Find(m_folder, m_enginePid) || m_startPollTicks >= 30)
        {
            m_startPollTimer.Stop();
            if (m_startButton)
                m_startButton->Enable(true);
            RefreshEngine();
        }
    }, m_startPollTimer.GetId());
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { PollElevateStep(); }, m_elevatePollTimer.GetId());
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { RefreshRulesLabel(); }, m_rulesRefreshTimer.GetId());
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) {
        const bool changed = m_canSave && HasChanges();
        if (changed && m_savedShown) // changed again: it is Apply again
        {
            m_savedShown = false;
            m_apply->SetText(T("Применить"));
        }
        e.Enable(changed);
    }, wxID_APPLY);
    m_apply->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (Apply() && m_restarted)
            return; // the new window closes this one once it is on the screen (main.cpp, --replace-pid)
        if (!m_restarted && !HasChanges())
        {
            m_savedShown = true;
            m_apply->SetText(T("Сохранено"));
            m_savedTimer.StartOnce(3000);
        }
    });
    save->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        // OK closes: no new window in a new language (Dmitry, 11.10.2026: "окно настроек не закрывается").
        if (!m_canSave || !HasChanges() || Apply(false))
            Close();
    });
    cancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Close(); });
    Bind(wxEVT_CHAR_HOOK, [this, save, cancel](wxKeyEvent& e) {
        if (m_gridKey && m_gridKey(e.GetKeyCode())) // the grid of colours is open: its keys, not the window's
            return;
        // Esc leaves the results (in the field it empties it first, TextField), otherwise closes the window.
        if (e.GetKeyCode() == WXK_ESCAPE && e.GetModifiers() == wxMOD_NONE)
        {
            if (!m_searching)
                return (void)Close();
            m_search->Clear();
            m_search->FocusText(false);
            return;
        }
        if (e.GetKeyCode() == 'F' && e.GetModifiers() == wxMOD_CONTROL)
            return m_search->FocusText(true);
        // Tab goes round the whole window, as in Windows' own Settings: the controls of the page shown (or of the search's
        // results), the buttons at the bottom, the search, the list of sections, the page again; Shift+Tab the other way.
        // Our own ring: Windows' navigation went
        // round the page only - the buttons and the list do not take the focus from the keyboard themselves (Dmitry,
        // 11.10.2026: "Tab ... в левую часть окна ... не переходит никогда").
        if (e.GetKeyCode() == WXK_TAB && !e.ControlDown() && !e.AltDown() && m_section >= 0 &&
            m_section < (int)m_pages.size())
        {
            std::vector<wxWindow*> ring;
            // A control that takes the focus and has none inside that would (a field, not the card it is on).
            std::function<bool(wxWindow*)> collect = [&](wxWindow* parent) {
                bool any = false;
                for (wxWindow* child : parent->GetChildren())
                {
                    if (!child->IsShownOnScreen() || !child->IsEnabled() || child->IsTopLevel())
                        continue;
                    if (collect(child))
                        any = true;
                    else if (child->AcceptsFocus())
                    {
                        ring.push_back(child);
                        any = true;
                    }
                }
                return any;
            };
            collect(m_searching ? m_searchPage : m_pages[m_section]);
            for (wxWindow* button : { (wxWindow*)save, (wxWindow*)m_apply, (wxWindow*)cancel })
                if (button->IsEnabled() && button->IsShownOnScreen())
                    ring.push_back(button);
            ring.push_back(m_search);
            ring.push_back(m_nav);
            int at = -1;
            for (wxWindow* w = wxWindow::FindFocus(); w && at < 0; w = w->GetParent())
                for (int i = 0; i < (int)ring.size(); i++)
                    if (ring[i] == w)
                        at = i;
            const int n = (int)ring.size();
            const int next = at < 0 ? (e.ShiftDown() ? n - 1 : 0) : (at + (e.ShiftDown() ? n - 1 : 1)) % n;
            if (ring[next] == m_search)
                m_search->FocusText(true);
            else
                ring[next]->SetFocus();
            return;
        }
        e.Skip();
    });
    // Back from another window: the engine may have been switched on or off from the tray meanwhile, and have learned
    // words (the note about one opens this window).
    Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& e) {
        if (e.GetActive())
        {
            RefreshEngine();
            TakeLearnedNow();
        }
        else
            HotkeyEditor::CancelRecording(); // the keyboard hook must not outlive the window's turn
        e.Skip();
    });

    wxBoxSizer* right = new wxBoxSizer(wxVERTICAL);
    right->Add(m_title, 0, wxTOP | wxBOTTOM, FromDIP(12));
    right->Add(m_pagesSizer, 1, wxEXPAND);
    right->Add(footer, 0, wxEXPAND | wxTOP | wxBOTTOM | wxRIGHT, FromDIP(16));
    // The field as wide as the sections and level with the title.
    wxBoxSizer* left = new wxBoxSizer(wxVERTICAL);
    left->Add(m_search, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(4));
    left->Add(m_nav, 1, wxEXPAND | wxTOP, FromDIP(8));
    wxBoxSizer* sizer = new wxBoxSizer(wxHORIZONTAL);
    sizer->Add(left, 0, wxEXPAND | wxLEFT | wxTOP | wxBOTTOM, FromDIP(8));
    sizer->Add(right, 1, wxEXPAND | wxLEFT, FromDIP(20));
    SetSizer(sizer);

    if (!loadError.empty())
        SetStatus(T("Не удалось прочитать FluentSwitcher.json: ") + loadError, true);
    else if (m_canSave)
        if (const wxString dropped = DropCoveredForced(); !dropped.empty())
        {
            RefillWordLists();
            SetStatus(dropped, false); // Apply - to keep it
        }
    ShowSection(section >= 0 ? section : LastSection());
    // Not narrower than the widest page: the pages scroll only up and down, and a card cut at the right edge hid its
    // switch or button (Dmitry, 11.10.2026). The height - for the search, the eleven sections and "Закрыть FluentSwitcher"
    // under them.
    int widest = 0;
    for (wxWindow* page : m_pages)
        if (page->GetSizer())
            widest = std::max(widest, page->GetSizer()->CalcMin().x);
    const int client = m_nav->GetBestSize().x + FromDIP(8 + 20) + widest + wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, this);
    const int tall = left->CalcMin().y + FromDIP(8 + 8);
    const wxSize least(std::max(FromDIP(720), ClientToWindowSize(wxSize(client, 1)).x),
                       std::max(FromDIP(560), ClientToWindowSize(wxSize(1, tall)).y));
    SetSize(wxSize(std::max(FromDIP(860), least.x), std::max(FromDIP(660), least.y)));
    SetMinSize(least);
    if (!RestorePlacement())
        CentreOnScreen();
    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& e) {
        SavePlacement();
        e.Skip();
    });
}

// The window's place and size (forum, 09.10.2026, AlexPORTrb: "чтобы окно настроек запоминало размер и положение"):
// "settings_window" in FluentSwitcher.json - its normal rectangle (GetWindowPlacement: workspace coordinates, screen
// points) and whether it was maximized, and the section it was on (Dmitry, 26.10.2026: as in FluentClipper, it opens
// where it was closed), "left,top,right,bottom,maximized,section" (until 1.5.19 without the section: the first one).
// Written on closing, this field alone, into the file as it is on the disk then: what the window did not save stays
// unsaved. The engine keeps it (Settings.h).
int SettingsFrame::LastSection() const
{
    wxStringTokenizer parts(m_saved.GetString("settings_window", wxString()), ",");
    long section = 0;
    for (int i = 0; i < 6; i++)
        if (!parts.HasMoreTokens() || !parts.GetNextToken().ToLong(&section))
            return 0;
    return (int)section; // ShowSection: one that is not there - the first
}

bool SettingsFrame::RestorePlacement()
{
    long v[5] = {};
    wxStringTokenizer parts(m_saved.GetString("settings_window", wxString()), ",");
    for (long& n : v)
        if (!parts.HasMoreTokens() || !parts.GetNextToken().ToLong(&n))
            return false;
    RECT rc{ v[0], v[1], v[2], v[3] };
    const wxSize min = GetMinSize();
    if (rc.right - rc.left < min.x || rc.bottom - rc.top < min.y || !MonitorFromRect(&rc, MONITOR_DEFAULTTONULL))
        return false; // smaller than it can be (another scale) or on a screen that is gone
    WINDOWPLACEMENT wp{ sizeof(wp) };
    if (!GetWindowPlacement(GetHWND(), &wp))
        return false;
    wp.rcNormalPosition = rc;
    wp.showCmd = SW_HIDE; // main.cpp shows it
    if (!SetWindowPlacement(GetHWND(), &wp))
        return false;
    if (v[4])
        Maximize();
    return true;
}

void SettingsFrame::SavePlacement()
{
    WINDOWPLACEMENT wp{ sizeof(wp) };
    if (!GetWindowPlacement(GetHWND(), &wp))
        return;
    const bool maximized = wp.showCmd == SW_SHOWMAXIMIZED ||
                           (wp.showCmd == SW_SHOWMINIMIZED && (wp.flags & WPF_RESTORETOMAXIMIZED));
    const RECT& r = wp.rcNormalPosition;
    const wxString value =
        wxString::Format("%ld,%ld,%ld,%ld,%d,%d", r.left, r.top, r.right, r.bottom, maximized ? 1 : 0, m_section);
    if (value == m_saved.GetString("settings_window", wxString()) || !wxFileExists(m_saved.Path()))
        return;
    ConfigLock lock;
    Config disk;
    wxString error;
    if (!disk.Load(m_saved.Path(), &error))
        return;
    disk.SetString("settings_window", value);
    disk.Save(&error);
}

// ---------------------------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------------------------

void SettingsFrame::Section(const char* icon, const wxString& title)
{
    m_page = NewSettingsPage(this, &m_column);
    m_pagesSizer->Add(m_page, 1, wxEXPAND);
    m_pages.push_back(m_page);
    KeepFocusInSight(m_page);
    m_titles.Add(title);
    m_nav->AddSection(icon, title);
}

void SettingsFrame::Group(const wxString& title)
{
    // Not a card: the search finds the cards only, and the heading stays out of its results. Space above it - after the
    // cards of the group before.
    if (!m_column->IsEmpty())
        m_column->AddSpacer(FromDIP(14));
    m_column->Add(FluentText(m_page, title, 10, g.text, true), 0, wxLEFT | wxBOTTOM, FromDIP(4));
}

wxWindow* SettingsFrame::Toggle(const wxString& title, const wxString& description, const char* key, bool def)
{
    ToggleSwitch* toggle = nullptr;
    AddSettingsCard(m_page, m_column, title, description, [&](wxWindow* card) {
        return toggle = new ToggleSwitch(card, m_edit.GetBool(key, def));
    });
    toggle->onChange = [this, toggle, key] {
        m_edit.SetBool(key, toggle->IsOn());
        Changed();
    };
    return toggle;
}

wxWindow* SettingsFrame::Choice(const wxString& title, const wxString& description, const wxArrayString& items,
                                int selection, std::function<void(int)> picked, bool below)
{
    FluentChoice* choice = nullptr;
    AddSettingsCard(m_page, m_column, title, description, [&](wxWindow* card) {
        return choice = new FluentChoice(card, items, selection);
    }, below);
    m_searchExtra[choice->GetParent()] = wxJoin(items, ' ', '\0');
    choice->onChange = [this, choice, picked] {
        picked(choice->GetSelection());
        Changed();
    };
    return choice;
}

wxWindow* SettingsFrame::Numbers(const wxString& title, const wxString& description, const char* key, int def,
                                 const std::vector<int>& numbers, const wxArrayString& names)
{
    const int now = m_edit.GetInt(key, def);
    int at = 0;
    for (size_t i = 0; i < numbers.size(); i++)
        if (std::abs(numbers[i] - now) < std::abs(numbers[at] - now))
            at = int(i);
    return Choice(title, description, names, at, [this, key, numbers](int i) { m_edit.SetInt(key, numbers[i]); });
}

wxWindow* SettingsFrame::FlagLook(const wxString& title, const wxString& description, const char* key, bool appIcon,
                                  const char* inherit, const wxString& follow)
{
    // The sets: the folders in "flags" next to the program - Flagpack (regular flags), Waving (the same with folds and a
    // shadow, as Punto's glossy ones; tools\make_flagpack_flags.py), or a folder of the user's own. Glossy, Fluent,
    // Round, Square - the sets before 1.5.0 (and SimpleSwitcher's), left by an older version unpacked over: the engine
    // takes Flagpack instead (Settings.h, NormalizeFlags), so they are not offered.
    wxArrayString values, names;
    wxDir dir(m_folder + "\\flags");
    if (dir.IsOpened())
    {
        wxString name;
        for (bool more = dir.GetFirst(&name, wxEmptyString, wxDIR_DIRS); more; more = dir.GetNext(&name))
            if (name != "Glossy" && name != "Fluent" && name != "Round" && name != "Square")
                values.Add(name);
    }
    if (values.Index("Flagpack") == wxNOT_FOUND)
        values.Add("Flagpack");
    values.Sort([](const wxString& a, const wxString& b) {
        const auto rank = [](const wxString& v) { return v == "Flagpack" ? 0 : v == "Waving" ? 1 : 2; };
        return rank(a) != rank(b) ? rank(a) - rank(b) : a.CmpNoCase(b);
    });
    for (const wxString& v : values)
        names.Add(v == "Flagpack" ? T("Обычные флаги") : v == "Waving" ? T("Флаги с переливом") : v);
    // Letters instead of a flag (the engine's LetterIcons.h); the tray may also show the app's icon.
    values.Add("Letters");
    names.Add(T("Буквы: EN, RU"));
    if (appIcon)
    {
        values.Add("Application Icon");
        names.Add(T("Значок приложения"));
    }
    // The flag on the mouse pointer: an empty look follows the flag at the cursor as long as it is empty (MouseFlag.h) -
    // its own item. A copy of the other look shown in its place went stale when that look changed, and picking it did
    // nothing (review 18.10.2026).
    if (!follow.empty())
    {
        values.Insert(wxString(), 0);
        names.Insert(follow, 0);
    }
    // As the engine reads the file (Settings.h, NormalizeFlags): the flag at the cursor without a look of its own - as
    // the tray icon (inherit; the engine soon writes it into the file); the framed letters (gone) - letters; a set that
    // is gone, and the tray hidden the old way ("Nothing") - the flags.
    wxString now = m_edit.GetString(key, wxString());
    if (!appIcon && now.empty() && follow.empty())
        now = m_edit.GetString(inherit, m_edit.GetString("flagsSet", "Flagpack"));
    if (now == "LettersFramed")
        now = "Letters";
    if (values.Index(now) == wxNOT_FOUND)
        now = "Flagpack";
    return Choice(title, description, names, values.Index(now),
                  [this, key, values](int i) { m_edit.SetString(key, values[i]); });
}


void SettingsFrame::FinishPage()
{
    m_page->FitInside();
}

void SettingsFrame::ShowSection(int section)
{
    if (section < 0 || section >= (int)m_pages.size())
        section = 0;
    if (m_searchPage)
        m_searchPage->Hide();
    m_searching = false;
    for (size_t i = 0; i < m_pages.size(); i++)
        m_pages[i]->Show((int)i == section);
    m_title->SetLabel(m_titles[section]);
    m_nav->Select(section);
    m_section = section;
    Layout();
}

// ---------------------------------------------------------------------------------------------
// The search
// ---------------------------------------------------------------------------------------------


void SettingsFrame::RefreshEngine()
{
    m_engine = Engine::Find(m_folder, m_enginePid);
    const long state = m_engine ? Engine::GetState(m_engine) : 0;
    const bool running = state != 0;
    // The switches follow the engine, except one the user has just changed and not applied yet.
    const bool enabledPending = m_state && m_enabled != ((m_state & Engine::StateEnabled) != 0);
    const bool autostartPending = m_state && m_autostart != ((m_state & Engine::StateAutostart) != 0);
    const bool loggingPending = m_state && m_logging != ((m_state & Engine::StateLogging) != 0);
    m_state = state;
    if (!enabledPending)
        m_enabled = (state & Engine::StateEnabled) != 0 || !running;
    if (!autostartPending)
        m_autostart = (state & Engine::StateAutostart) != 0;
    if (!loggingPending || !running)
        m_logging = (state & Engine::StateLogging) != 0;
    if (m_loggingSwitch)
        m_loggingSwitch->SetOn(m_logging);
    if (m_reportStart)
        m_reportStart->SetText((state & Engine::StateReport) ? T("Остановить запись") : T("Начать запись"));
    if (m_enabledSwitch)
    {
        // Not running: on/off and autostart are the engine's to tell and to do, so their cards go.
        m_enabledSwitch->SetOn(m_enabled);
        m_autostartSwitch->SetOn(m_autostart);
        for (wxWindow* card : { m_enabledSwitch->GetParent(), m_autostartSwitch->GetParent() })
            running ? ShowCard(card) : HideCard(card);
    }
    if (m_notRunningCard)
        running ? HideCard(m_notRunningCard) : ShowCard(m_notRunningCard);
}

bool SettingsFrame::HasChanges() const
{
    if (m_edit != m_saved)
        return true;
    return m_state && (m_enabled != ((m_state & Engine::StateEnabled) != 0) ||
                       m_autostart != ((m_state & Engine::StateAutostart) != 0) ||
                       m_logging != ((m_state & Engine::StateLogging) != 0));
}

void SettingsFrame::Changed()
{
    SetStatus(wxString(), false);
}

bool SettingsFrame::Apply(bool reopen)
{
    if (!m_canSave)
        return false;
    const wxString oldLanguage = m_saved.GetString("gui_lang", wxString());
    const wxString oldTheme = m_saved.GetString("ui_theme", wxString());
    const bool oldAdmin = m_saved.GetBool("isMonitorAdmin", false);
    // A new window in the new language or theme - started when all of Apply is done. Started in the middle, it closed
    // this window's question about administrator rights (RestartElevated) half a second later, as "Не сейчас" (review
    // 11.10.2026).
    struct Later
    {
        std::function<void()> run;
        ~Later()
        {
            if (run)
                run();
        }
    } newWindow;
    if (m_edit != m_saved)
    {
        wxString error, dropped;
        bool saved;
        {
            // Taking what the engine learned and writing - together, while the engine does not write (it adds learned
            // words and its counts to the file too): its write in between would be lost.
            ConfigLock lock;
            TakeEngineLearned(m_edit, m_saved);
            dropped = DropCoveredForced(); // the engine learned an entry that an exception of this window covers
            RestartMovedCounts(m_saved);
            saved = m_edit.Save(&error);
        }
        RefillWordLists(); // with the words the engine learned meanwhile
        if (!saved)
        {
            SetStatus(T("Не удалось сохранить: ") + error, true);
            return false;
        }
        m_saved = m_edit;
        if (!dropped.empty())
            SetStatus(dropped, false);
        if (reopen && (m_edit.GetString("gui_lang", wxString()) != oldLanguage ||
                       m_edit.GetString("ui_theme", wxString()) != oldTheme))
        {
            newWindow.run = [this] {
                // The texts and colours are read when the window is built: a new window in the new language or
                // theme, on this section. This one stays on the screen until the new one is there and closes it
                // (main.cpp, --replace-pid): before, this one closed first, and for half a second to a second there was
                // no window at all (Dmitry, 11.10.2026: "так долго перерисовывается"). Its place now, for the new one.
                SavePlacement();
                wchar_t selfExe[MAX_PATH * 2] = {};
                GetModuleFileNameW(nullptr, selfExe, (DWORD)std::size(selfExe));
                std::wstring line = std::wstring(L"\"") + selfExe + L"\" --settings --section=" +
                                    std::to_wstring(m_section) + L" --replace-pid=" +
                                    std::to_wstring(GetCurrentProcessId());
                if (m_enginePid)
                    line += L" --engine-pid=" + std::to_wstring(m_enginePid);
                STARTUPINFOW si = { sizeof(si) };
                PROCESS_INFORMATION pi = {};
                if (CreateProcessW(selfExe, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
                {
                    AllowSetForegroundWindow(pi.dwProcessId); // the new window comes up over this one
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);
                    m_restarted = true;
                }
            };
        }
    }
    m_engine = Engine::Find(m_folder, m_enginePid);
    if (!m_engine)
    {
        RefreshEngine();
        return true; // saved; the engine reads the file when it starts
    }
    wxString problem;
    if (!Engine::ReloadConfig(m_engine))
        problem = T("FluentSwitcher не смог прочитать настройки и работает с прежними: в FluentSwitcher.json ошибка. ");
    const long state = Engine::GetState(m_engine);
    if (m_edit.GetBool("isMonitorAdmin", false) && CanElevateSelf() && state && !(state & Engine::StateElevated) &&
        !m_enginePid)
        return RestartElevated(!reopen);
    // Autostart again also when the administrator mode changed: the engine's state after the reload is already the new
    // mode's and looked right, and the other way (the scheduler task or the Run value) stayed - an elevated start at every
    // logon with autostart shown off (review 11.10.2026).
    const bool adminChanged = oldAdmin != m_edit.GetBool("isMonitorAdmin", false);
    if ((adminChanged || m_autostart != ((state & Engine::StateAutostart) != 0)) &&
        !Engine::SetAutostart(m_engine, m_autostart))
        problem += T("Автозапуск не изменился: в режиме «от имени администратора» для этого нужны права администратора. ");
    if (m_logging != ((state & Engine::StateLogging) != 0) && !Engine::SetLogging(m_engine, m_logging))
        problem += T("Журнал отладки не переключился. ");
    if (m_enabled != ((state & Engine::StateEnabled) != 0) && !Engine::SetEnabled(m_engine, m_enabled))
        problem += m_edit.GetBool("isMonitorAdmin", false) && !(state & Engine::StateElevated)
            ? T("Не включился: запустите FluentSwitcher от имени администратора или выключите работу в приложениях "
                "администратора")
            : T("Не включился: включена другая копия приложения");
    m_state = 0; // take the engine's state as it is now, pending nothing
    RefreshEngine();
    if (!problem.empty())
    {
        SetStatus(problem.Strip(wxString::trailing), true);
        return false;
    }
    return true;
}

SettingsFrame::~SettingsFrame()
{
    m_alive->store(false, std::memory_order_release);
    m_startPollTimer.Stop();
    m_elevatePollTimer.Stop();
    m_rulesRefreshTimer.Stop();
    if (m_elevateOldProcess)
    {
        CloseHandle(m_elevateOldProcess);
        m_elevateOldProcess = nullptr;
    }
}

bool SettingsFrame::RestartElevated(bool closeWhenDone)
{
    if (m_elevateStage != 0)
        return false;
    if (!AskFluent(this,
                   T("Чтобы работать в приложениях, запущенных от имени администратора, FluentSwitcher перезапустится "
                     "с правами администратора. Windows спросит разрешения один раз: дальше приложение запускается "
                     "через планировщик заданий, без вопросов"),
                   T("Перезапустить"), T("Не сейчас")))
    {
        RefreshEngine();
        SetStatus(T("Без прав администратора FluentSwitcher выключен: перезапустите его или выключите работу "
                    "в приложениях администратора"), true);
        return false;
    }
    // The engine goes; the new one, as administrator, takes the autostart wish with it: with the rights it
    // can make the scheduler task. Non-blocking poll via wxTimer so the UI never freezes.
    DWORD pid = 0;
    GetWindowThreadProcessId(m_engine, &pid);
    if (m_elevateOldProcess)
        CloseHandle(m_elevateOldProcess);
    m_elevateOldProcess = OpenProcess(SYNCHRONIZE, FALSE, pid);
    m_elevateCloseWhenDone = closeWhenDone;
    m_elevateWantLogging = m_logging;
    m_elevateWantEnabled = m_enabled;
    Engine::Quit(m_engine);
    m_elevateStage = 1;
    m_elevateTicks = 0;
    m_elevatePollTimer.Start(80);
    return false; // FinishElevate completes async (and closes window if OK was pressed)
}

void SettingsFrame::PollElevateStep()
{
    m_elevateTicks++;
    if (m_elevateStage == 1)
    {
        const bool exited = !m_elevateOldProcess ||
                            WaitForSingleObject(m_elevateOldProcess, 0) == WAIT_OBJECT_0 ||
                            m_elevateTicks >= 62; // ~5 s
        if (!exited)
            return;
        if (m_elevateOldProcess)
        {
            CloseHandle(m_elevateOldProcess);
            m_elevateOldProcess = nullptr;
        }
        m_elevatePollTimer.Stop();
        m_elevateResult = Engine::Start(m_folder, m_autostart ? "/set-autostart=1" : "/set-autostart=0", true);
        if (!m_elevateResult)
            Engine::Start(m_folder, "/no-elevate"); // No to Windows: back as it was, without asking again
        m_elevateStage = 2;
        m_elevateTicks = 0;
        m_elevatePollTimer.Start(80);
        return;
    }
    if (m_elevateStage == 2)
    {
        if (!Engine::Find(m_folder, 0) && m_elevateTicks < 62) // ~5 s (total up to 10 s)
            return;
        m_elevatePollTimer.Stop();
        m_elevateStage = 0;
        FinishElevate(m_elevateResult);
    }
}

void SettingsFrame::FinishElevate(bool elevated)
{
    m_engine = Engine::Find(m_folder, 0);
    if (m_engine)
    {
        const long st = Engine::GetState(m_engine);
        if (m_elevateWantLogging != ((st & Engine::StateLogging) != 0))
            Engine::SetLogging(m_engine, m_elevateWantLogging);
        if (elevated && m_elevateWantEnabled != ((st & Engine::StateEnabled) != 0))
            Engine::SetEnabled(m_engine, m_elevateWantEnabled);
    }
    m_state = 0;
    RefreshEngine();
    if (!elevated)
    {
        SetStatus(T("Windows не дала прав администратора: FluentSwitcher запущен без них и выключен"), true);
        return;
    }
    SetStatus(T("FluentSwitcher перезапущен с правами администратора"), false);
    if (m_elevateCloseWhenDone)
        Close();
}

void SettingsFrame::SetStatus(const wxString& text, bool warning)
{
    m_status->SetForegroundColour(warning ? WarningColour() : g.text2);
    // Wrapped to the width the footer leaves it, not to its own: SetLabel sizes the line to the text in one row, and a
    // long message was cut at the buttons (11.10.2026: "Windows switches the layout only with Alt + Shift, Ctrl").
    m_status->SetMinSize(wxSize(1, -1));
    m_status->SetLabel(text);
    Layout();
    const int width = m_status->GetSize().x;
    m_status->Wrap(width > 1 ? width : FromDIP(360));
    m_status->SetMinSize(wxSize(1, m_status->GetBestSize().y)); // all its rows: the footer grows
    Layout();
}
