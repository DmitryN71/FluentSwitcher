#include "pages_internal.h"

void MergeEngineLearned(Config& edit, const Config& saved, const nlohmann::json& now)
{
    const nlohmann::json& before = saved.Json();
    nlohmann::json& out = edit.Json();
    auto sameWord = [](const nlohmann::json& a, const nlohmann::json& b) {
        if (a.is_string() && b.is_string())
            return AutoSwitch::Lower(FromUtf8(a.get<std::string>()).ToStdWstring()) ==
                   AutoSwitch::Lower(FromUtf8(b.get<std::string>()).ToStdWstring());
        return a == b;
    };
    auto findWord = [&](const nlohmann::json& arr, const nlohmann::json& word) {
        return std::find_if(arr.begin(), arr.end(), [&](const nlohmann::json& x) { return sameWord(x, word); });
    };
    for (const char* key : { "autoswitch_exceptions", "autoswitch_force", "two_caps_exceptions" })
    {
        const auto d = now.find(key);
        if (d == now.end() || !d->is_array())
            continue;
        if (!out.contains(key) || !out[key].is_array())
        {
            out[key] = *d; // the window did not touch it: as the engine has it
            continue;
        }
        const auto b = before.find(key);
        for (const auto& word : *d)
        {
            const bool known = b != before.end() && b->is_array() && findWord(*b, word) != b->end();
            if (!known && findWord(out[key], word) == out[key].end())
                out[key].push_back(word);
        }
        // And the words the engine took back since (the fix undone right after the third one, gui2 uncount): there when
        // the window read the file, not on the disk any more - out of what it writes too.
        if (b != before.end() && b->is_array())
            for (const auto& word : *b)
                if (findWord(*d, word) == d->end())
                {
                    auto& list = out[key];
                    if (const auto it = findWord(list, word); it != list.end())
                        list.erase(it);
                }
    }
    // And on / off kept for the next start ("enabled": Win+F8, the menu, the switch here - the engine writes it),
    // plus layouts_away (the engine manages removed Windows layouts; the settings window never edits it).
    for (const char* key : { "autoswitch_undo", "autoswitch_fix", "two_caps_undo", "enabled", "layouts_away" })
    {
        const auto d = now.find(key);
        if (d != now.end())
            out[key] = *d;
        else
            out.erase(key);
    }
    // Newly discovered Windows layouts in layouts_info: merge entries added by the engine while this window was open.
    if (const auto d = now.find("layouts_info"); d != now.end() && d->is_array())
    {
        auto hasLayout = [](const nlohmann::json& arr, const std::string& hkl) {
            for (const auto& item : arr)
                if (item.is_object() && item.value("layout", std::string()) == hkl)
                    return true;
            return false;
        };
        const auto b = before.find("layouts_info");
        if (!out.contains("layouts_info") || !out["layouts_info"].is_array())
        {
            out["layouts_info"] = *d;
        }
        else
        {
            for (const auto& item : *d)
            {
                if (!item.is_object())
                    continue;
                const std::string hkl = item.value("layout", std::string());
                if (hkl.empty())
                    continue;
                const bool wasKnown = b != before.end() && b->is_array() && hasLayout(*b, hkl);
                if (!wasKnown && !hasLayout(out["layouts_info"], hkl))
                    out["layouts_info"].push_back(item);
            }
        }
    }
    // The automatic switch on / off: the engine writes it too (the tray menu, its hotkey) - as on the disk, unless it was
    // changed here (review 11.10.2026: an unrelated Apply wrote the window's old value back, and it came back on).
    for (const char* key : { "autoswitch" })
    {
        const auto d = now.find(key), b = before.find(key);
        const auto o = std::as_const(out).find(key);
        const bool here = (o == out.cend()) != (b == before.end()) || (o != out.cend() && *o != *b);
        if (here)
            continue;
        if (d != now.end())
            out[key] = *d;
        else
            out.erase(key);
    }
    // The words the engine learned ("выучено" in the lists), as it has them: those still in the lists, and not the ones
    // removed here and added again by hand (the window had the mark, it has not now).
    auto marks = [](const nlohmann::json& json, const char* key) {
        const auto all = json.find("learned");
        if (all == json.end() || !all->is_object() || !all->contains(key) || !(*all)[key].is_array())
            return nlohmann::json::array();
        return (*all)[key];
    };
    auto has = [&](const nlohmann::json& list, const nlohmann::json& word) {
        return list.is_array() && findWord(list, word) != list.end();
    };
    nlohmann::json learned = nlohmann::json::object();
    for (const char* key : { "autoswitch_exceptions", "autoswitch_force", "two_caps_exceptions" })
    {
        const nlohmann::json engine = marks(now, key), was = marks(before, key), is = marks(out, key);
        for (const auto& word : engine)
            if (out.contains(key) && has(out[key], word) && (has(is, word) || !has(was, word)))
                learned[key].push_back(word);
    }
    if (learned.empty())
        out.erase("learned");
    else
        out["learned"] = learned;
}

