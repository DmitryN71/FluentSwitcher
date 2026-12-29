#include "pages_internal.h"

void SettingsFrame::BuildAbout()
{
    Section(kIconAbout, T("О приложении"));

    AddSettingsCard(m_page, m_column, wxString::Format("FluentSwitcher %s", kVersion),
                    T("Исправляет текст, набранный не в той раскладке, и переключает раскладки"),
                    [](wxWindow* card) {
                        FluentButton* open = new FluentButton(card, wxID_ANY, T("Открыть на GitHub"));
                        open->Bind(wxEVT_BUTTON, [](wxCommandEvent&) {
                            OpenAsUser(L"https://github.com/DmitryN71/FluentSwitcher");
                        });
                        return open;
                    });
    Toggle(T("Проверять обновления"),
           T("Раз в день приложение спрашивает у GitHub номер последней версии, больше ничего не отправляет. Новую "
             "версию оно скачает и поставит только по вашему клику – по уведомлению или кнопке «Обновить»"),
           "check_updates", true);
    Toggle(T("Обновляться до бета-версий"),
           T("Бета выходит раньше выпуска: в ней новое, но возможны и ошибки. Проверка предлагает и беты, а новые "
             "правила переключения приходят сюда первыми. Выключите – останетесь на бете до выпуска новее"),
           "update_beta", false);
    // "Проверить сейчас"; once a newer version is known, "Обновить" has the engine install it (UpdateInstall.h) or,
    // when it cannot (no engine, a release without the file), "Скачать" opens its page; when GitHub could not be
    // reached, "Открыть страницу загрузки" leaves it to the browser.
    m_updateLabel = AddSettingsCard(m_page, m_column, T("Обновления"), UpdateText(Update::Load(m_folder.ToStdWstring())),
                                    [this](wxWindow* card) {
                                        FluentButton* button = new FluentButton(card, wxID_ANY, T("Проверить сейчас"));
                                        button->Bind(wxEVT_BUTTON, [this, button](wxCommandEvent&) { CheckUpdateNow(button); });
                                        if (!m_updatePage.empty())
                                            button->SetText(UpdateButtonText());
                                        return button;
                                    });
    ToggleSwitch* rulesToggle = nullptr;
    m_rulesLabel = AddSettingsCard(
        m_page, m_column, T("Обновлять правила переключения"),
        wxString::Format(T("Раз в день – списки сокращений, зон сайтов и расширений файлов с GitHub, без новой версии "
                           "приложения\nСейчас: %s"),
                         RulesText()),
        [&](wxWindow* card) { return rulesToggle = new ToggleSwitch(card, m_edit.GetBool("update_rules", true)); });
    rulesToggle->onChange = [this, rulesToggle] {
        m_edit.SetBool("update_rules", rulesToggle->IsOn());
        RefreshRulesLabel();
        Changed();
    };
    AddSettingsCard(m_page, m_column, T("Основан на SimpleSwitcher"),
                    T("Автор оригинала – Aegel5. FluentSwitcher – изменённая версия: окно настроек и флаги в стиле "
                      "Windows 11, флаг у курсора, исправление с начала строки, запуск от администратора без "
                      "вопросов и другие исправления"),
                    [this](wxWindow* card) {
                        FluentButton* open = new FluentButton(card, wxID_ANY, T("Открыть на GitHub"));
                        open->Bind(wxEVT_BUTTON, [](wxCommandEvent&) {
                            OpenAsUser(L"https://github.com/Aegel5/SimpleSwitcher");
                        });
                        return open;
                    });
    // THIRD-PARTY-NOTICES.txt lies next to the program (the installer and the zip put it there).
    AddSettingsCard(m_page, m_column, T("Лицензия GPL-3.0"),
                    T("Приложение бесплатное, исходный код открыт. Поставляется без каких-либо гарантий. Части "
                      "других авторов – под своими лицензиями: wxWidgets, оформление FluentClipper, значки Fluent "
                      "UI System Icons (Microsoft), флаги Flagpack и другие"),
                    [this](wxWindow* card) {
                        FluentButton* open = new FluentButton(card, wxID_ANY, T("Лицензии"));
                        open->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                            const wxString notices = m_folder + "\\THIRD-PARTY-NOTICES.txt";
                            if (!wxFileName::FileExists(notices))
                                return SetStatus(T("Рядом с приложением нет файла THIRD-PARTY-NOTICES.txt"), true);
                            OpenAsUser(notices.ToStdWstring());
                        });
                        return open;
                    });
    FinishPage();
}

// Which rules the engine takes (RulesFile::Load): its own rules.json next to the program, else the one got from GitHub
// (when "Обновлять правила" is on), else the built-in lists.
wxString SettingsFrame::RulesText() const
{
    const std::wstring folder = m_folder.ToStdWstring();
    std::string text;
    if (RulesFile::ReadText(RulesFile::LocalPath(folder), text))
    {
        const auto r = RulesFile::Parse(text, kVersion);
        if (r.ok)
            return wxString::Format(T("свой файл rules.json, версия %s"), wxString::FromUTF8(r.version));
    }
    if (m_edit.GetBool("update_rules", true) && RulesFile::ReadText(RulesFile::CachePath(folder), text))
    {
        const auto r = RulesFile::Parse(text, kVersion);
        if (r.ok)
            return wxString::Format(T("версия %s от %s"), wxString::FromUTF8(r.version),
                                    wxDateTime((time_t)(RulesFile::CacheTime(folder) / 1000)).Format("%d.%m.%Y"));
    }
    return T("встроенные");
}

