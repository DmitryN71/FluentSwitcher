#include "pages_internal.h"

void SettingsFrame::BuildIndicators()
{
    // How the layout is shown - in one section (Dmitry, 29.10.2026: "я чувствую себя неуютно, когда флаги разбросаны по
    // разным разделам... раздел назовём Layout Indicators и туда эти все настройки перенесём"): the tray icon, the flag at
    // the text cursor, the flag on the mouse pointer, and what they share. Before - "Значок в трее", "Флаг у курсора" and
    // two rows on "Раскладки". Groups (gutasiho on the forum, 29.10.2026): the page is full, and the shared rows among the
    // cursor's ones looked like a heading for the rows under them.
    Section(kIconFlags, T("Индикаторы раскладки"));

    // The icon in the notification area, by the clock (the engine's TrayIcon.h): whether it shows, which, its clicks.
    // Apart from the flag at the text cursor since 07.10.2026 (forum: hiding the tray icon hid that flag too).
    Group(T("В трее"));
    ToggleSwitch* shown = nullptr;
    AddSettingsCard(m_page, m_column, T("Показывать значок в трее"),
                    T("В трее (области уведомлений Windows): раскладка, меню и уведомления FluentSwitcher. Без значка "
                      "настройки открывает сочетание «Открыть настройки»"),
                    [&](wxWindow* card) {
                        return shown = new ToggleSwitch(card, m_edit.GetBool("tray_icon", true) &&
                                                                  m_edit.GetString("flagsSet", "") != "Nothing");
                    });
    FluentChoice* look = static_cast<FluentChoice*>(
        FlagLook(T("Вид значка"), T("Флаг раскладки, её буквы или значок FluentSwitcher"), "flagsSet", true));
    look->onChange = [this, save = look->onChange] {
        save(); // the setting, and Apply lights up
        PaleBadgeColors();
    };
    // Clicks on the icon (tray_click, tray_double_click).
    const wxArrayString clickValues = { wxString(), wxString("menu"), wxString("next_layout"), wxString("toggle"),
                                        wxString("settings") };
    const wxArrayString clickNames = { T("Ничего"), T("Меню"), T("Следующая раскладка"), T("Включить / выключить"),
                                       T("Открыть настройки") };
    auto clickIndex = [this, &clickValues](const char* key, const char* byDefault) {
        const int i = clickValues.Index(m_edit.GetString(key, byDefault));
        return i == wxNOT_FOUND ? clickValues.Index(byDefault) : i;
    };
    wxWindow* trayClick = Choice(T("Клик по значку"),
           T("«Следующая раскладка» – у окна, где вы печатали, и курсор остаётся там. Если назначен и двойной "
             "клик, одиночный срабатывает чуть позже: ждёт, не будет ли второго"),
           clickNames, clickIndex("tray_click", ""),
           [this, clickValues](int i) { m_edit.SetString("tray_click", clickValues[i]); });
    wxWindow* trayDoubleClick = Choice(T("Двойной клик по значку"), T("Правый клик всегда открывает меню"), clickNames,
           clickIndex("tray_double_click", "settings"),
           [this, clickValues](int i) { m_edit.SetString("tray_double_click", clickValues[i]); });
    const std::vector<wxWindow*> trayRows = { look, trayClick, trayDoubleClick };
    auto paleTray = [shown, trayRows] {
        for (wxWindow* row : trayRows)
            EnableSettingsCard(row->GetParent(), shown->IsOn());
    };
    shown->onChange = [this, shown, paleTray] {
        m_edit.SetBool("tray_icon", shown->IsOn());
        if (m_edit.GetString("flagsSet", "") == "Nothing") // hidden the old way (before 1.5.0): the flags again
            m_edit.SetString("flagsSet", "Flagpack");
        Changed();
        paleTray();
        PaleBadgeColors();
    };
    paleTray();

    // The flag at the text cursor (the engine's CaretFlag.h), with its own look.
    Group(T("У текстового курсора"));
    FluentChoice* caret = static_cast<FluentChoice*>(
        Numbers(T("Флаг у текстового курсора"), T("Показывает раскладку там, где вы печатаете"), "caret_flag", 1,
                { 1, 2, 3, 0 }, { T("Всегда"), T("Ненадолго"), T("При паузе в наборе"), T("Не показывать") }));
    wxWindow* pauseMs = Numbers(T("Пауза до показа флага"),
                                T("В режиме «При паузе в наборе»: через сколько времени после остановки набора показать флаг"),
                                "caret_flag_pause_ms", 700, { 500, 700, 1000, 1500, 2000 },
                                { T("0,5 секунды"), T("0,7 секунды"), T("1 секунда"), T("1,5 секунды"), T("2 секунды") });
    FluentChoice* caretLook = static_cast<FluentChoice*>(
        FlagLook(T("Вид флага"), T("Флаг раскладки или её буквы на плашке"), "caret_flag_set", false));
    const std::vector<wxWindow*> caretRows = {
        caretLook,
        Numbers(T("Где показывать"), T("Если у края экрана места нет – с другой стороны строки"), "caret_flag_place", 0,
                { 0, 1 }, { T("Под курсором"), T("Над курсором") }),
        Numbers(T("Размер"), T("При масштабе 100 %; на экранах с большим масштабом он крупнее"), "caret_flag_size", 20,
                { 16, 20, 24, 32 }, { T("Маленький"), T("Обычный"), T("Крупный"), T("Очень крупный") }),
        Numbers(T("Прозрачность"), T("Чтобы не отвлекал от текста"), "caret_flag_opacity", 60,
                { 100, 80, 60, 40, 25, 15 }, { T("Нет"), T("Слабая"), T("Средняя"), T("Сильная"), T("Очень сильная"),
                T("Максимальная") }),
    };
    // The flag on the mouse pointer over text (the engine's MouseFlag.h; Dmitry, 16.10.2026).
    Group(T("На указателе мыши"));
    FluentChoice* mouse = static_cast<FluentChoice*>(
        Numbers(T("Флаг на указателе мыши"),
                T("Над текстом указатель мыши показывает флаг раскладки: всё время или ненадолго – после смены "
                  "раскладки, окна или поля ввода"),
                "mouse_flag", 0, { 1, 2, 0 }, { T("Всегда"), T("Ненадолго"), T("Не показывать") }));
    FluentChoice* mouseLook = static_cast<FluentChoice*>(
        FlagLook(T("Вид флага на указателе"), T("Флаг раскладки или её буквы на плашке"), "mouse_flag_set", false,
                 "caret_flag_set", T("Как у текстового курсора")));
    const std::vector<wxWindow*> mouseRows = {
        mouseLook,
        Numbers(T("Прозрачность флага на указателе"), T("Чтобы не отвлекал от текста"), "mouse_flag_opacity", 100,
                { 100, 80, 60, 40, 25, 15 }, { T("Нет"), T("Слабая"), T("Средняя"), T("Сильная"), T("Очень сильная"),
                T("Максимальная") }),
    };

    // What they share: the flag of English (the engine's IconManager.h: the US or the British one - in the tray and both
    // flags), the colour of each layout's badge (the tray too), "for a moment" (the pointer's takes that time too) and
    // CapsLock by the flag (the forum's vote, 28.10.2026).
    Group(T("Для всех"));
    Choice(T("Флаг английской раскладки"), T("В трее, у текстового курсора и на указателе мыши"),
           { T("Американский"), T("Британский") }, m_edit.GetBool("useBritishFlag", false) ? 1 : 0,
           [this](int i) { m_edit.SetBool("useBritishFlag", i == 1); });
    m_badgeColors = BadgeColors();
    wxWindow* brief = Numbers(T("Сколько показывать «ненадолго»"), T("После смены раскладки, окна или поля ввода"),
                              "caret_flag_brief_ms", 2000, { 1000, 2000, 3000, 5000, 10000 },
                              { T("1 секунду"), T("2 секунды"), T("3 секунды"), T("5 секунд"), T("10 секунд") });
    // Compact 2x2 toggles for brief-mode triggers (Plan 11, 1.7.0).
    wxWindow* briefTriggersCard = nullptr;
    AddSettingsCard(m_page, m_column, T("Когда показывать «ненадолго»"),
                    T("Выберите события, после которых появляется флаг в режиме «Ненадолго»"),
                    [this, &briefTriggersCard](wxWindow* card) {
                        briefTriggersCard = card;
                        wxPanel* panel = new wxPanel(card);
                        panel->SetBackgroundColour(card->GetBackgroundColour());
                        wxFlexGridSizer* grid = new wxFlexGridSizer(2, card->FromDIP(8), card->FromDIP(24));
                        grid->AddGrowableCol(0, 1);
                        grid->AddGrowableCol(1, 1);
                        const std::pair<const char*, wxString> items[] = {
                            { "brief_on_layout", T("Смена раскладки и CapsLock") },
                            { "brief_on_window", T("Переход в другое окно") },
                            { "brief_on_field", T("Переход в другое поле") },
                            { "brief_on_click", T("Клик мышью в поле") },
                        };
                        for (const auto& [key, label] : items)
                        {
                            wxBoxSizer* cell = new wxBoxSizer(wxHORIZONTAL);
                            ToggleSwitch* sw = new ToggleSwitch(panel, m_edit.GetBool(key, true));
                            sw->onChange = [this, sw, key] {
                                m_edit.SetBool(key, sw->IsOn());
                                Changed();
                            };
                            cell->Add(sw, 0, wxALIGN_CENTER_VERTICAL);
                            cell->Add(FluentText(panel, label, 9, g.text), 0, wxALIGN_CENTER_VERTICAL | wxLEFT, card->FromDIP(8));
                            grid->Add(cell, 0, wxALIGN_CENTER_VERTICAL);
                        }
                        panel->SetSizer(grid);
                        return panel;
                    }, true);
    ToggleSwitch* hidePrimary = static_cast<ToggleSwitch*>(
        Toggle(T("Только для не-основной раскладки"),
               T("Скрывать флаг у курсора и на указателе мыши для основной раскладки (значок в трее остается виден "
                 "всегда; при включенном CapsLock флаг со стрелкой все равно показывается)"),
               "flag_hide_primary", false));
    wxArrayString primaryValues = { wxString() };
    wxArrayString primaryNames = { T("Как в Windows (по умолчанию)") };
    if (const auto lays = std::as_const(m_edit).Json().find("layouts_info");
        lays != std::as_const(m_edit).Json().end() && lays->is_array())
    {
        for (const auto& item : *lays)
        {
            if (!item.is_object()) continue;
            const wxString hkl = FromUtf8(item.value("layout", std::string()));
            if (hkl.empty()) continue;
            primaryValues.Add(hkl);
            primaryNames.Add(LayoutName(hkl));
        }
    }
    const wxString curPrimary = m_edit.GetString("flag_primary_layout", wxString());
    int primarySel = primaryValues.Index(curPrimary);
    if (primarySel == wxNOT_FOUND) primarySel = 0;
    wxWindow* primaryChoice = Choice(T("Основная раскладка"),
                                     T("Для этой раскладки флаг у курсора и на указателе мыши будет скрыт"),
                                     primaryNames, primarySel,
                                     [this, primaryValues](int i) { m_edit.SetString("flag_primary_layout", primaryValues[i]); });
    wxWindow* caps = Toggle(T("CapsLock у флага"),
                            T("Пока включён CapsLock, у флага – красная стрелка вверх: у текстового курсора справа от "
                              "флага, на указателе мыши – слева от палочки. Нажали CapsLock – флаг показывается и в "
                              "режиме «ненадолго»"),
                            "flag_capslock", false);
    // Pale while they mean nothing, as Windows 11 shows them (Dmitry, 16.10.2026: "если флаг не показываем, то и
    // настройки прозрачности и типа флагов ... должны быть grayed out"): a flag's own rows while it is not shown; "for a
    // moment" while neither flag shows for a moment - the pointer's takes that time too; CapsLock while neither flag is
    // shown; the badges' colours while nothing shows letters (PaleBadgeColors).
    const auto pale = [this, brief, briefTriggersCard, pauseMs, caretRows, mouseRows, hidePrimary, primaryChoice, caps] {
        const int caretMode = m_edit.GetInt("caret_flag", 1), mouseMode = m_edit.GetInt("mouse_flag", 0);
        const bool anyFlag = caretMode != 0 || mouseMode != 0;
        const bool anyBrief = caretMode == 2 || mouseMode == 2;
        for (wxWindow* row : caretRows)
            EnableSettingsCard(row->GetParent(), caretMode != 0);
        EnableSettingsCard(pauseMs->GetParent(), caretMode == 3);
        for (wxWindow* row : mouseRows)
            EnableSettingsCard(row->GetParent(), mouseMode != 0);
        EnableSettingsCard(brief->GetParent(), anyBrief);
        if (briefTriggersCard)
            EnableSettingsCard(briefTriggersCard, anyBrief);
        EnableSettingsCard(hidePrimary->GetParent(), anyFlag);
        EnableSettingsCard(primaryChoice->GetParent(), anyFlag && hidePrimary->IsOn());
        EnableSettingsCard(caps->GetParent(), anyFlag);
        PaleBadgeColors();
    };
    hidePrimary->onChange = [pale, save = hidePrimary->onChange] {
        save();
        pale();
    };
    for (FluentChoice* choice : { caret, mouse, caretLook, mouseLook })
        choice->onChange = [pale, save = choice->onChange] {
            save(); // the setting, and Apply lights up
            pale();
        };
    pale();
    FinishPage();
}