void TakeEngineLearned(Config& edit, const Config& saved)
{
    Config disk;
    wxString error;
    if (disk.Load(edit.Path(), &error))
        MergeEngineLearned(edit, saved, std::as_const(disk).Json());
}

// ----- The report for the forum: the errors of the journal of the automatic switch -----
// The program sends nothing: the report is a text the user sees, edits and copies into a post (the beta testers' way to
// tell what the switch got wrong, forum/beta-invite.txt).

// "Windows 11 Pro 25H2 (26220)".

void SettingsFrame::WordList(const char* key, WordKind kind, const wxString& title, const wxString& about,
                             const wxString& help, const wxString& tip, const wxArrayString& defaults)
{
    const nlohmann::json& now = std::as_const(m_edit).Json();
    wxStaticText* label = AddSettingsCard(
        m_page, m_column, WithTip(title), WordCountText(about, kind, JsonWords(now, key, defaults).size()),
        [this, key, kind, title, help, defaults](wxWindow* card) {
            FluentButton* edit = new FluentButton(card, wxID_ANY, T("Изменить…"));
            edit->Bind(wxEVT_BUTTON, [this, key, kind, title, help, defaults](wxCommandEvent&) {
                TakeLearnedNow();
                const Config base = m_saved; // the engine's lists when the window opens
                const nlohmann::json& file = std::as_const(m_edit).Json();
                WordListWords list{ JsonWords(file, key, defaults), LearnedWords(file, key) };
                const wxArrayString was = list.words;
                if (!EditWordList(this, kind, title, help, SwitchLayouts(m_edit), &list))
                    return;
                // The engine changed the lists while the window was open (learned a word, moved one between the lists),
                // and the window's copy would undo it: taken (the frame's activation on "Готово" has mostly taken it
                // already - wx/msw - not always), the window's list written, and then what the engine did since the window
                // opened - over it again, as Apply takes it (MergeEngineLearned: the window's own additions and removals
                // stay).
                TakeLearnedNow();
                nlohmann::json words = nlohmann::json::array(), learned = nlohmann::json::array();
                for (const wxString& w : list.words)
                    words.push_back(w.utf8_string());
                for (const wxString& w : list.learned)
                    learned.push_back(w.utf8_string());
                nlohmann::json& out = m_edit.Json();
                out[key] = words;
                // "learned" only while it has marks: the file stays as it was when the window changed nothing in it.
                if (!learned.empty())
                    out["learned"][key] = learned;
                else if (out.contains("learned") && out["learned"].is_object())
                {
                    out["learned"].erase(key);
                    if (out["learned"].empty())
                        out.erase("learned");
                }
                MergeEngineLearned(m_edit, base, std::as_const(m_saved).Json());
                const wxString left = LeaveOtherList(kind, was, list.words);
                Changed();
                RefillWordLists();
                if (!left.empty())
                    SetStatus(left, false);
            });
            return edit;
        });
    CardTip(label, tip);
    m_wordLists.push_back({ key, kind, defaults, about, label });
}

namespace
{
// The engine's "one word - one list" for the words of the lists (AutoSwitch::Covers): an exception stands in the way of an
// entry of "Переключать всегда" when it lets the entry through in none of the layouts it is typed in (OtherForms; and as
// it is - the same word in both lists). "ещё" and "to" can stay together: "ещё" in the other layout is "to`", and "ещ" is
// still switched to "to". The forms of each entry are made once (OtherForms asks the keyboard for every letter).
class Covering
{
public:
    explicit Covering(std::vector<HKL> layouts) : m_layouts(std::move(layouts)) {}

