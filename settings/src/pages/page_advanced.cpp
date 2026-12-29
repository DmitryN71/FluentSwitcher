#include "pages_internal.h"

void SettingsFrame::BuildAdvanced()
{
    Section(kIconAdvanced, T("Дополнительно"));

    // Apps where FluentSwitcher keeps quiet altogether (the engine's Settings.h, disableInPrograms - SimpleSwitcher's
    // list, now shown): no hotkeys, fixes, automatic switch, flag at the cursor. The lists of the automatic switch -
    // in its section.
    WordList("disableInPrograms", WordKind::Programs, T("Не работать в приложениях"),
             T("FluentSwitcher там молчит: ни сочетаний, ни исправлений, ни автопереключения, ни флага у курсора"),
             T("Приложения, где FluentSwitcher молчит совсем: игры, приложения со своими сочетаниями. Имя файла "
               "приложения (far.exe) или путь к нему. Где не нужно только автопереключение – «Автопереключение» – "
               "«Без автопереключения в приложениях»"),
             T("Имя файла – как в Диспетчере задач на вкладке «Подробности». Путь – если нужно одно приложение из "
               "нескольких с тем же именем"));
    // Windows of remote desktop clients and virtual machines (the engine's RemoteDesktop.h, work_in_remote): typed there
    // goes to the other computer. On - FluentSwitcher works there as anywhere (as before 1.5.0); off - as in the apps of
    // the list above, for those who run FluentSwitcher on both computers (Dmitry, 06.10.2026: both copies fixed a word).
    Toggle(T("Работать в окнах удалённого доступа"),
           T("Удалённый рабочий стол, AnyDesk, TeamViewer, виртуальные машины. Выключите, если FluentSwitcher стоит и "
             "на том компьютере – иначе слово исправят обе копии"),
           "work_in_remote", true);

    Toggle(T("Сочетания с Ctrl + Alt в раскладках с AltGr"),
           T("Windows принимает Ctrl + Alt за правый Alt (AltGr) и печатает символ вместо сочетания: в немецкой, "
             "польской раскладке, в русской – ₽ на Ctrl + Alt + 8. FluentSwitcher на миг переключает раскладку, и "
             "приложение получает сочетание"),
           "fixRAlt", false);
    Toggle(T("Перепечатывать исправленное клавишами"),
           T("Старый способ. Обычно исправленное слово вставляется готовыми символами: так новый Блокнот Windows 11 "
             "не теряет Shift. Включите, если какое-то приложение не принимает такую вставку"),
           "retype_keys", false);
    NumberField* delay = nullptr;
    AddSettingsCard(m_page, m_column, T("Пауза между символами при исправлении, мс"),
                    T("Исправленное слово печатается по одному символу с этой паузой: новый Блокнот Windows 11 "
                      "теряет и повторяет символы, отправленные разом. Обычно 8"),
                    [&](wxWindow* card) { return delay = new NumberField(card, m_edit.GetInt("retype_delay_ms", 8)); });
    delay->onChange = [this, delay] {
        const int value = delay->Value();
        if (value >= 0 && value <= 100)
        {
            m_edit.SetInt("retype_delay_ms", value);
            Changed();
        }
    };
    for (wxWindow* child : delay->GetChildren())
        if (wxTextCtrl* tc = wxDynamicCast(child, wxTextCtrl))
            tc->Bind(wxEVT_KILL_FOCUS, [this, tc](wxFocusEvent& e) {
                tc->ChangeValue(wxString::Format("%d", m_edit.GetInt("retype_delay_ms", 8)));
                e.Skip();
            });

    // The report to the developer (above, DeveloperReport): the engine records with no typed text; at once, not by
    // Apply - it is not a setting.
    AddSettingsCard(m_page, m_column, T("Отчёт для разработчика"),
                    T("Если что-то работает не так: начните запись, повторите ошибку и сохраните отчёт. В записи нет "
                      "набранного текста – вместо букв только их число, пароли в неё не попадают. Отчёт появится на "
                      "рабочем столе – его можно прочитать, – и откроется письмо разработчику, приложите отчёт к нему"),
                    [this](wxWindow* card) {
                        wxPanel* box = new wxPanel(card);
                        box->SetBackgroundColour(card->GetBackgroundColour());
                        m_reportStart = new FluentButton(box, wxID_ANY, T("Остановить запись"));
                        m_reportStart->SetText(T("Начать запись")); // as wide as the longer of the two
                        FluentButton* save = new FluentButton(box, wxID_ANY, T("Сохранить отчёт"), true);
                        m_reportStart->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                            RefreshEngine();
                            if (!m_state)
                                return SetStatus(T("FluentSwitcher не запущен: записывать некому"), true);
                            const bool recording = (m_state & Engine::StateReport) != 0;
                            if (!Engine::SetReport(m_engine, !recording))
                                return SetStatus(T("FluentSwitcher не ответил"), true);
                            m_reportRecorded = true;
                            RefreshEngine();
                            SetStatus(recording ? T("Запись остановлена: сохраните отчёт")
                                                : T("Идёт запись. Повторите ошибку и нажмите «Сохранить отчёт». Через "
                                                    "час запись остановится сама"),
                                      false);
                        });
                        save->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                            RefreshEngine();
                            if (m_state & Engine::StateReport)
                            {
                                m_reportRecorded = true;
                                Engine::SetReport(m_engine, false); // the end of the recording is in the file then
                            }
                            RefreshEngine();
                            const wxString report = DeveloperReport(m_folder, m_saved.Path());
                            // Recorded, but no file: the engine could not write it anywhere (the header is always there).
                            if (report.empty() && m_reportRecorded)
                                return SetStatus(T("Запись не сохранилась: FluentSwitcher не смог создать файл ни в папке "
                                                   "log рядом с собой, ни в %LOCALAPPDATA%\\FluentSwitcher\\log"),
                                                 true);
                            if (report.empty())
                                return SetStatus(T("Записи ещё нет: нажмите «Начать запись» и повторите ошибку"), true);
                            const wxString path = SaveOnDesktop(report);
                            if (path.empty())
                                return SetStatus(T("Не удалось сохранить отчёт на рабочем столе"), true);
                            const wxString name = wxFileName(path).GetFullName();
                            SetStatus(OpenLetter(path)
                                          ? wxString::Format(T("Отчёт на рабочем столе: %s. Открывается письмо на %s с ним; "
                                                               "если файла в письме нет – приложите его сами"),
                                                             name, kReportMail)
                                          : wxString::Format(T("Отчёт на рабочем столе: %s. Приложите его к письму на %s"),
                                                             name, kReportMail),
                                      false);
                        });
                        wxBoxSizer* row = new wxBoxSizer(wxHORIZONTAL);
                        row->Add(m_reportStart, 0, wxALIGN_CENTER_VERTICAL);
                        row->Add(save, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, box->FromDIP(8));
                        box->SetSizer(row);
                        return box;
                    }, true); // the two buttons under the text: beside it the card was the widest of all (window minimum)

    // Not a setting that is saved: the engine keeps it until it quits. Switched by Apply, as "FluentSwitcher
    // включён" (Дмитрий 06.10: switched at once, it left Apply grey, as if the switch had not taken).
    AddSettingsCard(m_page, m_column, T("Журнал отладки"),
                    T("До выхода из FluentSwitcher каждое нажатие клавиш пишется в log\\FluentSwitcher.exe.log "
                      "в папке приложения. Пароли при этом не вводите; после проверки выключите и удалите журнал"),
                    [&](wxWindow* card) { return m_loggingSwitch = new ToggleSwitch(card, m_logging); });
    m_loggingSwitch->onChange = [this] {
        if (!m_state)
        {
            m_loggingSwitch->SetOn(false);
            SetStatus(T("FluentSwitcher не запущен: журнал вести некому"), true);
            return;
        }
        m_logging = m_loggingSwitch->IsOn();
        Changed();
    };
    AddSettingsCard(m_page, m_column, T("Папка журнала"),
                    T("Там файл FluentSwitcher.exe.log – его можно приложить к сообщению об ошибке"),
                    [this](wxWindow* card) {
                        FluentButton* open = new FluentButton(card, wxID_ANY, T("Открыть"));
                        open->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                            // Next to the exe; not there - the fallback one (LogFolders).
                            for (const wxString& folder : LogFolders(m_folder))
                                if (wxFileExists(folder + "\\FluentSwitcher.exe.log"))
                                {
                                    OpenAsUser(folder.ToStdWstring());
                                    return;
                                }
                            const wxString folder = m_folder + "\\log";
                            if (!wxDirExists(folder))
                                return SetStatus(T("Журнала ещё нет: включите его выше и повторите ошибку"), true);
                            OpenAsUser(folder.ToStdWstring());
                        });
                        return open;
                    });
    FinishPage();
}

