#include "pages_internal.h"

void SettingsFrame::BuildHotkeys()
{
    Section(kIconHotkeys, T("Сочетания клавиш"));

    // Recording keeps left and right Ctrl, Shift, Alt, Win apart only when asked: "Ctrl" fits either. A saved
    // setting (record_sides), so that it stays on; the hotkeys recorded before stay as they are.
    ToggleSwitch* sides = static_cast<ToggleSwitch*>(
        Toggle(T("Различать левые и правые Ctrl, Shift, Alt, Win"),
               T("При записи сочетания: включите и запишите сочетание заново – например, только левый Shift. "
                 "Выключено – годится любой"),
               "record_sides", false));
    std::vector<HotkeyEditor*> editors;
    for (const HotkeyAction& action : HotkeyActions())
    {
        HotkeyEditor* editor = nullptr;
        const char* key = action.key;
        wxStaticText* about = AddSettingsCard(m_page, m_column, T(action.title), T(action.description), [&](wxWindow* card) {
            return editor = new HotkeyEditor(card, m_edit.GetHotkeys(key), 2, sides->IsOn());
        }, true);
        m_doubleWaits.push_back({ about, T(action.description), [editor] { return editor->Value(); } });
        editor->onChange = [this, editor, key] {
            m_edit.SetHotkeys(key, editor->Value());
            RefreshDoubleWaits();
            Changed();
        };
        editor->sameAs = [this, key](const wxString& one) { return SameHotkey(one, key); };
        editors.push_back(editor);
        // The table of the transliteration (translit_table, the engine's Translit.h) - right under its action.
        if (strcmp(key, "hk_TranslitSelected") == 0)
        {
            const wxArrayString tableValues = { wxString(), wxString("wikipedia"), wxString("mosmetro"),
                                                wxString("passport") };
            const int table = tableValues.Index(m_edit.GetString("translit_table", wxString()));
            Choice(T("Таблица транслита"),
                   T("Для русского: обратимая возвращается в кириллицу без потерь; Википедия и метро – читаемо и без "
                     "апострофов; загранпаспорт – как пишет МВД. Украинский – всегда по официальной таблице"),
                   { T("Обратимая: Ob''yavlenie"), T("Как в Википедии: Obyavleniye"),
                     T("Как в московском метро: Obyavlenie"), T("Как в загранпаспорте: Obieiavlenie") },
                   table == wxNOT_FOUND ? 0 : table,
                   [this, tableValues](int i) { m_edit.SetString("translit_table", tableValues[i]); });
        }
    }
    sides->onChange = [this, sides, editors, save = sides->onChange] {
        save(); // record_sides, and Apply lights up
        for (HotkeyEditor* editor : editors)
            editor->SetSides(sides->IsOn());
        if (sides->IsOn())
            SetStatus(T("Запишите нужное сочетание заново: теперь левые и правые клавиши различаются"), false);
    };

    // How keys are pressed, below the hotkeys: the double press (the hotkeys "дважды"; the recording here counts by it
    // too) and the shortcuts of Windows that many presses of Shift open.
    NumberField* quick = nullptr;
    AddSettingsCard(m_page, m_column, T("Интервал двойного нажатия, мс"),
                    T("Два нажатия быстрее этого считаются двойным – для сочетаний «дважды». Обычно 250–350"),
                    [&](wxWindow* card) { return quick = new NumberField(card, m_edit.GetInt("quick_press_ms", 280)); });
    quick->onChange = [this, quick] {
        const int value = quick->Value();
        if (value > 0 && value <= 1000)
        {
            m_edit.SetInt("quick_press_ms", value);
            HotkeyEditor::s_doubleMs = (unsigned long)value;
            RefreshDoubleWaits();
            Changed();
        }
    };
    for (wxWindow* child : quick->GetChildren())
        if (wxTextCtrl* tc = wxDynamicCast(child, wxTextCtrl))
            tc->Bind(wxEVT_KILL_FOCUS, [this, tc](wxFocusEvent& e) {
                tc->ChangeValue(wxString::Format("%d", m_edit.GetInt("quick_press_ms", 280)));
                e.Skip();
            });
    Toggle(T("Отключить залипание клавиш"),
           T("Пять нажатий Shift и другие сочетания специальных возможностей Windows не будут открывать их окна"),
           "disableAccessebility", false);
    FinishPage();
}