    bool operator()(const wxString& exception, const wxString& entry)
    {
        auto [it, fresh] = m_keys.try_emplace(entry);
        if (fresh)
        {
            it->second.push_back(entry.ToStdWstring());
            for (const wxString& form : OtherForms(entry, m_layouts))
                it->second.push_back(form.ToStdWstring());
        }
        const std::wstring x = exception.ToStdWstring(), f = entry.ToStdWstring();
        for (const std::wstring& keys : it->second)
            if (AutoSwitch::Covers(x, f, keys))
                return true;
        return false;
    }

private:
    std::vector<HKL> m_layouts;
    std::map<wxString, std::vector<std::wstring>> m_keys;
};

// «a», «b» - for the line at the bottom of the window.
wxString QuotedWords(const wxArrayString& words)
{
    wxString text;
    for (const wxString& w : words)
        text += (text.empty() ? wxString() : wxString(", ")) + wxString::Format(T("«%s»"), w);
    return text;
}
} // namespace

wxArrayString SettingsFrame::DefaultsOf(const char* key) const
{
    for (const WordListOnPage& list : m_wordLists)
        if (std::string_view(list.key) == key)
            return list.defaults;
    return wxArrayString();
}

void SettingsFrame::DropWords(const char* key, const wxArrayString& words)
{
    nlohmann::json& out = m_edit.Json();
    nlohmann::json kept = nlohmann::json::array();
    for (const wxString& w : JsonWords(out, key, DefaultsOf(key)))
        if (words.Index(w) == wxNOT_FOUND)
            kept.push_back(w.utf8_string());
    out[key] = kept;
    if (!out.contains("learned") || !out["learned"].is_object() || !out["learned"].contains(key) ||
        !out["learned"][key].is_array())
        return;
    nlohmann::json marks = nlohmann::json::array();
    for (const auto& m : out["learned"][key])
        if (!m.is_string() || words.Index(wxString::FromUTF8(m.get<std::string>())) == wxNOT_FOUND)
            marks.push_back(m);
    if (!marks.empty())
        out["learned"][key] = marks;
    else
    {
        out["learned"].erase(key);
        if (out["learned"].empty())
            out.erase("learned");
    }
}

// One word - one list (WinnyS on the forum, 26.10.2026: a word in both "Не переключать" and "Переключать всегда" - which
// wins? "Не переключать", and the other one was dead): a word just added to one of the two takes out of the other what
// stands in its way, as the engine decides it (Covering): "см" added to "Не переключать" takes "cv" out of "Переключать
// всегда", "cv" added there takes "см" out of "Не переключать". `was`, `now` - the list before and after its window (the
// window's own: a word the engine added meanwhile has done this by itself, gui2 WM_AutoSwitchLearn). Returns the line for
// the bottom of the window, or nothing.
wxString SettingsFrame::LeaveOtherList(WordKind kind, const wxArrayString& was, const wxArrayString& now)
{
    if (kind != WordKind::Never && kind != WordKind::Always)
        return wxString();
    const bool never = kind == WordKind::Never;
    const char* otherKey = never ? "autoswitch_force" : "autoswitch_exceptions";
    std::set<std::wstring> before;
    for (const wxString& w : was)
        before.insert(AutoSwitch::Lower(w.ToStdWstring()));
    wxArrayString added;
    for (const wxString& w : now)
        if (!before.contains(AutoSwitch::Lower(w.ToStdWstring())))
            added.Add(w);
    if (added.empty())
        return wxString();
    Covering covers(SwitchLayouts(m_edit));
    wxArrayString removed;
    for (const wxString& o : JsonWords(std::as_const(m_edit).Json(), otherKey, DefaultsOf(otherKey)))
        for (const wxString& w : added)
            if (never ? covers(w, o) : covers(o, w))
            {
                removed.Add(o);
                break;
            }
    if (removed.empty())
        return wxString();
    DropWords(otherKey, removed);
    return wxString::Format(T("Убрано из «%s»: %s"), never ? T("Переключать всегда") : T("Не переключать"),
                            QuotedWords(removed));
}

