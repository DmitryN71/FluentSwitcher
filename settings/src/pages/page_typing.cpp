#include "pages_internal.h"

void SettingsFrame::BuildTyping()
{
    Section(kIconTyping, T("Набор текста"));

    // "Где кончается слово" (separate_ext_mode) was not shown since 1.5.0-rc1 (Дмитрий 08.10.2026: nobody understands
    // it), "Считать буквами" (treat_as_letters, "_-") since 1.5.6 (Дмитрий 11.10.2026: without "-" the words with hyphens
    // fall apart); in 1.5.16 both left the engine too, with their one sensible values built in.

    // ДВе ЗАглавные (the engine's TwoCaps.h): two_caps, and the words to leave alone, two_caps_exceptions.
    CardTip(Toggle(WithTip(T("Исправлять ДВе ЗАглавные")), T("«ДВух» станет «Двух», «НЕт» – «Нет»: после пробела, знака препинания, Enter или Tab, слово через дефис – уже на дефисе"),
                   "two_caps", false),
            T("PCs, IDs, GHz, МГц, МВт, eM, iPhone и слова из исключений не трогаются; английские из трёх букв – только "
              "частые слова: THe, WAs; в редакторах кода латинские имена (ILogger) тоже. Исправилось зря – сразу нажмите «Исправить последнее слово» (Shift дважды): слово вернётся. "
              "Перевод раскладки тоже исправляет ДВе ЗАглавные: LDe[ – Двух"));
    // The exceptions: in a window of their own, one per line; the card says how many.
    WordList("two_caps_exceptions", WordKind::Caps, T("Исключения для ДВух ЗАглавных"),
             T("Слова, которые так и пишутся: VMware, IPsec"),
             T("Слова, которые так и пишутся: VMware, IPsec. Слово от четырёх букв закрывает и те, что с него "
               "начинаются: IPsec – и IPsecs. Регистр букв важен"),
             T("Слово закрывает и те, что с него начинаются: ИПшник – и ИПшники. Само слово попадает сюда после "
               "третьей отмены, с отметкой «выучено»"));
    // The English i alone - I (the engine's TwoCaps::LoneI): fix_lone_i.
    CardTip(Toggle(WithTip(T("Исправлять i на I")), T("Английское «i» отдельным словом станет «I»: i am – I am, i'm – I'm"),
                   "fix_lone_i", true),
            T("Только в английской раскладке и не в консоли или редакторе кода (VS Code, Visual Studio, JetBrains, "
              "Notepad++): там i – переменная. Исправилось зря – сразу нажмите «Исправить последнее слово» (Shift дважды): "
              "вернётся «i», а на третий раз оно попадёт в исключения ДВух ЗАглавных"));
    // CapsLock off (the engine's HookerKeyboard.cpp, capslock_off; Dmitry, 11.10.2026: without the registry).
    CardTip(Toggle(WithTip(T("Выключить CapsLock")),
                   T("Нажатие CapsLock не включает ПРОПИСНЫЕ – никаких «пРИВЕТ» от случайного нажатия. Сочетания с ним "
                     "работают: Shift + CapsLock, Ctrl + CapsLock"),
                   "capslock_off", false),
            T("ПРОПИСНЫЕ можно включить своим сочетанием «Нажать CapsLock» (раздел «Сочетания клавиш», например "
              "Alt + CapsLock). Пока FluentSwitcher выключен и в приложениях из «Не работать в приложениях», CapsLock "
              "работает как обычно"));
    FinishPage();
}