void SettingsFrame::BuildSounds()
{
    // The engine's LayoutSound.h: sound_switch, sound_fix - per cent, 0 - none.
    Section(kIconSounds, T("Звуки"));
    FluentChoice* sw = static_cast<FluentChoice*>(Numbers(T("Звук при переключении раскладки"),
            T("Сочетанием FluentSwitcher или Windows, кликом по значку в трее. Звук – switch.wav в папке sounds рядом "
              "с приложением; положите туда en.wav, ru.wav – и у каждого языка будет свой"),
            "sound_switch", 0, { 0, 30, 60, 100 }, { T("Нет"), T("Тихий"), T("Средний"), T("Громкий") }));
    FluentChoice* fx = static_cast<FluentChoice*>(Numbers(T("Звук при исправлении текста"),
            T("Когда FluentSwitcher исправляет слово или выделенный текст. Звук – fix.wav в папке sounds"), "sound_fix", 0,
            { 0, 30, 60, 100 }, { T("Нет"), T("Тихий"), T("Средний"), T("Громкий") }));
    // sound_bluetooth_ms (the engine's LayoutSound.h): 0,2 s is not enough for every pair (forum, WinnyS, 13.10.2026).
    wxWindow* bt = Numbers(T("Пауза перед звуком в Bluetooth-наушниках"),
            T("Наушники засыпают в тишине и пропускают начало звука: не слышно щелчка – увеличьте паузу, щелчок "
              "запаздывает – уменьшите. Пока в них что-то играет, паузы нет"),
            "sound_bluetooth_ms", 200, { 0, 100, 200, 500, 1000, 2000 },
            { T("Без паузы"), T("0,1 секунды"), T("0,2 секунды"), T("0,5 секунды"), T("1 секунда"), T("2 секунды") });
    auto paleSounds = [this, bt] {
        EnableSettingsCard(bt->GetParent(), m_edit.GetInt("sound_switch", 0) != 0 || m_edit.GetInt("sound_fix", 0) != 0);
    };
    for (FluentChoice* c : { sw, fx })
        c->onChange = [paleSounds, save = c->onChange] {
            save();
            paleSounds();
        };
    paleSounds();
    FinishPage();
}

