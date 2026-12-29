#include "pages_internal.h"

void SettingsFrame::BuildCommands()
{
    Section(kIconCommands, T("Команды"));
    m_commandsPage = m_page;
    m_commandsColumn = m_column;
    FillCommands();
}

void SettingsFrame::FillCommands()
{
    HotkeyEditor::CancelRecording();
    m_rebuildingCommands = false;
    m_commandsColumn->Clear(true);
    wxScrolledWindow* page = m_commandsPage;
    wxBoxSizer* column = m_commandsColumn;
    static const nlohmann::json kNoCommands = nlohmann::json::array();
    const auto& file = std::as_const(m_edit).Json();
    const auto found = file.find("run_programs");
    const nlohmann::json& list = found != file.end() && found->is_array() ? *found : kNoCommands;
    auto validIdx = [this](size_t idx) {
        if (m_rebuildingCommands)
            return false;
        const auto& j = std::as_const(m_edit).Json();
        const auto it = j.find("run_programs");
        return it != j.end() && it->is_array() && idx < it->size();
    };

    AddSettingsCard(page, column, T("Команды по сочетанию клавиш"),
                    T("Запустить приложение или вставить текст. В тексте @@(…) нажимает клавиши: "
                      "@@(Ctrl + A) – выделить всё, @@(Enter) – новая строка"),
                    [this](wxWindow* card) {
                        FluentButton* add = new FluentButton(card, wxID_ANY, T("Добавить команду"), true);
                        add->Bind(wxEVT_BUTTON, [this, add](wxCommandEvent&) {
                            if (m_rebuildingCommands)
                                return;
                            m_rebuildingCommands = true;
                            add->Enable(false);
                            auto& all = m_edit.Json()["run_programs"];
                            if (!all.is_array())
                                all = nlohmann::json::array();
                            all.push_back({ { "args", "" }, { "cmd", "" }, { "delay", 0 },
                                            { "elevated", false }, { "enabled", true },
                                            { "hotkey", "" }, { "type", 0 } });
                            Changed();
                            CallAfter([this] { FillCommands(); });
                        });
                        return add;
                    });

    const bool recordSides = m_edit.GetBool("record_sides", false);
    for (size_t i = 0; i < list.size(); i++)
    {
        const auto& command = list[i];
        const bool snippet = command.value("type", 0) == 1;
        const wxString cmd = FromUtf8(command.value("cmd", std::string()));
        const wxString title = CommandTitle(command);

        AddSettingsCard(page, column, title,
                        snippet ? T("Текст печатается туда, где курсор")
                                : T("Приложение, документ или папка; путь можно вставить или выбрать"),
                        [&](wxWindow* card) {
            wxPanel* panel = new wxPanel(card);
            panel->SetBackgroundColour(card->GetBackgroundColour());
            wxBoxSizer* rows = new wxBoxSizer(wxVERTICAL);
            auto label = [panel](const char* text) { return FluentText(panel, T(text), 9, g.text2); }; // text: N_("...")

            // What it does, on or off, remove.
            wxBoxSizer* top = new wxBoxSizer(wxHORIZONTAL);
            FluentChoice* kind = new FluentChoice(panel, { T("Запустить приложение"), T("Вставить текст") }, snippet ? 1 : 0);
            kind->onChange = [this, kind, i, validIdx] {
                if (!validIdx(i))
                    return;
                m_rebuildingCommands = true;
                kind->Enable(false);
                m_edit.Json()["run_programs"][i]["type"] = kind->GetSelection();
                Changed();
                CallAfter([this] { FillCommands(); });
            };
            ToggleSwitch* on = new ToggleSwitch(panel, command.value("enabled", true));
            on->onChange = [this, on, i, validIdx] {
                if (!validIdx(i))
                    return;
                m_edit.Json()["run_programs"][i]["enabled"] = on->IsOn();
                Changed();
            };
            FluentButton* remove = new FluentButton(panel, wxID_ANY, kIconDelete, T("Удалить команду"));
            remove->Bind(wxEVT_BUTTON, [this, remove, i, validIdx](wxCommandEvent&) {
                if (!validIdx(i))
                    return;
                m_rebuildingCommands = true;
                remove->Enable(false);
                auto& all = m_edit.Json()["run_programs"];
                all.erase(all.begin() + (std::ptrdiff_t)i);
                Changed();
                CallAfter([this] { FillCommands(); });
            });
            top->Add(kind, 0, wxALIGN_CENTER_VERTICAL);
            top->Add(on, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
            on->SetToolTip(T("Включена"));
            top->AddStretchSpacer();
            if (!snippet)
            {
                FluentButton* run = new FluentButton(panel, wxID_ANY, T("Выполнить сейчас"));
                run->Bind(wxEVT_BUTTON, [this, i, validIdx](wxCommandEvent&) {
                    if (!validIdx(i))
                        return;
                    if (HasChanges() && !Apply(false)) // the engine runs what is saved
                        return;
                    if (!m_engine || !Engine::RunCommand(m_engine, (int)i))
                        SetStatus(T("FluentSwitcher не запущен: команду выполнить некому"), true);
                });
                top->Add(run, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));
            }
            top->Add(remove, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));
            rows->Add(top, 0, wxEXPAND);

            // The program and its arguments, or the text.
            TextField* what = new TextField(panel, cmd, snippet ? 488 : 370, false, 4096); // a path, a text
            what->SetHint(snippet ? T("Текст, например: С уважением, Дмитрий") : T("Путь к приложению"));
            what->onChange = [this, what, i, validIdx] {
                if (!validIdx(i))
                    return;
                m_edit.Json()["run_programs"][i]["cmd"] = ToUtf8(what->Value());
                Changed();
            };
            rows->Add(label(snippet ? N_("Текст") : N_("Приложение")), 0, wxTOP, FromDIP(10));
            wxBoxSizer* whatRow = new wxBoxSizer(wxHORIZONTAL);
            whatRow->Add(what, 0, wxALIGN_CENTER_VERTICAL);
            if (!snippet)
            {
                FluentButton* browse = new FluentButton(panel, wxID_ANY, T("Выбрать…"));
                browse->Bind(wxEVT_BUTTON, [this, browse, i, validIdx](wxCommandEvent&) {
                    if (!validIdx(i))
                        return;
                    wxFileDialog dialog(this, T("Приложение для команды"), wxString(), wxString(),
                                        T("Приложения (*.exe;*.bat;*.cmd;*.lnk)|*.exe;*.bat;*.cmd;*.lnk|Все файлы (*.*)|*.*"),
                                        wxFD_OPEN | wxFD_FILE_MUST_EXIST);
                    if (dialog.ShowModal() != wxID_OK || !validIdx(i))
                        return;
                    m_rebuildingCommands = true;
                    browse->Enable(false);
                    m_edit.Json()["run_programs"][i]["cmd"] = ToUtf8(dialog.GetPath());
                    Changed();
                    CallAfter([this] { FillCommands(); });
                });
                whatRow->Add(browse, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));
            }
            rows->Add(whatRow, 0, wxTOP, FromDIP(4));
            if (!snippet)
            {
                TextField* args = new TextField(panel, FromUtf8(command.value("args", std::string())), 370, false, 4096);
                args->SetHint(T("Необязательно"));
                args->onChange = [this, args, i, validIdx] {
                    if (!validIdx(i))
                        return;
                    m_edit.Json()["run_programs"][i]["args"] = ToUtf8(args->Value());
                    Changed();
                };
                NumberField* delay = new NumberField(panel, command.value("delay", 0));
                delay->onChange = [this, delay, i, validIdx] {
                    if (!validIdx(i))
                        return;
                    const int value = delay->Value();
                    if (value >= 0 && value <= 10000)
                    {
                        m_edit.Json()["run_programs"][i]["delay"] = value;
                        Changed();
                    }
                };
                for (wxWindow* child : delay->GetChildren())
                    if (wxTextCtrl* tc = wxDynamicCast(child, wxTextCtrl))
                        tc->Bind(wxEVT_KILL_FOCUS, [this, tc, i, validIdx](wxFocusEvent& e) {
                            if (validIdx(i))
                                tc->ChangeValue(wxString::Format("%d", std::as_const(m_edit).Json()["run_programs"][i].value("delay", 0)));
                            e.Skip();
                        });
                wxFlexGridSizer* more = new wxFlexGridSizer(2, FromDIP(4), FromDIP(16));
                more->Add(label(N_("Аргументы")));
                more->Add(label(N_("Пауза, мс")));
                more->Add(args);
                more->Add(delay);
                rows->Add(more, 0, wxTOP, FromDIP(10));
            }

            // Its hotkeys, and running it now.
            rows->Add(label(N_("Сочетание")), 0, wxTOP, FromDIP(10));
            wxBoxSizer* keysRow = new wxBoxSizer(wxHORIZONTAL);
            HotkeyEditor* keys = new HotkeyEditor(panel, FromUtf8(command.value("hotkey", std::string())), 2, recordSides);
            keys->onChange = [this, keys, i, validIdx] {
                if (!validIdx(i))
                    return;
                m_edit.Json()["run_programs"][i]["hotkey"] = ToUtf8(keys->Value());
                RefreshDoubleWaits(); // a command's "twice" makes the single presses of those keys wait too
                Changed();
            };
            keys->sameAs = [this, i](const wxString& one) { return SameHotkey(one, nullptr, -1, (int)i); };
            keysRow->Add(keys, 0, wxALIGN_TOP);
            rows->Add(keysRow, 0, wxTOP, FromDIP(4));
            panel->SetSizer(rows);
            return panel;
        }, true);
    }
    RefreshDoubleWaits();
    page->Layout();
    page->FitInside();
}