wxString SettingsFrame::SameHotkey(const wxString& one, const char* except, int exceptLayout, int exceptCommand) const
{
    for (const HotkeyAction& action : HotkeyActions())
    {
        if (except && strcmp(action.key, except) == 0)
            continue;
        for (const wxString& other : SplitHotkeys(m_edit.GetHotkeys(action.key)))
            if (other.IsSameAs(one, false))
                return T("Так же назначено: «") + T(action.title) + T("»");
    }
    const auto& file = std::as_const(m_edit).Json();
    if (const auto lays = file.find("layouts_info"); lays != file.end() && lays->is_array())
        for (size_t i = 0; i < lays->size(); i++)
        {
            if ((int)i == exceptLayout || !(*lays)[i].is_object())
                continue;
            const wxString hk = FromUtf8((*lays)[i].value("hotkey", std::string()));
            for (const wxString& other : SplitHotkeys(hk))
                if (other.IsSameAs(one, false))
                    return T("Так же назначено: «") + LayoutName(FromUtf8((*lays)[i].value("layout", std::string()))) + T("»");
        }
    if (const auto cmds = file.find("run_programs"); cmds != file.end() && cmds->is_array())
        for (size_t i = 0; i < cmds->size(); i++)
        {
            if ((int)i == exceptCommand || !(*cmds)[i].is_object())
                continue;
            const wxString hk = FromUtf8((*cmds)[i].value("hotkey", std::string()));
            for (const wxString& other : SplitHotkeys(hk))
                if (other.IsSameAs(one, false))
                {
                    const bool snippet = (*cmds)[i].value("type", 0) == 1;
                    const wxString cmd = FromUtf8((*cmds)[i].value("cmd", std::string()));
                    wxString title = snippet ? T("Вставить текст") : T("Запустить приложение");
                    if (!cmd.empty())
                        title += ": " + (snippet ? cmd.Left(40) : wxFileName(cmd).GetFullName());
                    return T("Так же назначено: «") + title + T("»");
                }
        }
    return wxString();
}

// One key of a hotkey as the engine compares them (CHotKey::Compare, CompareKeys): "Shift" is either Shift, "LShift"
// only the left one.
bool SameKey(const wxString& a, const wxString& b)
{
    if (a == b)
        return true;
    for (const char* mod : { "Ctrl", "Shift", "Alt", "Win" })
    {
        const wxString left = wxString("L") + mod, right = wxString("R") + mod;
        if ((a == mod && (b == left || b == right)) || (b == mod && (a == left || a == right)))
            return true;
    }
    return false;
}

// The name of a command (run_programs) as its card shows it.
wxString CommandTitle(const nlohmann::json& command)
{
    const bool snippet = command.value("type", 0) == 1;
    const wxString cmd = FromUtf8(command.value("cmd", std::string()));
    wxString title = snippet ? T("Вставить текст") : T("Запустить приложение");
    if (!cmd.empty())
        title += ": " + (snippet ? cmd.Left(40) : wxFileName(cmd).GetFullName());
    return title;
}

// Two hotkeys on the same keys, in any order, "#up" and "#double" aside.
bool SameKeys(wxString a, wxString b)
{
    auto keys = [](wxString one) {
        one.Replace(" #up", "");
        one.Replace(" #double", "");
        std::vector<wxString> list;
        for (wxString part : wxSplit(one, '+'))
            if (!part.Trim(true).Trim(false).empty())
                list.push_back(part);
        return list;
    };
    std::vector<wxString> x = keys(a), y = keys(b);
    if (x.empty() || x.size() != y.size())
        return false;
    for (const wxString& k : x)
    {
        const auto it = std::find_if(y.begin(), y.end(), [&](const wxString& m) { return SameKey(k, m); });
        if (it == y.end())
            return false;
        y.erase(it);
    }
    return true;
}

