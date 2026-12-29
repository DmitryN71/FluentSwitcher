#include "WorkerInternal.h"
#include "LayoutConvert.h"
#include "Translit.h"

using namespace WorkerDetail;

void toUpper(std::wstring& buf) {
    auto copy = buf;
    StrUtils::ToUpper(buf);
    if (copy == buf) {
        StrUtils::ToLower(buf);
    }
}

void InvertCase(std::wstring& buf) {
    for (auto& c : buf) {
        if (std::iswupper(c)) {
            c = std::towlower(c);
        } else {
            c = std::towupper(c);
        }
    }
}

// Пауза между стиранием и набором исправленного: новый Блокнот Windows 11, получив букву сразу за Backspace (и за
// сменой раскладки), иногда её теряет ("Stop" -> "top"). С журналом отладки, который чуть замедляет отправку, - нет.

TStatus WorkerImplement::GetClipStringCallback() {
    LOG_ANY(L"GetClipStringCallback");
    // Отдельное сообщение, позже сочетания: его придержка (если оно было набрано под ней) уже отпущена, и по её номеру
    // CaretStop остановил бы вставку - щелчок и смена окна считаются с этой минуты (KeyHold::caretMoves).
    m_holdId = 0;
    m_caretBase = KeyHold::caretMoves;

    auto data = m_clipWorker.getCurString();

    bool pasted = false;
    if (data.empty()) {
        LOG_ANY(L"data empty");
    } else {
        if (Utils::is_in(m_lastRevertRequest, hk_AddToNeverSwitch, hk_AddToAlwaysSwitch)) {
            AddWordToListByHotkey(m_lastRevertRequest == hk_AddToAlwaysSwitch, data);
        } else if (m_lastRevertRequest == hk_RevertLine && data.find_first_of(L"\r\n") != std::wstring::npos) {
            // Shift+Home перевода строки не выделяет. Он в буфере - значит, выделять было нечего (курсор
            // в начале строки), а программа по Ctrl+C без выделения скопировала всю строку (VS Code и др.).
            LOG_ANY(L"line: copied text has a line break, nothing was selected. skip");
        } else if (Utils::is_in(m_lastRevertRequest, hk_RevertSelelected, hk_RevertLine)) {
            // Выделенное переводится в другую раскладку в памяти и вставляется одним Ctrl+V. Раньше оно
            // перепечатывалось клавишами: Блокнот Windows 11 терял первую из них ("эта" -> "та"), а раскладка
            // определялась по каждому символу отдельно ("комбинация" -> "ком,инация"). См. LayoutConvert.h.
            GETCONF;
            std::vector<HKL> layouts{ std::from_range, cfg->layouts_info.EnabledLayouts() };
            HKL from = LayoutConvert::Source(data, layouts, CurLay());
            HKL to = cfg->layouts_info.NextEnabledLayout(from);
            // Слова другой раскладки среди текста ("Ыещз" в «NTgthm» и «Ыещз») - по словарю, каждое отдельно; больше
            // 1000 таких слов не проверяем (выделили полдокумента - не держать буфер обмена).
            int checks = 0;
            auto next = [&cfg](HKL lay) { return cfg->layouts_info.NextEnabledLayout(lay); };
            auto wrong = [&checks](const std::wstring& word, HKL lay, const std::wstring& conv, HKL to) {
                if (++checks > 1000) return false;
                if (!SpellCheck::WrongLayout(word, Utils::GetNameForHKL_simple(lay), conv, Utils::GetNameForHKL_simple(to)))
                    return false;
                LOG_ANY(L"convert: {} -> {} by the dictionary", word, conv);
                return true;
            };
            auto converted = (to == 0 || to == from) ? data : LayoutConvert::ConvertWords(data, from, to, layouts, next, wrong);
            if (to == 0 || to == from) {
                LOG_WARN(L"no layout to convert {} to", (void*)from);
            } else if (converted == data) {
                // Ни одной буквы (цифры, знаки; Excel без выделения копирует всю ячейку): текст тот же,
                // и раскладку не меняем - иначе она переключится "сама".
                LOG_ANY(L"convert: nothing changes. skip");
            } else {
                const bool code = IsCodeEditor();
                if (cfg->two_caps && !code) converted = TwoCaps::FixText(converted, TwoCapsExceptions()); // "LDe[" -> "Двух"
                if (cfg->fix_lone_i && !code && PRIMARYLANGID(LOWORD((UINT_PTR)to)) == LANG_ENGLISH)
                    converted = TwoCaps::LoneIText(converted, TwoCapsExceptions());
                LOG_ANY(L"convert selected {} -> {}, {} chars", (void*)from, (void*)to, converted.size());
                m_cycleList.Clear();
                TextFixed();
                RequestWaitClip(CLRMY_hk_INSERT);
                m_clipWorker.setString(converted);
                IFS_LOG(ProcessRevert({ .lay = to, .flags = SW_CLIENT_SetLang | SW_CLIENT_NO_WAIT_LANG | SW_CLIENT_CTRLV }));
                AutoLayoutIsOurs();
                pasted = true;
            }
        } else if (m_lastRevertRequest == hk_TranslitSelected) {
            // Транслитом (Translit.h): кириллица - латиницей. Украинский - по его буквам или по украинской раскладке.
            // Кириллицы нет - обратно, латиница кириллицей ("ZIMA" - "ЗИМА").
            const bool uk = Translit::UkrainianText(data) || PRIMARYLANGID(LOWORD((UINT_PTR)CurLay())) == LANG_UKRAINIAN;
            const std::string& name = conf_get_unsafe()->translit_table;
            const auto table = name == "wikipedia" ? Translit::Table::Wikipedia
                             : name == "passport"  ? Translit::Table::Passport
                             : name == "mosmetro"  ? Translit::Table::Mosmetro
                                                   : Translit::Table::Reversible;
            std::wstring latin = Translit::Convert(data, uk, table);
            const bool back = latin == data;
            // Неоднозначное (ts - ц или тс, e - е или э) - по русскому словарю Windows: "prigoditsya" - "пригодится".
            if (back) latin = Translit::ToCyrillic(data, [](const std::wstring& w) {
                return SpellCheck::CheckAnyCaseEvenCaps(w, L"ru-RU") == SpellCheck::Result::Word;
            });
            if (latin == data) {
                LOG_ANY(L"translit: no letters to change. skip");
            } else {
                LOG_ANY(L"translit ({}): {} -> {} chars", back ? L"back to Cyrillic" : uk ? L"Ukrainian" : L"Russian",
                        data.size(), latin.size());
                TextFixed();
                RequestWaitClip(CLRMY_hk_INSERT);
                m_clipWorker.setString(latin);
                IFS_LOG(ProcessRevert({.flags = SW_CLIENT_CTRLV}));
                pasted = true;
            }
        } else if (data.length() > 65536) {
            LOG_ANY(L"TOO MANY TO REVERT. SKIP");
        } else if (m_lastRevertRequest == hk_toUpperSelected || m_lastRevertRequest == hk_InvertCaseSelected) {
            if (m_lastRevertRequest == hk_toUpperSelected)
                toUpper(data);
            else
                InvertCase(data);

            TextFixed();
            RequestWaitClip(CLRMY_hk_INSERT);
            m_clipWorker.setString(data);

            IFS_LOG(ProcessRevert({.flags = SW_CLIENT_CTRLV}));
            pasted = true;
        }
    }

    // Старое содержимое буфера - на место. После Ctrl+V - не сразу: программа читает буфер, когда
    // обработает нажатие, и слишком раннее восстановление вставило бы старое содержимое.
    const uint64_t clipGen = m_clipGen;
    auto restore = [this, clipGen] {
        if (clipGen != m_clipGen) return; // за 250 мс уже началась новая конвертация - не перетирать буфер старым restore
        if (m_clipWorker.HasBackup()) {
            RequestWaitClip(CLRMY_hk_RESTORE);  // делаем это только чтобы не вызывалась очистка формата
            m_clipWorker.Restore();
        }
        // С буфером закончили. Сигнал "буфер занят" держим ещё 300 мс: FluentClipper читает буфер через
        // 80 мс после последнего изменения, и восстановленное содержимое тоже не должно попасть в историю.
        Worker()->PostMsg([this, busy = m_clipWorker.busy.Current()](auto) { m_clipWorker.busy.Reset(busy); }, 300);
    };
    if (pasted) {
        Worker()->PostMsg([restore](auto) { restore(); }, 250);
    } else {
        restore();
    }

    RETURN_SUCCESS;
}

