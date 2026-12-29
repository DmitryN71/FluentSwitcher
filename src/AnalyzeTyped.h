#pragma once

#include "KeysStruct.h"
#include "Settings.h"

// todo: разделить на 2 функции 1: препроцессинг (символ или очистка) 2: реал аналайзинг (может быть lazy).
inline TKeyType AnalizeTyped(const CHotKey& key, UINT vk, const TScanCode_Ext& scan, const auto& get_lay, TKeyBaseInfo& data){

	auto count_keys = std::ranges::count_if(key, [](auto key) {
		return !CHotKey::IsKnownMods(key);
		});

	if (count_keys == 0) return KEYTYPE_COMMAND_NO_CLEAR;

	auto size = key.Size() - count_keys + 1;

	bool is_shift = key.HasMod(VK_SHIFT);
	bool is_altgr = false;

	if (size > 2 || (size == 2 && !is_shift)) {
		// AltGr (LCtrl + RAlt, опционально с Shift): типографская раскладка Бирмана (« » —) и европейские (ą ł €).
		const bool hasAltGr = key.HasKey(VK_LCONTROL, true) && key.HasKey(VK_RMENU, true) &&
			!key.HasKey(VK_RCONTROL, true) && !key.HasKey(VK_LMENU, true) && !key.HasMod(VKE_WIN);
		const size_t expectedSize = is_shift ? 4 : 3;
		if (!hasAltGr || size != expectedSize) {
			return KEYTYPE_COMMAND_CLEAR;
		}
		is_altgr = true;
	}

	switch (vk) {

	case VK_TAB:
	case VK_SPACE:
		return KEYTYPE_SPACE;

	case VK_BACK:
		return KEYTYPE_BACKSPACE;

	case VK_RETURN:
	case VK_END:
	case VK_HOME:
	case VK_NEXT:
	case VK_PRIOR:
	case VK_DELETE:
	case VK_LEFT:
	case VK_RIGHT:
	case VK_DOWN:
	case VK_UP:
	case VK_ESCAPE:
		return KEYTYPE_COMMAND_CLEAR;

	// Shift+Insert - вставка из буфера: текст другой, курсор после вставленного - как Ctrl+V (Дмитрий, 12.10.2026). Один
	// Insert - режим замены, текст тот же.
	case VK_INSERT:
		return is_shift ? KEYTYPE_COMMAND_CLEAR : KEYTYPE_COMMAND_NO_CLEAR;

	case VKE_CapsLock:
	case VK_SCROLL:
	case VK_PRINT:
	case VK_NUMLOCK:
		return KEYTYPE_COMMAND_NO_CLEAR;
	}

	// Громкость и плеер (без звука, тише, громче, треки, стоп, пауза) текст не трогают - набранное слово помнится, как при
	// CapsLock (Дмитрий, 08.10.2026: набрал "ghj", нажал "Тише" - и "Исправить последнее слово" уже нечего было
	// исправлять). Клавиши браузера и запуска приложений слово по-прежнему забывают: после них текст другой.
	if (vk >= VK_VOLUME_MUTE && vk <= VK_MEDIA_PLAY_PAUSE) {
		return KEYTYPE_COMMAND_NO_CLEAR;
	}

	if (vk >= VK_F1 && vk <= VK_F24) {
		return KEYTYPE_COMMAND_CLEAR;
	}

	GETCONF;

	HKL lay = get_lay();

	bool isBadMapping = true; // numpad problem
	if (scan.to_vk_or_def(lay) == vk) {
		isBadMapping = false;
	}
	else {
		// Все остальные раскладки, а не первая из них (ревью 11.10.2026: с тремя раскладками вторая не проверялась).
		for (auto l2 : cfg->layouts_info.EnabledLayouts()) {
			if (l2 != lay && scan.to_vk_or_def(l2) == vk) {
				isBadMapping = false;
				break;
			}
		}
	}
	if (isBadMapping) {
		LOG_ANY(L"bad mapping");
	}

	if (is_altgr) {
		UINT useVk = isBadMapping ? vk : scan.to_vk_or_def(lay, vk);
		BYTE state[256] = {};
		state[VK_CONTROL] = 0x80;
		state[VK_MENU] = 0x80;
		if (is_shift) state[VK_SHIFT] = 0x80;
		wchar_t buf[8] = {};
		int n = useVk ? ToUnicodeEx(useVk, scan.scan, state, buf, 8, 4, lay) : 0;
		if (n == 1 && buf[0] >= L' ') {
			data.altgr_char = buf[0];
			if (StrUtils::isLetter(buf[0])) return KEYTYPE_LETTER;
			if (StrUtils::isDigit(buf[0])) return KEYTYPE_LETTER_OR_SPACE;
			return KEYTYPE_SPACE;
		}
		return KEYTYPE_COMMAND_CLEAR;
	}

	auto curSymbol = Utils::VkCodeToChar(isBadMapping ? vk : scan.to_vk_or_def(lay,vk), scan.scan, is_shift, lay);
	if (curSymbol == 0)
		return KEYTYPE_COMMAND_CLEAR;
	if(curSymbol == -1)
		return KEYTYPE_LETTER; // dead symbol

	LOG_ANY_4(L"char {}", curSymbol);
	if (StrUtils::isDigit(curSymbol)) {
		return KEYTYPE_LETTER_OR_SPACE; 
	}

	// "_" и "-" - части слова (snake_case, "кто-то"); одинаковый алгоритм для любого числа включённых раскладок (вкл. 4+).
	auto is_letter = [](wchar_t c) { return c == L'_' || c == L'-' || StrUtils::isLetter(c); };

	bool have_letter = is_letter(curSymbol);
	bool have_custom = !have_letter;
	bool have_changes = false;

	// проверим возможные варианты для символа.

	for (const auto& it : cfg->layouts_info.EnabledLayouts()) {
		if (it != lay) {
			auto symb = Utils::VkCodeToChar(isBadMapping ? vk : scan.to_vk_or_def(it,vk), scan.scan, is_shift, it);
			if (symb == -1) {
				LOG_WARN(L"dead symbol on other layout");
				return KEYTYPE_LETTER;
			}
			if (symb == 0) {
				LOG_WARN(L"bad symbol on other layout");
				return KEYTYPE_LETTER;
			}
			if (symb != curSymbol) {
				have_changes = true;
			}
			if (is_letter(symb)) {
				have_letter = true;
			}
			else {
				have_custom = true;
			}
		}
	}
	if (!have_changes) {
		if (curSymbol == L'-') {
			data.space_on_extended = true; // '-' всегда является пробелом, если extended separation
		}
		return have_letter ? KEYTYPE_LETTER_OR_SPACE : KEYTYPE_SPACE;
	}
	if (!have_letter) {
		return KEYTYPE_CUSTOM;
	}
	if (have_custom) {
		return KEYTYPE_LETTER_OR_CUSTOM;
	}
	return KEYTYPE_LETTER;

}