void SettingsFrame::RefreshRulesLabel()
{
    if (!m_rulesLabel)
        return;
    SetCardDescription(
        m_rulesLabel,
        wxString::Format(T("Раз в день – списки сокращений, зон сайтов и расширений файлов с GitHub, без новой версии "
                           "приложения\nСейчас: %s"),
                         RulesText()));
    for (wxWindow* w = m_rulesLabel; w; w = w->GetParent())
        if (wxScrolledWindow* page = wxDynamicCast(w, wxScrolledWindow))
        {
            page->Layout();
            page->FitInside();
            break;
        }
}

wxString SettingsFrame::UpdateButtonText() const
{
    // "Обновить" first: the click installs then whatever the page (CheckUpdateNow).
    return m_updatePage.empty()                    ? T("Проверить сейчас")
         : m_updateInstall                       ? T("Обновить")
         : m_updatePage == Update::kReleasesPage ? T("Открыть страницу загрузки")
                                                 : T("Скачать");
}

wxString SettingsFrame::UpdateText(const Update::State& state)
{
    m_updatePage.clear();
    m_updateInstall = false;
    // A failed check leaves the button "Проверить сейчас": it became "Открыть страницу загрузки" for good, and with the
    // automatic checks off the window could never ask GitHub again. A newer version known from an earlier answer is
    // still shown (review 11.10.2026).
    if (state.failed && !Update::NewerKnown(state))
        return T("Не удалось связаться с GitHub. Проверьте ещё раз позже");
    if (!state.checkedAt || state.latest.empty())
        return T("Ещё не проверялось");
    const wxString when = wxString::Format(T("Проверено: %s"),
                                           wxDateTime((time_t)(state.checkedAt / 1000)).Format("%d.%m.%Y, %H:%M"));
    const wxString dot = wxString::FromUTF8(" \xC2\xB7 ");
    if (Update::NewerKnown(state))
    {
        m_updatePage = state.page.empty() ? wxString(Update::kReleasesPage) : wxString(state.page);
        m_updateInstall = !(Update::Installed(m_folder.ToStdWstring()) ? state.setup.url : state.zip.url).empty();
        return wxString::Format(T("Вышла версия %s"), wxString::FromUTF8(state.latest)) + dot + when;
    }
    return T("У вас последняя версия") + dot + when;
}

void SettingsFrame::CheckUpdateNow(FluentButton* button)
{
    if (m_checkingUpdate)
        return;
    if (!m_updatePage.empty())
    {
        // "Обновить": the engine downloads, checks and installs the new version (UpdateInstall.h) and tells how it
        // goes by the clock; this window closes (the installer would close it anyway) - what was changed here is
        // saved first.
        if (m_updateInstall && (m_engine = Engine::Find(m_folder, m_enginePid)) != nullptr)
        {
            if (HasChanges() && !Apply(false))
                return;
            if (Engine::StartUpdate(m_engine))
            {
                Close();
                return;
            }
        }
        OpenAsUser(m_updatePage.ToStdWstring());
        return;
    }
    m_checkingUpdate = true;
    button->Enable(false);
    SetCardDescription(m_updateLabel, T("Проверяю…"));
    m_updateLabel->GetParent()->Update();
    const bool beta = m_edit.GetBool("update_beta", false);
    const std::wstring folder = m_folder.ToStdWstring();
    auto alive = m_alive;
    wxWeakRef<FluentButton> weakButton(button);
    std::thread([this, alive, weakButton, beta, folder] {
        const Update::Result result = Update::Check(beta);
        if (!alive->load(std::memory_order_acquire))
            return;
        CallAfter([this, alive, weakButton, result, folder] {
            if (!alive->load(std::memory_order_acquire))
                return;
            m_checkingUpdate = false;
            Update::State state = Update::Load(folder);
            Update::Apply(state, result, true);
            if (Update::NewerKnown(state))
            {
                // Seen here: the engine does not tell about it by the clock again - only reminds in 3 days (Update::RemindDue);
                // its note right after this check counts as the first one.
                if (state.notified != state.latest) state.notifiedTimes = 0;
                state.notified = state.latest;
                state.notifiedAt = Update::NowMs();
            }
            if (!Update::Save(folder, state))
                SetStatus(T("Не удалось записать update.json в папку приложения"), true);
            // The answer also comes as a note by the flag, as in FluentClipper.
            if (HWND engine = Engine::Find(m_folder, m_enginePid))
                Engine::UpdateChecked(engine);
            SetCardDescription(m_updateLabel, UpdateText(state));
            if (FluentButton* btn = weakButton.get())
            {
                btn->SetText(UpdateButtonText());
                btn->Enable(true);
            }
            RefreshRulesLabel();
            // Engine refreshes rules-github.json asynchronously right after UpdateChecked: update the label again shortly.
            m_rulesRefreshTimer.StartOnce(1500);
            for (wxWindow* w = m_updateLabel; w; w = w->GetParent())
                if (wxScrolledWindow* page = wxDynamicCast(w, wxScrolledWindow))
                {
                    page->Layout();
                    page->FitInside();
                    break;
                }
        });
    }).detach();
}