void WorkerImplement::CliboardChanged() {
    LOG_ANY(L"ClipboardChangedInt");

    // Выключен - не выход (ревью 11.10.2026 предлагало): запрос к буферу сделан сочетанием, пока FluentSwitcher был
    // включён, и его надо довести - иначе в буфере останется выделенный текст, а прежнее содержимое не вернётся
    // (Restore - в GetClipStringCallback).
    if (!g_enabled.IsEnabled()) {
        LOG_ANY(L"disabled meanwhile: the request to the clipboard is finished anyway");
    }

    auto dwTime = GetTickCount64() - m_dwLastCtrlCReqvest;
    bool isRecent = dwTime <= 500;

    EClipRequest request = m_clipRequest;
    m_clipRequest = CLRMY_NONE;

    if (request != CLRMY_NONE) {
        if (!isRecent) {
            LOG_WARN(L"Request not recent");
            // Ctrl+C опоздал (> 500 мс), но бэкап ещё цел: вернуть старый буфер пользователя, чтобы выделение его не затёрло.
            if (request == CLRMY_GET_FROM_CLIP && m_clipWorker.HasBackup()) {
                RequestWaitClip(CLRMY_hk_RESTORE);
                m_clipWorker.Restore();
                Worker()->PostMsg([this, busy = m_clipWorker.busy.Current()](auto) { m_clipWorker.busy.Reset(busy); }, 300);
            }
        } else {
            if (request == CLRMY_GET_FROM_CLIP) {
                Worker()->PostMsg([](WorkerImplement* w) { w->GetClipStringCallback(); }, 20);
                return;
            }

            if (request == CLRMY_hk_COPY) {
                return;
            }

            return;
        }
    }

    // --- This is user request ----
    // "Убирать оформление при каждом копировании" (fClipboardClearFormat) FluentSwitcher не делает: это дело
    // менеджера буфера, а FluentClipper как раз хранит оформление.

    LOG_ANY(L"ClipboardChangedInt complete");
}

