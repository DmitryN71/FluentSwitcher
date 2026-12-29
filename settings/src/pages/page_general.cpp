#include "pages_internal.h"

void SettingsFrame::BuildGeneral()
{
    Section(kIconGeneral, T("Основные"));

    wxWindow* notRunning = nullptr;
    AddSettingsCard(m_page, m_column, T("FluentSwitcher не запущен"),
                    T("Настройки сохранятся и подействуют при запуске"), [&](wxWindow* card) {
                        notRunning = card;
                        FluentButton* start = new FluentButton(card, wxID_ANY, T("Запустить"), true);
                        m_startButton = start;
                        start->Bind(wxEVT_BUTTON, [this, start](wxCommandEvent&) {
                            if (!Engine::Start(m_folder))
                                return SetStatus(T("Не нашёл FluentSwitcher.exe в папке приложения"), true);
                            start->Enable(false);
                            m_startPollTicks = 0;
                            m_startPollTimer.Start(100);
                        });
                        return start;
                    });
    m_notRunningCard = notRunning;

    AddSettingsCard(m_page, m_column, T("FluentSwitcher включён"),
                    T("Выключенный не исправляет текст и не отвечает на сочетания, кроме «Включить / выключить»"),
                    [&](wxWindow* card) { return m_enabledSwitch = new ToggleSwitch(card, m_enabled); });
    m_enabledSwitch->onChange = [this] {
        m_enabled = m_enabledSwitch->IsOn();
        Changed();
    };
    AddSettingsCard(m_page, m_column, T("Запускать вместе с Windows"),
                    T("Приложение стартует при входе в Windows, видно только значок в трее"),
                    [&](wxWindow* card) { return m_autostartSwitch = new ToggleSwitch(card, m_autostart); });
    m_autostartSwitch->onChange = [this] {
        m_autostart = m_autostartSwitch->IsOn();
        Changed();
    };
    // Under a standard account "as administrator" is as another user, with that user's password each time and that
    // user's task (forum, WinnyS, 10.10.2026): it cannot be turned on there, only off if it is on (the engine takes it
    // as off anyway, Settings.h MonitorAdmin).
    const bool canElevate = CanElevateSelf();
    ToggleSwitch* admin = static_cast<ToggleSwitch*>(
        Toggle(T("Работать в приложениях, запущенных от имени администратора"),
               canElevate ? T("FluentSwitcher тогда работает с правами администратора: Windows спросит разрешения один "
                              "раз, дальше он запускается через планировщик заданий без вопросов")
                          : T("Нужна учётная запись администратора. Под обычной Windows запустила бы FluentSwitcher от "
                              "имени другого пользователя и спрашивала бы его пароль при каждом запуске"),
               "isMonitorAdmin", false));
    if (!canElevate)
        admin->onChange = [this, admin] {
            if (admin->IsOn())
            {
                admin->SetOn(false);
                return SetStatus(T("Под обычной учётной записью Windows этот режим не работает"), true);
            }
            m_edit.SetBool("isMonitorAdmin", false);
            Changed();
        };

    // Each language by its own name, in any language of the window; in the order of Language.
    const wxArrayString langValues = { "Russian", "English", "Ukrainian" };
    const wxArrayString langNames = { wxString::FromUTF8("Русский"), wxString("English"),
                                      wxString::FromUTF8("Українська") };
    Choice(T("Язык"), T("Этого окна и меню значка в трее. Окно откроется на новом языке после сохранения"), langNames,
           (int)CurrentLanguage(), [this, langValues](int i) { m_edit.SetString("gui_lang", langValues[i]); });

    // "" - as Windows; main.cpp reads it when the window starts.
    const wxArrayString themeValues = { wxString(), wxString("Light"), wxString("Dark") };
    const wxArrayString themeNames = { T("Как в Windows"), T("Светлая"), T("Тёмная") };
    const int theme = themeValues.Index(m_edit.GetString("ui_theme", wxString()));
    Choice(T("Тема"),
           T("Этого окна и меню значка в трее. «Как в Windows»: окно – как приложения, меню – как панель задач. "
             "Окно откроется в новой теме после сохранения"),
           themeNames,
           theme == wxNOT_FOUND ? 0 : theme, [this, themeValues](int i) { m_edit.SetString("ui_theme", themeValues[i]); });
    FinishPage();
}

