#include "pages_internal.h"
#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")

wxString LanguageName(unsigned langid)
{
    wchar_t locale[LOCALE_NAME_MAX_LENGTH] = {};
    if (!LCIDToLocaleName(MAKELCID(langid, SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0))
        return wxString();
    wchar_t name[256] = {};
    if (!GetLocaleInfoEx(locale, LOCALE_SNATIVEDISPLAYNAME, name, 256))
        return wxString(locale);
    CharUpperBuffW(name, 1); // wxString::Upper left "русский" as it was: the C library's towupper knows Latin only
    return wxString(name);
}

const wchar_t* const kKeyboardLayouts = L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layouts";

// The keyboard of a layout as the registry names it: "00000409", "00010419". The high word of the layout is the
// keyboard: a language's own ("0409", "0419"), an IME's (E...: the whole layout is its name) or, with F in front, the
// "Layout Id" of a variant - Dvorak, the typewriter, the layouts made in Microsoft Keyboard Layout Creator (Birman's).
// Empty - not found.
wxString KeyboardId(unsigned layout)
{
    const unsigned keyboard = HIWORD(layout);
    if ((keyboard & 0xF000) == 0xE000)
        return wxString::Format("%08X", layout);
    if ((keyboard & 0xF000) != 0xF000)
        return wxString::Format("%08X", keyboard);
    HKEY all = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kKeyboardLayouts, 0, KEY_READ, &all) != ERROR_SUCCESS)
        return wxString();
    const wxString id = wxString::Format("%04X", keyboard & 0x0FFF);
    wxString found;
    wchar_t name[256];
    for (DWORD i = 0; found.empty(); i++)
    {
        DWORD length = 256;
        if (RegEnumKeyExW(all, i, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;
        wchar_t value[32] = {};
        DWORD size = sizeof(value);
        if (RegGetValueW(all, name, L"Layout Id", RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS &&
            id.IsSameAs(value, false)) // "001A" and "00a8" both occur
            found = name;
    }
    RegCloseKey(all);
    return found;
}

// "США", "Русская (машинопись)": a keyboard by the name Windows shows, in the language of Windows. Empty - not found.
wxString KeyboardName(const wxString& id)
{
    HKEY key = nullptr;
    if (id.empty() || RegOpenKeyExW(HKEY_LOCAL_MACHINE, (wxString(kKeyboardLayouts) + "\\" + id).wc_str(), 0, KEY_READ,
                                    &key) != ERROR_SUCCESS)
        return wxString();
    // "@%SystemRoot%\system32\input.dll,-5056" - the name in the language of Windows; RegLoadMUIStringW does not find
    // it there (ERROR_FILE_NOT_FOUND), SHLoadIndirectString does. "Layout Text" - in English.
    wchar_t source[MAX_PATH] = {}, name[256] = {};
    DWORD size = sizeof(source);
    wxString found;
    if (RegGetValueW(key, nullptr, L"Layout Display Name", RRF_RT_REG_SZ, nullptr, source, &size) == ERROR_SUCCESS &&
        SUCCEEDED(SHLoadIndirectString(source, name, 256, nullptr)))
        found = name;
    size = sizeof(name);
    if (found.empty() && RegGetValueW(key, nullptr, L"Layout Text", RRF_RT_REG_SZ, nullptr, name, &size) == ERROR_SUCCESS)
        found = name;
    RegCloseKey(key);
    return found;
}

// The title of a layout's card: its language, and when its keyboard is not the language's own, the keyboard too -
// "English (United States) – США (Дворак)": two layouts of one language differ. A language Windows has no name for -
// the keyboard alone. 64-bit Windows widens a layout with the high bit set: the engine saves F0080419 (a variant) as
// 0xFFFFFFFFF0080419, and only the low half counts (read as 32 bits, it did not fit and showed as that number).
wxString LayoutName(const wxString& hkl)
{
    unsigned long long value = 0;
    if (!hkl.ToULongLong(&value, 16))
        return hkl;
    const unsigned layout = unsigned(value);
    const wxString language = LanguageName(LOWORD(layout));
    const wxString keyboard = KeyboardId(layout);
    if (!language.empty() && keyboard == wxString::Format("%08X", (unsigned)LOWORD(layout)))
        return language;
    const wxString name = KeyboardName(keyboard);
    if (language.empty())
        return name.empty() ? hkl : name;
    return name.empty() ? language : language + wxString::FromUTF8(" – ") + name;
}


namespace
{
// The badge with a layout's letters as the flag at the cursor shows it (the engine's LetterIcons.h), in a colour of the list
// (BadgeColor.h). Drawn point for point: a bitmap given to wxStaticBitmap would be stretched on a screen with a bigger scale.
class BadgeSample : public wxPanel
{
public:
    BadgeSample(wxWindow* parent, const std::wstring& letters) : wxPanel(parent), m_letters(letters)
    {
        SetBackgroundColour(parent->GetBackgroundColour());
        SetMinSize(FromDIP(wxSize(kWidth, kWidth * 3 / 4)));
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
            wxPaintDC dc(this);
            if (m_bitmap.IsOk())
                dc.DrawBitmap(m_bitmap, 0, (GetClientSize().y - m_bitmap.GetHeight()) / 2, true);
        });
    }
    // value: as in the file ("", "windows", "#rrggbb").
    void SetColour(const std::string& value)
    {
        const int w = FromDIP(kWidth);
        const LetterIcons::Picture pic = LetterIcons::Render(m_letters, w, (int)std::lround(w * 0.75),
                                                             LetterIcons::Style::Badge, true, false, BadgeColor::Resolve(value));
        m_bitmap = wxBitmap();
        if (!pic.rgba.empty())
        {
            wxImage image(pic.width, pic.height);
            image.InitAlpha();
            unsigned char* rgb = image.GetData();
            unsigned char* alpha = image.GetAlpha();
            for (int p = 0; p < pic.width * pic.height; p++)
            {
                rgb[p * 3] = pic.rgba[p * 4];
                rgb[p * 3 + 1] = pic.rgba[p * 4 + 1];
                rgb[p * 3 + 2] = pic.rgba[p * 4 + 2];
                alpha[p] = pic.rgba[p * 4 + 3];
            }
            m_bitmap = wxBitmap(image);
        }
        Refresh();
    }

private:
    static const int kWidth = 24; // DIPs, a bit bigger than the flag's usual 20
    std::wstring m_letters;
    wxBitmap m_bitmap;
};

// The letters of a layout ("0x...419" -> "RU"), as the engine names it (Utils::GetNameForHKL_simple, LetterIcons::Text).
std::wstring LayoutLetters(const wxString& hkl)
{
    unsigned long long value = 0;
    wchar_t locale[LOCALE_NAME_MAX_LENGTH] = {};
    if (!hkl.ToULongLong(&value, 16) || !LCIDToLocaleName(LOWORD(unsigned(value)), locale, LOCALE_NAME_MAX_LENGTH, 0))
        return L"?";
    return LetterIcons::Text(locale);
}
} // namespace

