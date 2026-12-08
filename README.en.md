# FluentSwitcher

[Русский](README.md)

A keyboard layout switcher for Windows 10 and 11. It fixes text typed in the wrong layout and shows the current
layout with an icon in the tray and a flag at the text cursor. The settings window is in the Windows 11 style.

FluentSwitcher is a modified version of [SimpleSwitcher](https://github.com/Aegel5/SimpleSwitcher) by Aegel5,
free and open source under GPL-3.0.

## What it does

- **Fixes the last word** typed in the wrong layout: erases it, types it in the other layout and switches to it.
- **Fixes the selected text** in any app.
- **Automatic layout switch** (turned on in Auto switch): a word typed in the wrong layout is fixed by itself after a
  space, Enter (Shift+Enter, Ctrl+Enter too) or Tab, and at once when its last key is a sign after a word in the other
  layout ("ПшеРгию" - "GitHub.", "b xnj&" - "и что?") - by the Windows dictionaries, as in LangBar++, and a long one already from the fourth letter
  ("njkm" - "толь"): the beginnings of words come from built-in lists of frequent words (Russian, English and Ukrainian). Short words go by their
  neighbors: "f vj;yj" - "а можно", "ns ult" - "ты где", while "plan B" and "5 шт" are left alone. A word with a typo
  too: "нфдлштп" - "yalking". A word with hyphens too, also with a part of one letter: "у-ьфшд" - "e-mail",
  "d-nhtnmb[" - "в-третьих". A word in CAPITALS from four letters, also typed with CapsLock: "ЗИМА DJPVTPLBZ" -
  "ЗИМА ВОЗМЕЗДИЯ", in the middle of the word from the fifth letter. A site or mail address typed in the wrong layout too: "еюьу" - "t.me", "нфюкг" - "ya.ru", and a file name with an extension: "зрщещюозп" - "photo.jpg". Frequent
  abbreviations of a built-in list too - "ГЫИ" - "USB", "BYY" - "ИНН", "зды" - "pls", file extensions - "иьз" - "bmp", abbreviations with dots - "b n/l/" - "и т.д.", and hotkeys: "Секд+А" - "Ctrl+F". Abbreviations and extensions from three letters switch at once on the last letter, unless a frequent word of its own language begins so ("озп" - "jpg"; "зва" - "pdf" only on a space: "звать"). Short ones its own language never has, too: "фив" - "abd", "ыещ" - "sto", "ЫЙЕ" - "SQT".
  A word with Ы or Ь first - no Russian word begins so - goes without a dictionary too: "Ыфин" - "Saby". Names no
  dictionary knows - when the typed word has many letter combinations its language hardly has: "ФЗЛЬшккщк" -
  "APKMirror", "Вшфвщс" - "Diadoc". A word the dictionary knows only with capitals, typed in lowercase, too: "пшерги" -
  "github", "чкфн" - "xray". In a word with
  a hyphen, an abbreviation or word before the hyphen switches right at it ("ЕСЗ-сервер" - "TCP-сервер"), and when only one part is in the wrong layout, only that part is fixed: "API-rk.x" - "API-ключ", "legacy-yfcnhjqrb" -
  "legacy-настройки", and so does Shift twice.
  English with an apostrophe: "Шэь" - "I'm", "вщтэе" - "don't". Words run together with capitals: "СфзыДщсл" -
  "CapsLock". Text another program blasts in a burst (AutoHotkey hotstrings, PhraseExpress, and the like; normal typing
  over RustDesk, AnyDesk, the On-Screen Keyboard, and Mouse Without Borders still works), words with digits (but for
  common designations such as MP3, B2B, UTF-8, x64, and words with digits in front from "Always switch": "7яшз" - 7zip),
  other abbreviations (NASA, ВДНХ), a word right after "\" (abbreviations of templates, paths: "\рекв", C:\Users), a
  word typed again after the layout was switched by
  hand right after a fix, passwords, the console (but for the console apps listed, such as far.exe) and the apps of "No automatic switch in apps" are left alone; fixed
  by mistake - "Fix the last word" right after it brings the word back, and the third time remembers it; a word
  you keep fixing by hand goes to "Always switch" the third time, a word with hyphens too (e-Residency, ВСХВ-ВДНХ-ВВЦ), and with digits in front (4pda). A word of "Always switch" is switched as soon as it is typed whole, with no space. The lists are edited in a window of their own: one field adds and finds a word, each shows how it looks in the other layout; "Always switch" shows what is typed and what it becomes ("реез -> http"), either can be typed in, and the ⇄ button turns the direction; the words the app learned are marked; the order is by date or alphabetical ("Always switch" - by what is typed or by what it becomes). The journal
  of the automatic switch shows what switched by itself, what was switched back and what was fixed by hand, with the
  reason; its mistakes make a report for the forum topic - you see and can edit the text, the app sends nothing.
  It is turned on and off with a hotkey of its own and with a check item in the tray icon's menu too.
- **A number with dots in the Russian layout**: "1ю5ю3", typed with the ю and б keys instead of the dot and the comma,
  becomes "1.5.3" at once ("1б5" - "1,5"), the layout is not switched. With letters before it too: "м1ю5ю4" -
  "v1.5.4", "мю1ю5ю4" - "v.1.5.4", while Russian abbreviations stay Russian: "пю1ю2" - "п.1.2", "рисю3" - "рис.3",
  "таблю2ю1" - "табл.2.1". "1/5/3" in the English layout is left alone: a date or a fraction. By hand ("Fix the last
  word") a number with signs is fixed whole: "1/2/3" - "1.2.3".
- **TWo INitial CApitals**: "THis" becomes "This" after a space, punctuation, Enter or Tab, and a word with a hyphen right at the hyphen: "SElf-" - "Self-" (three letters too: "THe" - "The" for frequent English words, "НЕт" - "Нет"). PCs, IDs, GHz, eM, iPhone, CMake, and Latin names like ILogger in code editors and apps without the automatic switch, are left alone, and there
  are exceptions; fixed by mistake - "Fix the last word" right after it brings the word back, and the third time remembers it.
  A word typed in the other layout ("GJgsnrf") is left to the layout fix, by the Windows dictionaries, and that gives
  "Попытка" at once. Turned on in Typing.
- **i → I**: the English "i" on its own becomes "I" (i'm - I'm), except in consoles and code editors, where i
  is a variable. On from the start, turned off in Typing.
- **Turn CapsLock off** (Typing): pressing CapsLock does not turn CAPITALS on, with no registry edit; hotkeys with it
  (Shift + CapsLock, Ctrl + CapsLock) work, CAPITALS come with a hotkey of your own for "Press CapsLock".
- **Fixes the text from the start of the line**: selects from the cursor to the start of the line and fixes it.
- Fixes several last words or all recent text; UPPER / lower case, inverted case and transliteration for the
  selection ("Отчёт за май" - "Otchet za may", Ukrainian by the official table; Latin without Cyrillic - back:
  "ZIMA" - "ЗИМА"). The table for Russian is a choice: reversible (Ob''yavlenie), as in Wikipedia (Obyavleniye), as
  in the Moscow Metro (Obyavlenie) or as in a passport (Obieiavlenie).
- **A flag at the text cursor**: always or for a moment - after a change of layout, window or text field and after
  a mouse click; a flag (regular or waving) or the letters on a badge - dark or of a color of its own for each layout,
  below or above the cursor, four sizes, transparency. While CapsLock is on - a red arrow up to the right of the flag
  (if you like). In browsers and Qt apps only in text fields, none in read-only fields. Set apart from the tray icon.
- **A flag on the mouse pointer** (if you like): over text the pointer shows the flag of the layout – always or for a
  moment, after a change of layout, window or input field; its own look and transparency or those of the flag at the
  cursor, the CapsLock arrow to the left of the beam. Windows draws it itself, with no work on every move of the mouse;
  none in the apps of "Don't work in apps".
- **A tray icon**: flags for 74 languages (Flagpack, each size on the screen's pixels), regular or waving – with folds and a shadow, the British flag for English
  if you like, the letters EN, RU in the taskbar's text color or on a badge of the layout's color, the app's icon; it
  can be hidden. A click and a double click on it do what you choose: the menu, the next layout (of the window you were
  typing in), on / off, settings. The icon and both flags are set in one section - "Layout indicators".
- **A Windows 11 style menu by the icon**: rounded corners, icons, "Enabled" and "Auto switch" toggles that keep the
  menu open; the theme follows the taskbar.
- **Sounds**, as in Punto: a click when the layout is switched (with a hotkey of FluentSwitcher or Windows, with a
  click on the tray icon) and a double click when FluentSwitcher fixes text, each with a volume of its own. The sounds
  are the project's own (tools/make_sounds.py) and can be replaced with any WAV files in `sounds`; with `en.wav`,
  `ru.wav` each language gets a sound of its own. They are heard in Bluetooth headphones too (a pause before a sound
  lets them wake up; its length can be set) and through a remote desktop.
- **Hotkeys on any keys**: left and right Ctrl, Shift, Alt, Win apart, double presses ("Shift twice"), firing on
  release, two hotkeys per action. Recorded in the settings window.
- **The layout with one Shift**, as in Punto: "Next layout" on a single Shift (left, right or either) fires on
  release, not with a letter, and gets along with "Shift twice".
- **Commands**: run programs and paste text with a hotkey.
- **Lists of apps**: where FluentSwitcher does not work at all (games; Advanced), where only the automatic switch is off (code editors) and in which console apps it works (Auto switch).
- **Works in apps run as administrator**: Windows asks once, after that FluentSwitcher starts through the Task
  Scheduler without asking. Under an administrator account only: under a standard one Windows would run it as
  another user.
- **Remote desktops and virtual machines** (Remote Desktop Connection, Windows App, Hyper-V, VMware, VirtualBox,
  TeamViewer, AnyDesk, RustDesk, Parsec, VNC): FluentSwitcher works in their windows as anywhere. If FluentSwitcher
  runs on that computer too, turn off "Advanced" – "Work in remote access windows" here, otherwise both copies fix
  the word.
- The settings window and the flag's menu are in English, Russian and Ukrainian, the theme as in Windows, light or dark.
  The settings window opens where and as large as it was closed. The search of the settings (Ctrl+F) finds a
  setting by the words of its title, description, list items and the hotkeys set, also typed in the other layout.
- **One-click update**: once a day the app asks GitHub for the number of the latest version and sends nothing else;
  it tells about a new version with a notification from the tray, a line in the tray icon's tooltip and an "Update to ..."
  item at the top of the tray menu (if you miss the notification, it reminds up to twice more 3 days apart while you are at the PC).
  A click on the notification, the menu item or "Update" in "About" downloads
  the new version from GitHub, checks its SHA-256 checksum and installs it without questions - with the installer
  or, for the version without installation (zip), by replacing the files in its folder; FluentSwitcher restarts by itself, and the
  downloaded file is deleted. The check is turned off in "About", where "Check now" is too. There is also "Update
  to beta versions": the check offers betas as well, and new switch rules come first; turned off, the app stays on the
  beta until a newer release.
- **Updatable auto switch rules**: the lists the app decides by whether to switch a word (abbreviations, Russian
  abbreviations with dots such as "т.д.", site zones and file extensions) grow without a new version. Once a day,
  with the update check, the app gets the rules file from GitHub and takes it at once, without a restart; with no
  network or a file that does not fit, the built-in lists work. Your own `rules.json` next to FluentSwitcher.exe wins
  over the downloaded one - so the rules can be put in without a network (the format is in `rules/README.md`). The
  "Always switch" and "Never switch" lists win over the file. Turned off in "About" ("Update the switch rules"), which
  also shows the rules in use; with the update check off the rules are not downloaded either.
- **Report to the developer** (Advanced): if something works wrong – "Start recording", repeat the error, "Save
  the report". The recording has no typed text: only the number of letters instead of them, passwords never get
  into it. The report is a text file on the desktop that you can read; a letter to the developer opens, and the file
  is attached to it. The app sends nothing by itself.
- FluentSwitcher turned off (Win + F8, the flag's menu) stays off after a restart too.

The default hotkeys: Shift twice – the last word, or the selected text when no word was typed;
Shift + CapsLock – several words, Ctrl + CapsLock – all recent text, Win + F8 – on / off. Change them in the
settings window, "Hotkeys".

## What is different from SimpleSwitcher

- A Windows 11 style settings window (wxWidgets and the UI kit of the FluentClipper clipboard manager) instead of
  the ImGui window. Everything is one file, `FluentSwitcher.exe`.
- The flag at the text cursor; fixing the text from the start of the line.
- A fixed word goes in as ready characters with a short pause: the new Windows 11 Notepad neither loses nor
  repeats characters, Chrome and Electron do not lose the first letter.
- The selected text is converted as a whole, by the layout of the whole line: punctuation does not turn into
  letters. Words of the other layout in it go by the Windows dictionaries: "«NTgthm» и «Ыещз»" becomes
  "«Теперь» и «Stop»".
- "Shift twice" fires on the release of the second press only and does not confuse fast typing (Shift, then
  Shift + 7 at once).
- Ctrl + Break works; Home, End and the arrows are sent as extended keys (NumLock on does not drop the
  selection).
- The clipboard is restored whole – with formatting, pictures and files – and the temporary text does not get
  into the Windows clipboard history (Win + V) or clipboard managers.
- Running as administrator without a UAC prompt at sign-in.
- Removed: the Reminder, clearing clipboard formatting, layout items in the flag's menu.

## Install

Download from the [Releases](https://github.com/DmitryN71/FluentSwitcher/releases) page:

- `FluentSwitcher-<version>-setup.exe` – the installer. Installs for the current user into
  `%LOCALAPPDATA%\Programs\FluentSwitcher` without administrator rights, with a Start menu shortcut. Remove it in
  Settings → Apps.
- `FluentSwitcher-<version>.zip` – no installation: unpack anywhere and run `FluentSwitcher.exe`.

The program is not signed, so Windows SmartScreen may warn about an unknown publisher. If the computer has Kaspersky
Standard and hangs when FluentSwitcher starts, add the FluentSwitcher folder to the antivirus exclusions. The settings live in
`FluentSwitcher.json` next to the program.

## Build from source

You need Visual Studio 2026 or its Build Tools with C++ and ATL; CMake and Ninja come with Visual Studio.

```bat
build.cmd
```

The result is `build\x64-release\FluentSwitcher.exe`. CMake downloads wxWidgets 3.3 itself; to build from your own
copy of its sources, set `WXDIR`.

A release – the zip and the installer (needs [Inno Setup 6](https://jrsoftware.org/isinfo.php)):

```bat
powershell -File tools\make_release.ps1
```

## License

GPL-3.0, see [LICENSE](LICENSE). Parts by others are under their own licenses, their texts are in
[THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt): wxWidgets, the FluentClipper UI kit (MIT), Fluent UI System
Icons (Microsoft, MIT), Flagpack flags (MIT) and more.