wxString SettingsFrame::DoubleWait(const wxString& stored) const
{
    // The "twice" hotkeys the engine waits for - of the actions, the layouts and the commands (its All_hot_keys), with
    // their names, as the window has them now.
    std::vector<std::pair<wxString, wxString>> doubles; // hotkey, name
    auto add = [&doubles](const wxString& hotkeys, const wxString& name) {
        for (const wxString& one : SplitHotkeys(hotkeys))
            if (one.Contains("#double"))
                doubles.push_back({ one, name });
    };
    for (const HotkeyAction& action : HotkeyActions())
        add(m_edit.GetHotkeys(action.key), T(action.title));
    const nlohmann::json& file = std::as_const(m_edit).Json();
    if (const auto it = file.find("layouts_info"); it != file.end() && it->is_array())
        for (const auto& layout : *it)
            if (layout.is_object())
                add(FromUtf8(layout.value("hotkey", std::string())), LayoutName(FromUtf8(layout.value("layout", std::string()))));
    if (const auto it = file.find("run_programs"); it != file.end() && it->is_array())
        for (const auto& command : *it)
            if (command.is_object())
                add(FromUtf8(command.value("hotkey", std::string())), CommandTitle(command));
    // Which of them the single hotkeys of the card meet: each "twice" with its own names (two actions on LShift twice and
    // RShift twice are two keys, not one).
    std::vector<std::pair<wxString, wxArrayString>> found;
    size_t names = 0;
    for (const wxString& one : SplitHotkeys(stored))
    {
        if (one.Contains("#double"))
            continue;
        for (const auto& [other, name] : doubles)
        {
            if (!SameKeys(one, other))
                continue;
            const wxString twice = HotkeyDisplay(other);
            auto it = std::find_if(found.begin(), found.end(), [&twice](const auto& f) { return f.first == twice; });
            if (it == found.end())
                it = found.insert(found.end(), { twice, wxArrayString() });
            if (it->second.Index(name) == wxNOT_FOUND)
            {
                it->second.Add(name);
                names++;
            }
        }
    }
    if (found.empty())
        return wxString();
    wxString parts;
    for (const auto& [twice, list] : found)
    {
        wxString joined;
        for (const wxString& name : list)
            joined += (joined.empty() ? wxString() : T("», «")) + name;
        parts += (parts.empty() ? wxString() : wxString("; ")) + wxString::Format(T("«%s» есть у «%s»"), twice, joined);
    }
    const int ms = m_edit.GetInt("quick_press_ms", 280);
    return names == 1
        ? wxString::Format(T("Срабатывает на %d мс позже: ждёт, не нажмут ли второй раз, – %s. Смените то сочетание, и "
                             "задержки не будет"), ms, parts)
        : wxString::Format(T("Срабатывает на %d мс позже: ждёт, не нажмут ли второй раз, – %s. Смените те сочетания, и "
                             "задержки не будет"), ms, parts);
}

void SettingsFrame::RefreshDoubleWaits()
{
    for (DoubleWaitCard& card : m_doubleWaits)
    {
        const wxString note = DoubleWait(card.hotkeys());
        if (note == card.shown)
            continue;
        card.shown = note;
        const wxString text = card.about.empty() || note.empty() ? card.about + note : card.about + "\n" + note;
        // These cards have their control below (AddSettingsCard(..., true)): their text is wrapped wider, as the kit does
        // it for them (kDescriptionBelow in fluent_controls.cpp); SetCardDescription would wrap it at the narrow width.
        SetWrappedLabel(card.label, text, card.label->FromDIP(480));
        card.label->Show(!text.empty());
        card.label->GetParent()->Layout();
        // The card grows or shrinks: its page lays out again (it may be another page than the one being built).
        for (wxWindow* w = card.label; w; w = w->GetParent())
            if (wxScrolledWindow* page = wxDynamicCast(w, wxScrolledWindow))
            {
                page->Layout();
                page->FitInside();
                break;
            }
    }
}

