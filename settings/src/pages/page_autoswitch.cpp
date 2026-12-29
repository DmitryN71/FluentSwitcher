#include "pages_internal.h"

void SettingsFrame::BuildAutoSwitch()
{
    Section(kIconAutoSwitch, T("Автопереключение"));

    // The automatic layout switch (the engine's AutoSwitch.h): autoswitch, and in the middle of a word, autoswitch_early;
    // the words never switched, autoswitch_exceptions, and always switched, autoswitch_force; the journal,
    // autoswitch_journal. Short texts on the cards, the details in their tooltips.
    m_autoswitchToggle = static_cast<ToggleSwitch*>(
        Toggle(WithTip(T("Автопереключение раскладки")),
               T("Слово не в той раскладке исправляется само после пробела, Enter или Tab: ghbdtn – «привет»"),
               "autoswitch", false));
    CardTip(m_autoswitchToggle,
            T("Переключает, когда набранного нет в словаре Windows своего языка, а те же клавиши в другой раскладке – "
              "слово. Короткие слова решает по соседям: f vj;yj – «а можно», ns ult – «ты где», а plan B и «5 шт» не "
              "трогает. Адрес и частые аббревиатуры, набранные не в той раскладке, исправляет: еюьу – t.me, ГЫИ – USB.\nНе трогает: слова с цифрами, "
              "другие аббревиатуры, адреса и почту, опечатки в английских словах, слово, "
              "перепечатанное после ручной смены раскладки сразу после исправления, пароли, "
              "консоль.\nИсправилось зря – сразу нажмите «Исправить "
              "последнее слово» (Shift дважды): слово вернётся, а на третий раз попадёт в «Не переключать»"));
    wxWindow* earlyRow = Toggle(WithTip(T("Не ждать конца слова")), T("Переключать с четвёртой буквы: njkm станет «толь», ыщьу – some"),
                   "autoswitch_early", true);
    CardTip(earlyRow,
            T("Переключает посреди слова, когда так не начинается ни одно слово своего языка, а те же клавиши в другой "
              "раскладке – начало слова. Начала слов – по спискам частых слов, встроенным в приложение (330 тысяч "
              "русских, 150 тысяч английских и 98 тысяч украинских форм), и по списку «Переключать всегда». В конце "
              "слова оно проверяется "
              "ещё раз по словарю.\nПереключилось зря – нажмите «Исправить последнее слово» (Shift дважды): слово вернётся, а на "
              "третий раз его начало попадёт в «Не переключать»"));
    wxWindow* learnRow = Toggle(WithTip(T("Автообучение списков")),
                   T("Запоминать слова в «Не переключать» и «Переключать всегда» после трех отмен или ручных исправлений"),
                   "autoswitch_learn", true);
    CardTip(learnRow,
            T("Включено – после третьей отмены автопереключения (Shift дважды или Backspace со сменой раскладки) слово "
              "попадает в «Не переключать», а после третьего ручного исправления – в «Переключать всегда». "
              "Слова, которые уже есть в «Переключать всегда», и базовые частые слова языка при откате через Backspace "
              "в исключения сами не уходят.\nВыключено – оба списка управляются только вручную"));
    const size_t listsBefore = m_wordLists.size();
    WordList("autoswitch_exceptions", WordKind::Never, T("Не переключать"),
             T("Например, cv или см – в любой раскладке"),
             T("Слова, которые автопереключение не трогает. Одно слово – в обеих раскладках: cv закрывает и «см»"),
             T("Слово попадает сюда и само – после третьей отмены автопереключения, с отметкой «выучено»"));
    WordList("autoswitch_force", WordKind::Always, T("Переключать всегда"),
             T("Даже если словарь их не знает или это одна буква: the, a"),
             T("Слова, которые переключаются сразу, как набраны целиком, даже если словарь их не знает. Слева – что "
               "набрано, справа – что получится. Вводить можно любое из двух: приложение само поймёт, что из них "
               "слово; не так – ⇄ на строке меняет направление"),
             T("Пишите слово в том виде, какой нужен: the – и набранное «еру» станет the, a – и «ф» станет a. Слово в "
               "другом виде (еру) переключало бы правильно набранное. Слово попадает сюда и само – после третьего "
               "исправления вручную («Исправить последнее слово»), с отметкой «выучено»"),
             { wxString("the"), wxString("a") }); // as autoswitch_force in the engine's Settings.h
    // Apps (the engine's Settings.h): autoswitch_off - everything but the automatic switch works there (08.10.2026);
    // autoswitch_console - console apps where it works (ConsolePrograms.h; in "Дополнительно" before 08.10.2026).
    WordList("autoswitch_off", WordKind::Programs, T("Без автопереключения в приложениях"),
             T("Всё остальное там работает: исправление сочетанием, флаг у курсора, ДВе ЗАглавные кириллицей"),
             T("Приложения, где автопереключение не нужно: редакторы кода, приложения с командами. Исправление "
               "сочетанием и флаг у курсора там работают; латинские имена (ILogger) и i там не исправляются. Имя файла "
               "приложения (code.exe) или путь к нему"),
             T("Имя файла – как в Диспетчере задач на вкладке «Подробности». Путь – если нужно одно приложение из "
               "нескольких с тем же именем"));
    WordList("autoswitch_console", WordKind::Programs, T("Автопереключение в консоли"),
             T("Консольные приложения, где оно работает: far.exe. Пароль в консоли Windows от текста не отличает"),
             T("Консольные приложения, где автопереключение работает. В консоли его нет: там вводят команды и пароли, а "
               "пароль Windows от текста не отличает. Имя файла приложения (far.exe) или путь к нему"),
             T("В обычной консоли – и приложение, запущенное в ней: far.exe из cmd. В Windows Terminal и ConEmu "
               "приложение вкладки не узнать: добавьте WindowsTerminal.exe или ConEmu64.exe – и автопереключение будет "
               "во всех вкладках. Не вводите пароли там, где оно включено"));
    // The journal: on / off and "Открыть" (the file, in the folder of the debug log) on one card.
    wxWindow* journalCard = nullptr;
    {
        ToggleSwitch* journal = nullptr;
        wxStaticText* about = AddSettingsCard(
            m_page, m_column, WithTip(T("Журнал автопереключения")),
            T("Что переключилось само, что вернули и что исправили вручную"), [&](wxWindow* card) {
                journalCard = card;
                // The card's colour: the button and the switch round their corners on the colour of their
                // parent, and the panel's own (the system's) showed as a dark frame around them.
                wxPanel* box = new wxPanel(card);
                box->SetBackgroundColour(card->GetBackgroundColour());
                wxBoxSizer* row = new wxBoxSizer(wxHORIZONTAL);
                FluentButton* open = new FluentButton(box, wxID_ANY, T("Открыть"));
                open->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                    for (const wxString& dir : LogFolders(m_folder))
                    {
                        const wxString file = dir + "\\autoswitch.log";
                        if (wxFileExists(file))
                        {
                            OpenAsUser(file.ToStdWstring());
                            return;
                        }
                    }
                    SetStatus(T("Журнала ещё нет: включите его и подождите первого переключения"), true);
                });
                journal = new ToggleSwitch(box, m_edit.GetBool("autoswitch_journal", false));
                row->Add(open, 0, wxALIGN_CENTER_VERTICAL);
                row->Add(journal, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, box->FromDIP(12));
                box->SetSizer(row);
                return box;
            });
        journal->onChange = [this, journal] {
            m_edit.SetBool("autoswitch_journal", journal->IsOn());
            Changed();
        };
        CardTip(about, T("Файл autoswitch.log в папке log рядом с приложением: по нему видно, где автопереключение "
                         "ошибается и что пропускает. Пароли туда не попадают – в их полях оно не работает"));
    }
    std::vector<wxWindow*> dependentCards = { earlyRow->GetParent(), learnRow->GetParent() };
    for (size_t i = listsBefore; i < m_wordLists.size(); ++i)
        dependentCards.push_back(m_wordLists[i].label->GetParent());
    if (journalCard) dependentCards.push_back(journalCard);
    m_refreshAutoSwitchDim = [this, dependentCards] {
        const bool on = m_autoswitchToggle && m_autoswitchToggle->IsOn();
        for (wxWindow* card : dependentCards)
            EnableSettingsCard(card, on);
    };
    m_autoswitchToggle->onChange = [this, save = m_autoswitchToggle->onChange] {
        save();
        if (m_refreshAutoSwitchDim) m_refreshAutoSwitchDim();
    };
    m_refreshAutoSwitchDim();
    // The report for the forum: the journal's errors in a window, to see, edit and copy (JournalReport, ReportDialog).
    AddSettingsCard(m_page, m_column, T("Отчёт об ошибках для форума"),
                    T("Что вы вернули и что исправили вручную – из журнала. Текст видно до отправки"),
                    [this](wxWindow* card) {
                        FluentButton* make = new FluentButton(card, wxID_ANY, T("Собрать…"));
                        make->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                            int errors = 0;
                            const wxString report = JournalReport(m_folder, m_saved, &errors);
                            if (errors < 0)
                                return SetStatus(T("Журнала ещё нет: включите его выше и поработайте с автопереключением"),
                                                 true);
                            if (errors == 0)
                                return SetStatus(T("Ошибок в журнале нет: ничего не возвращали и не исправляли вручную"),
                                                 false);
                            ReportDialog(this, report);
                        });
                        return make;
                    });
    FinishPage();
}

