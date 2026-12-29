#include "pages_internal.h"

void SettingsFrame::BuildLayouts()
{
    Section(kIconLayouts, T("Раскладки"));

    // The layouts of Windows first; how FluentSwitcher switches between them below. Read without operator[]: on a config
    // without the field it put "layouts_info": null into it, saved by the next Apply - and the engine stopped with
    // "Bad config" at every start (review 11.10.2026).
    static const nlohmann::json kNoLayouts = nlohmann::json::array();
    const auto& file = std::as_const(m_edit).Json();
    const auto found = file.find("layouts_info");
    const nlohmann::json& layouts = found != file.end() ? *found : kNoLayouts;
    if (!layouts.is_array() || layouts.empty())
        AddSettingsCard(m_page, m_column, T("Раскладок пока нет"),
                        T("FluentSwitcher заполнит список раскладками Windows при запуске"),
                        [](wxWindow*) { return nullptr; });
    // The switch "takes part in switching and fixing" - only with three layouts or more (Dmitry, 11.10.2026: with two,
    // turning one off left nothing to fix into), or when one is off already (then it must be seen to be turned on). The
    // text about the cards - once, above them, not under each.
    bool anyOff = false;
    for (size_t i = 0; layouts.is_array() && i < layouts.size(); i++)
        anyOff = anyOff || (layouts[i].is_object() && !layouts[i].value("enabled", true));
    const bool switches = layouts.is_array() && (layouts.size() >= 3 || anyOff);
    if (layouts.is_array() && !layouts.empty())
    {
        wxString about = T("Свое сочетание раскладки включает сразу ее (например, левый Ctrl – английскую, правый – "
                           "русскую); одно сочетание у нескольких раскладок переключает их по кругу");
        if (switches)
            about += ". " + T("Переключатель – участвует ли раскладка в «Следующей раскладке» и исправлении: выключите "
                              "ту, что нужна редко");
        wxStaticText* intro = FluentText(m_page, about, 9, g.text2);
        intro->Wrap(FromDIP(560));
        m_column->Add(intro, 0, wxLEFT | wxBOTTOM, FromDIP(4));
    }
    for (size_t i = 0; layouts.is_array() && i < layouts.size(); i++)
    {
        const auto& layout = layouts[i];
        const wxString hkl = layout.contains("layout") ? FromUtf8(layout["layout"].get<std::string>()) : wxString();
        const wxString own = layout.contains("hotkey") ? FromUtf8(layout["hotkey"].get<std::string>()) : wxString();
        ToggleSwitch* toggle = nullptr;
        HotkeyEditor* editor = nullptr;
        // The layout's own hotkeys; the switch on the right of them. No text under the name (it is above the list): its
        // empty line is hidden.
        wxStaticText* noText = AddSettingsCard(m_page, m_column, LayoutName(hkl), wxString(),
                        [&](wxWindow* card) {
                            wxPanel* panel = new wxPanel(card);
                            panel->SetBackgroundColour(card->GetBackgroundColour());
                            editor = new HotkeyEditor(panel, own, 2, true);
                            wxBoxSizer* row = new wxBoxSizer(wxHORIZONTAL);
                            row->Add(editor, 0, wxALIGN_TOP);
                            if (switches)
                            {
                                toggle = new ToggleSwitch(panel, layout.value("enabled", true));
                                row->AddStretchSpacer();
                                row->Add(toggle, 0, wxALIGN_TOP | wxTOP, card->FromDIP(4));
                            }
                            panel->SetSizer(row);
                            return panel;
                        }, true);
        noText->Hide();
        m_doubleWaits.push_back({ noText, wxString(), [editor] { return editor->Value(); } });
        if (toggle)
            toggle->onChange = [this, toggle, i] {
                // At least two stay on: one alone, there is nothing to switch to and nothing to fix into.
                auto& all = m_edit.Json()["layouts_info"];
                int on = 0;
                for (size_t k = 0; all.is_array() && k < all.size(); k++)
                    on += k == i ? toggle->IsOn() : (all[k].is_object() && all[k].value("enabled", true));
                if (!toggle->IsOn() && on < 2)
                {
                    toggle->SetOn(true);
                    SetStatus(T("Включёнными должны остаться хотя бы две раскладки: иначе исправлять не на что"), true);
                    return;
                }
                all[i]["enabled"] = toggle->IsOn();
                Changed();
            };
        editor->onChange = [this, editor, i] {
            m_edit.Json()["layouts_info"][i]["hotkey"] = ToUtf8(editor->Value());
            RefreshDoubleWaits();
            Changed();
        };
        editor->sameAs = [this, i](const wxString& one) { return SameHotkey(one, nullptr, (int)i); };
    }
    // The hotkeys of both pages are there now: which of them wait for a second press (DoubleWait).
    RefreshDoubleWaits();

    const bool alternative = m_edit.GetBool("AlternativeLayoutChange", false);
    Choice(T("Как переключать раскладку"),
           T("Если в каком-то приложении раскладка после исправления не переключается, выберите второй способ: "
             "FluentSwitcher нажмёт то сочетание, которым раскладка переключается в Windows"),
           { T("Обычный"), T("Сочетанием Windows") }, alternative ? 1 : 0,
           [this](int i) { m_edit.SetBool("AlternativeLayoutChange", i == 1); });

    HotkeyEditor* windows = nullptr;
    AddSettingsCard(m_page, m_column, T("Сочетание, которым раскладка переключается в Windows"),
                    T("FluentSwitcher нажимает его сам при втором способе. Обычно Alt + Shift или Win + Пробел"),
                    [&](wxWindow* card) {
                        return windows = new HotkeyEditor(card, m_edit.GetString("win_hotkey_cycle_lang", "LAlt + Shift"),
                                                          1, true, true);
                    }, true);
    const wxString notWindows = T("Windows этим сочетанием раскладку не переключает");
    if (!WindowsSwitches(windows->Value()))
        windows->SetNote(notWindows, false);
    windows->onChange = [this, windows, notWindows] {
        m_edit.SetString("win_hotkey_cycle_lang", windows->Value());
        Changed();
        if (WindowsSwitches(windows->Value()))
            return;
        windows->SetNote(notWindows, false);
        SetStatus(T("Windows переключает раскладку только Alt + Shift, Ctrl + Shift, Win + Пробел или Ё. Свою клавишу, "
                    "например правый Ctrl, задайте в разделе «Сочетания клавиш» – «Следующая раскладка»"),
                  true);
    };
    FinishPage();
}

