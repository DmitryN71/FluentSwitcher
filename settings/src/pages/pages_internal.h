#pragma once

#include "fs_version.h"
#include "../pages.h"

#include "../engine.h"
#include "../hotkeys.h"
#include "../icons.h"
#include "../textfield.h"
#include "../wordlist.h"

#include <wx/clipbrd.h>
#include <wx/datetime.h>
#include <wx/dcbuffer.h>
#include <wx/dir.h>
#include <wx/display.h>
#include <wx/ffile.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/tokenzr.h>
#include <wx/tooltip.h>
#include <wx/utils.h>
#include <wx/wupdlock.h>

#include "../../../src/Update.h"
#include "../../../src/UpdateInstall.h"
#include "../../../src/RulesFile.h"
#include "../../../src/CanElevate.h"
#include "../../../src/ConfigLock.h"
#include "../../../src/shared/WordNormalize.h"
#include "../../../src/libtools/utils/LetterIcons.h"

#include <map>
#include <set>
#include <thread>
#include <vector>

inline constexpr const char* kVersion = FS_VERSION;
inline constexpr const wchar_t* kReportMail = L"dmitry.novikov71+fluentswitcher@gmail.com";

// Cross-module helpers shared across settings/src/pages/*.cpp
void MergeEngineLearned(Config& edit, const Config& saved, const nlohmann::json& now);
void TakeEngineLearned(Config& edit, const Config& saved);
std::vector<wxString> LogFolders(const wxString& folder);
wxString JournalReport(const wxString& folder, const Config& config, int* errors);
wxString DeveloperReport(const wxString& folder, const wxString& configPath);
wxString SaveOnDesktop(const wxString& text);
bool OpenLetter(const wxString& path);
void ReportDialog(wxWindow* parent, const wxString& report);
bool WindowsSwitches(const wxString& hotkey);
void ActivateSearchHit(wxWindow* hit);
wxString LanguageName(unsigned langid);
wxString KeyboardId(unsigned layout);
wxString KeyboardName(const wxString& id);
wxString LayoutName(const wxString& hkl);
void HideCard(wxWindow* card);
void ShowCard(wxWindow* card);
wxString Folded(const wxString& text);
std::vector<wxString> QueryWords(const wxString& folded);
bool HasWord(const wxString& text, const wxString& word);
void KeepFocusInSight(wxScrolledWindow* page);
bool SameKey(const wxString& a, const wxString& b);
wxString CommandTitle(const nlohmann::json& command);
bool SameKeys(wxString a, wxString b);

// The details of a card as the tooltip of its title, where the "i" is (WithTip); `inCard` - anything on the card: its
// control or its description. Not over the whole card: it popped up whenever the mouse rested on the card on its way
// elsewhere, and lay over the cards below for half a minute (Дмитрий: the tooltip of "Переключать всегда" over the
// journal's card). The mouse leaves the title - the tooltip goes at once.
inline void CardTip(wxWindow* inCard, const wxString& tip)
{
    wxWindow* card = inCard;
    while (card && !dynamic_cast<Card*>(card))
        card = card->GetParent();
    if (!card || card->GetChildren().empty())
        return;
    wxWindow* title = card->GetChildren().front(); // AddSettingsCard makes the title first
    title->SetToolTip(tip);
    title->Bind(wxEVT_LEAVE_WINDOW, [](wxMouseEvent& e) {
        wxToolTip::Enable(false); // hides the one shown
        wxToolTip::Enable(true);
        e.Skip();
    });
}

// A title that has details in its tooltip: with the "i" in a circle after it.
inline wxString WithTip(const wxString& title)
{
    return title + wxString::FromUTF8(" \u24D8");
}

// The words of a list in the file; `defaults` while the file has none (the engine's own defaults, Settings.h).
inline wxArrayString JsonWords(const nlohmann::json& file, const char* key, const wxArrayString& defaults)
{
    const auto it = file.find(key);
    if (it == file.end())
        return defaults;
    wxArrayString list;
    if (it->is_array())
        for (const auto& w : *it)
            if (w.is_string())
                list.Add(wxString::FromUTF8(w.get<std::string>()));
    return list;
}

// The words of a list that the engine added itself ("learned": { list: [...] }, Settings.h).
inline wxArrayString LearnedWords(const nlohmann::json& file, const char* key)
{
    const auto all = file.find("learned");
    if (all == file.end() || !all->is_object())
        return wxArrayString();
    return JsonWords(*all, key, wxArrayString());
}

// The layouts that take part in the switch (layouts_info, as the engine saved them: 0xFFFFFFFFF0080419 is a 64-bit
// HKL as it is), for the other forms of the words; while the engine has not filled the list - the layouts of Windows.
inline std::vector<HKL> SwitchLayouts(const Config& config)
{
    std::vector<HKL> layouts;
    const nlohmann::json& file = config.Json();
    const auto list = file.find("layouts_info");
    if (list != file.end() && list->is_array())
        for (const auto& layout : *list)
        {
            unsigned long long value = 0;
            if (layout.is_object() && layout.value("enabled", true) && layout.contains("layout") &&
                layout["layout"].is_string() && FromUtf8(layout["layout"].get<std::string>()).ToULongLong(&value, 16))
                layouts.push_back((HKL)(UINT_PTR)value);
        }
    if (layouts.size() < 2)
    {
        HKL all[32];
        const int n = GetKeyboardLayoutList(32, all);
        layouts.assign(all, all + wxMax(n, 0));
    }
    return layouts;
}

inline wxString WordCountText(const wxString& about, WordKind kind, size_t n)
{
    return about + "\n" + WordListCount(kind, n);
}