wxWindow* SettingsFrame::BadgeColors()
{
    // The forum's vote on https://dmitryn71.github.io/FluentSwitcher/badges/ (28.10.2026): most for "a colour of its own
    // for each language"; "as now" stays the first and the default (Maz). The list: the palette of the engine
    // (BadgeColor::kPalette), Windows' accent, and "Свой цвет…" - the grid of Windows' colours, as FluentClipper's accent.
    static const nlohmann::json kNoLayouts = nlohmann::json::array();
    const auto& file = std::as_const(m_edit).Json();
    const auto found = file.find("layouts_info");
    const nlohmann::json& layouts = found != file.end() && found->is_array() ? *found : kNoLayouts;
    const wxArrayString names = { T("Тёмная"), T("Серая"), T("Светлая"), T("Синяя"), T("Красная"), T("Жёлтая"),
                                  T("Зелёная"), T("Фиолетовая"), T("Цвет Windows"), T("Свой цвет…") };
    const int palette = (int)std::size(BadgeColor::kPalette), windows = palette, own = palette + 1;
    auto colour = [](uint32_t rgb) { return wxColour(rgb >> 16 & 0xff, rgb >> 8 & 0xff, rgb & 0xff); };

    wxPanel* rows = nullptr;
    AddSettingsCard(m_page, m_column, T("Цвет плашки с буквами"),
                    T("Когда раскладка показана буквами – в трее, у текстового курсора или на указателе мыши: у каждой "
                      "раскладки свой цвет. Буквы – белые или тёмные, какие на этом цвете виднее. В трее тёмная – "
                      "буквы без плашки"),
                    [&](wxWindow* card) {
        rows = new wxPanel(card);
        rows->SetBackgroundColour(card->GetBackgroundColour());
        wxFlexGridSizer* grid = new wxFlexGridSizer(3, card->FromDIP(8), card->FromDIP(12));
        grid->AddGrowableCol(1);
        for (size_t i = 0; i < layouts.size(); i++)
        {
            if (!layouts[i].is_object())
                continue;
            const wxString hkl = FromUtf8(layouts[i].value("layout", std::string()));
            const std::string value = layouts[i].value("badge", std::string());
            // What the file has: an item of the palette (any case of the letters), Windows' accent or a colour of one's
            // own; something else - the dark one, as the engine reads it.
            auto ownColour = std::make_shared<std::string>();
            int selection = 0;
            uint32_t rgb = 0;
            if (value == BadgeColor::kWindows)
                selection = windows;
            else if (BadgeColor::Parse(value, rgb))
            {
                selection = own;
                for (int k = 1; k < palette; k++)
                    if (BadgeColor::kPalette[k].rgb == rgb)
                        selection = k;
                if (selection == own)
                    *ownColour = wxString(value).Lower().ToStdString();
            }
            auto shown = std::make_shared<int>(selection); // the item before "Свой цвет…" was picked

            BadgeSample* sample = new BadgeSample(rows, LayoutLetters(hkl));
            sample->SetColour(value);
            FluentChoice* choice = new FluentChoice(rows, names, selection);
            auto swatches = [=] {
                std::vector<wxColour> dots;
                for (const BadgeColor::Entry& e : BadgeColor::kPalette)
                    dots.push_back(colour(e.rgb));
                dots.push_back(colour(BadgeColor::Resolve(BadgeColor::kWindows)));
                dots.push_back(ownColour->empty() ? wxColour() : colour(BadgeColor::Resolve(*ownColour)));
                choice->SetSwatches(dots);
            };
            swatches();
            auto save = [this, i, sample](const std::string& badge) {
                m_edit.Json()["layouts_info"][i]["badge"] = badge;
                sample->SetColour(badge);
                Changed();
            };
            // "Свой цвет…": the grid under the list. Closed with no colour picked - the list goes back to what it was.
            auto pick = [this, choice, ownColour, shown, swatches, save, own] {
                ColourGrid* colours = new ColourGrid(this, ownColour->empty() ? wxColour()
                                                                              : wxColour(wxString(*ownColour)));
                colours->onPick = [=](const wxColour& c) {
                    *ownColour = c.GetAsString(wxC2S_HTML_SYNTAX).Lower().ToStdString();
                    *shown = own;
                    swatches();
                    save(*ownColour);
                };
                colours->onClosed = [this, choice, shown] {
                    m_gridKey = nullptr; // the grid goes right after
                    choice->SetPopupKeys(nullptr);
                    choice->SetSelection(*shown);
                };
                // The focus stays where it was (a popup takes none): the keys go to the grid from there.
                m_gridKey = [colours](int key) { return colours->Key(key); };
                choice->SetPopupKeys(m_gridKey);
                // Under the list, its right edge at the list's right edge; on the screen.
                const wxSize size = colours->GetSize();
                wxPoint pos = choice->ClientToScreen(wxPoint(choice->GetSize().x - size.x, choice->GetSize().y + FromDIP(4)));
                const wxRect area = wxDisplay(choice).GetClientArea();
                pos.x = wxMax(area.x, wxMin(pos.x, area.GetRight() - size.x));
                if (pos.y + size.y > area.GetBottom()) // no room below: above
                    pos.y = choice->ClientToScreen(wxPoint(0, 0)).y - size.y - FromDIP(4);
                colours->OpenAt(pos);
            };
            choice->onChange = [this, choice, shown, save, pick, windows, own] {
                const int item = choice->GetSelection();
                if (item == own)
                    return CallAfter(pick); // once the list is gone
                *shown = item;
                save(item == windows ? std::string(BadgeColor::kWindows) : std::string(BadgeColor::kPalette[item].key));
            };
            choice->onReselect = [pick, own](int item) {
                if (item == own)
                    pick();
            };

            grid->Add(sample, 0, wxALIGN_CENTER_VERTICAL);
            grid->Add(FluentText(rows, LayoutName(hkl), 10, g.text), 0, wxALIGN_CENTER_VERTICAL);
            grid->Add(choice, 0, wxALIGN_CENTER_VERTICAL);
        }
        rows->SetSizer(grid);
        return rows;
    }, true);
    m_searchExtra[rows->GetParent()] = wxJoin(names, ' ', '\0');
    return rows;
}

void SettingsFrame::PaleBadgeColors()
{
    // As FlagLook and the engine read the looks: the flag on the mouse pointer without a look of its own - as the flag
    // at the cursor, that one without its own - as the tray icon.
    if (!m_badgeColors)
        return;
    const auto letters = [](const wxString& look) { return look == "Letters" || look == "LettersFramed"; };
    const wxString traySet = m_edit.GetString("flagsSet", "Flagpack");
    const wxString caretSet = m_edit.GetString("caret_flag_set", traySet);
    const wxString mouseSet = m_edit.GetString("mouse_flag_set", wxString());
    const bool tray = m_edit.GetBool("tray_icon", true) && letters(traySet);
    const bool caret = m_edit.GetInt("caret_flag", 1) != 0 && letters(caretSet);
    const bool mouse = m_edit.GetInt("mouse_flag", 0) != 0 && letters(mouseSet.empty() ? caretSet : mouseSet);
    EnableSettingsCard(m_badgeColors->GetParent(), tray || caret || mouse);
}

