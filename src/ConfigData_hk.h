enum HotKeyType : uint32_t {
	hk_NULL,

	hk_RevertLastWord,
	hk_RevertSeveralWords,
	hk_RevertAllRecentText,
	hk_RevertSelelected,
	hk_EmulateCapsLock,
	hk_CycleSwitchLayout,
	hk_toUpperSelected,
	hk_InvertCaseSelected,
	hk_ToggleEnabled,
	hk_ShowMainWindow,
	// "Нажать ScrollLock", "Напоминалка" и "Вставить без оформления" SimpleSwitcher убраны в 1.5.16: в FluentSwitcher их не
	// было ни в окне настроек, ни в списке сочетаний (hotkeysList), а вставку без оформления делает FluentClipper.
	hk_Fix_RAlt,
	hk_RevertLine, // текст от начала строки до курсора: Shift+Home, дальше как выделенный
	hk_ToggleAutoswitch, // автопереключение вкл./выкл. (форум, 09.10.2026, AlexPORTrb); по умолчанию - без сочетания
	hk_TranslitSelected, // выделенное транслитом (Translit.h; форум, xvii, 12.10.2026); по умолчанию - без сочетания
	hk_AddToNeverSwitch, // добавить слово в "Не переключать"; по умолчанию - без сочетания
	hk_AddToAlwaysSwitch, // добавить слово в "Переключать всегда"; по умолчанию - без сочетания

	hk_hotkeys_end,

	hk_SetLayout_flag = 1 << 30,
	hk_RunProgram_flag = 1 << 29,
};

consteval auto adl_enum_bounds(HotKeyType) -> simple_enum::adl_info<HotKeyType> {
	return { HotKeyType::hk_NULL, HotKeyType::hk_hotkeys_end }; // Assumes my_enum satisfies enum_concept
}

inline bool IsNeedSavedWords(HotKeyType hk_type) {
	return (Utils::is_in(hk_type, hk_RevertLastWord, hk_RevertSeveralWords, hk_RevertAllRecentText));
}

inline std::string_view HotKeyTypeName(HotKeyType hk_type) { return simple_enum::enum_name(hk_type); }


inline std::generator<CHotKey> GetHk_Defaults(HotKeyType hk) {
	switch (hk) {
	case hk_RevertLastWord:
		// FluentSwitcher: "Shift дважды" (в SimpleSwitcher - CapsLock); CapsLock остаётся CapsLock'ом.
		co_yield CHotKey(VK_SHIFT).SetDouble();
		co_yield CHotKey(VKE_CapsLock);
		co_yield CHotKey(VK_PAUSE);
		co_yield CHotKey(VK_F24);
		co_return;
	case hk_RevertSeveralWords:
		co_yield CHotKey(VK_SHIFT, VKE_CapsLock);
		co_yield CHotKey(VK_SHIFT, VK_PAUSE);
		co_yield CHotKey(VK_SHIFT, VK_F24);
		co_return;
	case hk_RevertAllRecentText:
		co_yield CHotKey{ VK_CONTROL, VKE_CapsLock };
		co_yield CHotKey(VK_CONTROL, VK_F24);
		co_return;
	case hk_RevertSelelected:
		// То же сочетание, что у последнего слова: нет набранного слова - исправляется выделенное.
		co_yield CHotKey(VK_SHIFT).SetDouble();
		co_yield CHotKey{ VK_CONTROL, VKE_CapsLock };
		co_yield CHotKey(VK_CONTROL, VK_F24);
		co_return;
	case hk_CycleSwitchLayout:
		co_yield CHotKey(VKE_WIN, VK_SPACE);
		co_yield CHotKey(VK_LCONTROL, VK_LWIN);
		co_yield CHotKey(VK_SHIFT).SetDouble();
		co_return;
	case hk_toUpperSelected:
	case hk_InvertCaseSelected:
		co_yield CHotKey(VK_SCROLL);
		co_yield CHotKey(VK_PAUSE);
		co_return;
	case hk_ToggleEnabled:
		co_yield CHotKey(VKE_WIN, VK_F8);
		co_return;
	case hk_ShowMainWindow:
		co_yield CHotKey(VKE_WIN, VK_SHIFT).SetKeyup();
		co_yield CHotKey(VK_SHIFT).SetDouble();
		co_return;
	case hk_EmulateCapsLock:
		co_yield CHotKey(VKE_ALT, VK_F24);
		co_yield CHotKey(VKE_ALT, VKE_CapsLock);
		co_return;
	case hk_RevertLine:
		co_yield CHotKey(VK_CONTROL, VK_PAUSE);
		co_yield CHotKey(VK_SHIFT, VK_PAUSE);
		co_return;
	}
}

inline const char* GetGuiTextForHk(HotKeyType hk) {
	switch (hk) {
	case hk_RevertLastWord: return LOC("Change layout for last word");
	case hk_RevertSeveralWords: return LOC("Change layout for last several words");
	case hk_RevertAllRecentText: return LOC("Change layout for all recent text");
	case hk_RevertSelelected: return LOC("Change layout for selected text");
	case hk_CycleSwitchLayout: return  LOC("Cyclic layout change");
	case hk_EmulateCapsLock: return LOC("Generate CapsLock");
	case hk_toUpperSelected: return LOC("Selected text to UPPER/lower");
	case hk_InvertCaseSelected: return LOC("iNVERT cASE for selected text");
	case hk_ToggleEnabled: return LOC("Enable/Disable");
	case hk_ShowMainWindow: return LOC("Show/hide main window");
	case hk_RevertLine: return LOC("Change layout from the start of the line");
	case hk_ToggleAutoswitch: return LOC("Enable/Disable auto switch");
	case hk_TranslitSelected: return LOC("Selected text in transliteration");
	case hk_AddToNeverSwitch: return LOC("Add word to Never switch");
	case hk_AddToAlwaysSwitch: return LOC("Add word to Always switch");
	}
	return "Error";
}