// One word - one list in the lists as they are (1.5.18 learned words into both; the file edited by hand; the engine
// learned an entry while this window held an exception not saved yet): an entry of "Переключать всегда" that a word of "Не
// переключать" covers was never switched - the exception wins (the engine's rule) - and goes, which changes nothing in the
// switch. Returns the line for the bottom of the window, or nothing.
wxString SettingsFrame::DropCoveredForced()
{
    const nlohmann::json& file = std::as_const(m_edit).Json();
    const wxArrayString never = JsonWords(file, "autoswitch_exceptions", DefaultsOf("autoswitch_exceptions"));
    if (never.empty())
        return wxString();
    Covering covers(SwitchLayouts(m_edit));
    wxArrayString dead;
    for (const wxString& f : JsonWords(file, "autoswitch_force", DefaultsOf("autoswitch_force")))
        for (const wxString& x : never)
            if (covers(x, f))
            {
                dead.Add(f);
                break;
            }
    if (dead.empty())
        return wxString();
    DropWords("autoswitch_force", dead);
    return wxString::Format(T("Убрано из «Переключать всегда» – эти слова есть в «Не переключать» и так не переключались: %s"),
                            QuotedWords(dead));
}

// A word put into "Не переключать" or "Переключать всегда" or taken out of them starts its count of switch-backs over
// (review of 1.5.19: two switch-backs from long ago, and one more by mistake put the word into "Не переключать" and took the
// user's own entry out of "Переключать всегда" with it). The count is kept by the word as typed: the word's own and those
// of its forms in the other layouts go. `saved` - the lists before. (The engine takes the counts from the file on the
// reload after Apply.)
void SettingsFrame::RestartMovedCounts(const Config& saved)
{
    nlohmann::json& out = m_edit.Json();
    const auto undo = out.find("autoswitch_undo");
    const auto fix = out.find("autoswitch_fix");
    const bool hasUndo = undo != out.end() && undo->is_object() && !undo->empty();
    const bool hasFix = fix != out.end() && fix->is_object() && !fix->empty();
    if (!hasUndo && !hasFix)
        return;
    const std::vector<HKL> layouts = SwitchLayouts(m_edit);
    auto hasWord = [](const wxArrayString& list, const wxString& w) {
        const std::wstring lw = AutoSwitch::Lower(w.ToStdWstring());
        for (const wxString& x : list)
            if (AutoSwitch::Lower(x.ToStdWstring()) == lw)
                return true;
        return false;
    };
    for (const char* key : { "autoswitch_exceptions", "autoswitch_force" })
    {
        const wxArrayString defaults = DefaultsOf(key);
        const wxArrayString before = JsonWords(saved.Json(), key, defaults), after = JsonWords(out, key, defaults);
        auto restart = [&](const wxArrayString& from, const wxArrayString& to) {
            for (const wxString& w : from)
            {
                if (hasWord(to, w))
                    continue;
                wxArrayString forms = OtherForms(w, layouts);
                forms.Add(w);
                for (const wxString& form : forms)
                {
                    const std::wstring core = AutoSwitch::Lower(AutoSwitch::Letters(form.ToStdWstring()).core);
                    const std::string utf8 = wxString(core).utf8_string();
                    if (hasUndo)
                        undo->erase(utf8);
                    if (hasFix)
                        fix->erase(utf8);
                }
            }
        };
        restart(before, after);
        restart(after, before);
    }
}

// Forum, WinnyS, 11.10.2026: a note said a word went into "Переключать всегда", and the open window did not show it - it
// had read the lists before. Taken like Apply takes them (TakeEngineLearned), into m_saved too: Apply stays grey.
void SettingsFrame::TakeLearnedNow()
{
    if (!m_canSave || !wxFileExists(m_saved.Path()))
        return;
    Config disk;
    wxString error;
    {
        ConfigLock lock;
        if (!disk.Load(m_saved.Path(), &error))
            return;
    }
    const nlohmann::json& now = std::as_const(disk).Json();
    const Config read = m_saved;
    MergeEngineLearned(m_saved, read, now);
    MergeEngineLearned(m_edit, read, now);
    if (m_autoswitchToggle)
    {
        m_autoswitchToggle->SetOn(m_edit.GetBool("autoswitch", false));
        if (m_refreshAutoSwitchDim)
            m_refreshAutoSwitchDim();
    }
    RefillWordLists();
}

void SettingsFrame::RefillWordLists()
{
    const nlohmann::json& file = std::as_const(m_edit).Json();
    for (const WordListOnPage& list : m_wordLists)
        SetCardDescription(list.label, WordCountText(list.about, list.kind, JsonWords(file, list.key, list.defaults).size()));
}

