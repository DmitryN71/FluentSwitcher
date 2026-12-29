// Checks how CycleRevertList splits typed keys into words, without a keyboard.
// Built and run by tools\test_words.cmd against the engine's own headers and object files.
#include "precompl.h"
#include "InputSender.h"
#include "CycleRevertList.h"
#include "LayoutConvert.h"
#include "AnalyzeTyped.h"
#include "Translit.h"
#include <cstdio>

namespace {
int failed = 0;

TKeyBaseInfo Key(TKeyCode vk, TKeyType type, bool shift = false) {
	TKeyBaseInfo k;
	k.vk_code = vk;
	k.is_shift = shift;
	k.type = type;
	return k;
}
TKeyBaseInfo L(char c) { return Key((TKeyCode)c, KEYTYPE_LETTER); }                           // a letter in both layouts
TKeyBaseInfo Question() { return Key(VK_OEM_2, KEYTYPE_CUSTOM, true); }                        // "?" / ","
TKeyBaseInfo Slash() { return Key(VK_OEM_2, KEYTYPE_CUSTOM); }                                 // "/" / "."
TKeyBaseInfo Amp() { return Key('7', KEYTYPE_CUSTOM, true); }                                  // "&" / "?"
TKeyBaseInfo Space() { return Key(VK_SPACE, KEYTYPE_SPACE); }
TKeyBaseInfo Digit(char c) { return Key((TKeyCode)c, KEYTYPE_LETTER_OR_SPACE); }               // the same in both layouts

void Check(const char* name, std::vector<TKeyBaseInfo> typed, HotKeyType hk, size_t want) {
	CycleRevertList list;
	for (const auto& k : typed) list.AddKeyToList(k);
	auto got = list.FillKeyToRevert(hk).keys.size();
	bool ok = got == want;
	if (!ok) failed++;
	std::printf("%s %-40s retyped %zu keys, want %zu\n", ok ? "ok  " : "FAIL", name, got, want);
}
}

int main() {
	cfg_details::g_config = std::make_shared<ProgramConfig>(); // defaults: separate_ext_mode = Symbol

	Check("cnjg?  -> стоп,", { L('C'), L('N'), L('J'), L('G'), Question() }, hk_RevertLastWord, 5);
	Check("ghbdtn& -> привет?", { L('G'), L('H'), L('B'), L('D'), L('T'), L('N'), Amp() }, hk_RevertLastWord, 7);
	Check("cnjg?& (two signs at the end)", { L('C'), L('N'), L('J'), L('G'), Question(), Amp() }, hk_RevertLastWord, 6);
	Check("cnjg? + space", { L('C'), L('N'), L('J'), L('G'), Question(), Space() }, hk_RevertLastWord, 6);
	Check("ab/cd (sign between words)", { L('A'), L('B'), Slash(), L('C'), L('D') }, hk_RevertLastWord, 2);
	Check("ab/cd? ", { L('A'), L('B'), Slash(), L('C'), L('D'), Question() }, hk_RevertLastWord, 3);
	Check("word + space + ? (sign alone)", { L('A'), L('B'), Space(), Question() }, hk_RevertLastWord, 1);
	Check("? only", { Question() }, hk_RevertLastWord, 1);
	Check("ab cd? several words: last first", { L('A'), L('B'), Space(), L('C'), L('D'), Question() }, hk_RevertSeveralWords, 3);
	// Digits at the end of a word, then a sign (Dmitry, 08.10.2026: "КС1." became "КС1/" - only the sign was fixed).
	Check("rc1/ -> the whole word", { L('R'), L('C'), Digit('1'), Slash() }, hk_RevertLastWord, 4);
	Check("rc12/ -> the whole word", { L('R'), L('C'), Digit('1'), Digit('2'), Slash() }, hk_RevertLastWord, 5);
	Check("rc1 (no sign)", { L('R'), L('C'), Digit('1') }, hk_RevertLastWord, 3);
	Check("ab1cd? (digit inside)", { L('A'), L('B'), Digit('1'), L('C'), L('D'), Question() }, hk_RevertLastWord, 6);
	Check("ab 1/ (digits alone: the sign alone)", { L('A'), L('B'), Space(), Digit('1'), Slash() }, hk_RevertLastWord, 1);
	// A key that is a letter in one layout and a sign in the other after digits: "КС1ю" (RC1.) - the whole word.
	Check("rc1. (ю after the digit) -> the whole word",
		{ L('R'), L('C'), Digit('1'), Key(VK_OEM_PERIOD, KEYTYPE_LETTER_OR_CUSTOM) }, hk_RevertLastWord, 4);
	// A sign that differs in the layouts between digits: the number is one word (Dmitry, 11.10.2026: "1/2/3/4/5" became
	// "1/2/3/4.5" - every sign began a word of its own).
	Check("1/2/3/4/5 -> the whole number",
		{ Digit('1'), Slash(), Digit('2'), Slash(), Digit('3'), Slash(), Digit('4'), Slash(), Digit('5') }, hk_RevertLastWord, 9);
	Check("11/10/2026 -> the whole date",
		{ Digit('1'), Digit('1'), Slash(), Digit('1'), Digit('0'), Slash(), Digit('2'), Digit('0'), Digit('2'), Digit('6') },
		hk_RevertLastWord, 10);
	Check("ab 1/2 -> the number, not the word before", { L('A'), L('B'), Space(), Digit('1'), Slash(), Digit('2') },
		hk_RevertLastWord, 3);
	Check("ab 1/2/3 several words: the number first",
		{ L('A'), L('B'), Space(), Digit('1'), Slash(), Digit('2'), Slash(), Digit('3') }, hk_RevertSeveralWords, 5);
	Check("1/2/ (a sign at the end too)", { Digit('1'), Slash(), Digit('2'), Slash() }, hk_RevertLastWord, 4);
	// Changes(): typing and Backspace both count - 4 erased and 4 others typed is not "nothing typed since" (the undo
	// of a fix took the new text for the fixed one).
	{
		CycleRevertList list;
		for (char c : { 'A', 'B', 'C', 'D' }) list.AddKeyToList(L(c));
		const size_t total = list.Total(), changes = list.Changes();
		for (int i = 0; i < 4; i++) list.DeleteLastSymbol();
		for (char c : { 'E', 'F', 'G', 'H' }) list.AddKeyToList(L(c));
		const bool ok = list.Total() == total && list.Size() == 4 && list.Changes() == changes + 8;
		if (!ok) failed++;
		std::printf("%s erased 4, typed 4: Total() the same, Changes() not\n", ok ? "ok  " : "FAIL");
	}
	// SetShiftFrom: the capitals fixed while retyping go into the buffer too ("ЕРщыую" - "Those.", then Enter fixed it again).
	{
		CycleRevertList list;
		list.AddKeyToList(L('A'));
		for (char c : { 'E', 'H', 'J' }) list.AddKeyToList(Key((TKeyCode)c, KEYTYPE_LETTER, true));
		TKeyRevert retyped{ list.KeyAt(1), list.KeyAt(2), list.KeyAt(3) };
		retyped[1].is_shift = false;
		list.SetShiftFrom(1, retyped);
		const bool ok = list.KeyAt(1).is_shift && !list.KeyAt(2).is_shift && list.KeyAt(3).is_shift && !list.KeyAt(0).is_shift;
		if (!ok) failed++;
		std::printf("%s the fixed capital is in the buffer\n", ok ? "ok  " : "FAIL");
		// ... but the layout fix and its way back retype it as typed (rc6): "PCs" - "Зсы" - "PCs", not "Pcs".
		const TKeyRevert back = list.KeysFrom(1);
		const bool typed = back.size() == 3 && back[0].is_shift && back[1].is_shift && back[2].is_shift;
		if (!typed) failed++;
		std::printf("%s the layout fix retypes the capitals as typed\n", typed ? "ok  " : "FAIL");
	}

	// Selected text into the other layout (LayoutConvert.h), with the real US and Russian layouts.
	HKL en = LoadKeyboardLayoutW(L"00000409", KLF_NOTELLSHELL), ru = LoadKeyboardLayoutW(L"00000419", KLF_NOTELLSHELL);
	std::vector<HKL> both{ en, ru };
	auto conv = [&](const char* name, const std::wstring& in, HKL from, HKL to, const std::wstring& want) {
		bool ok = LayoutConvert::Convert(in, from, to) == want;
		if (!ok) failed++;
		std::printf("%s %s\n", ok ? "ok  " : "FAIL", name);
	};
	auto src = [&](const char* name, const std::wstring& in, HKL current, HKL want) {
		bool ok = LayoutConvert::Source(in, both, current) == want;
		if (!ok) failed++;
		std::printf("%s %s\n", ok ? "ok  " : "FAIL", name);
	};
	conv("rjv,byfwbz -> комбинация", L"rjv,byfwbz", en, ru, L"комбинация");
	conv("комбинация -> rjv,byfwbz", L"комбинация", ru, en, L"rjv,byfwbz");
	conv("phrase ru -> en", L"эта комбинация клавиш", ru, en, L"'nf rjv,byfwbz rkfdbi");
	conv("phrase en -> ru", L"'nf rjv,byfwbz rkfdbi", en, ru, L"эта комбинация клавиш");
	conv("capital Э -> \"", L"Эта", ru, en, L"\"nf");
	conv("cnjg? -> стоп,", L"cnjg?", en, ru, L"стоп,");
	conv("line breaks kept", L"ghbdtn\r\nvbh", en, ru, L"привет\r\nмир");
	src("en text, layout says ru -> en", L"rjv,byfwbz", ru, en);
	src("ru text, layout says en -> ru", L"эта ком,инация", en, ru);
	src("digits only -> current layout", L"123 456", ru, ru);

	// ConvertWords: punctuation shared between layouts does not hijack Cyrillic words in English selection.
	{
		auto nextLay = [&](HKL l) { return l == en ? ru : en; };
		auto wrongAlways = [](const std::wstring& w, HKL, const std::wstring&, HKL) {
			return w != L"и";
		};
		const std::wstring gotComma = LayoutConvert::ConvertWords(L"NTgthm Ыещз,", en, ru, both, nextLay, wrongAlways);
		const bool okComma = gotComma == L"ТЕперь Stop?"; // not "ТЕперь Ыещзб"!
		if (!okComma) failed++;
		std::printf("%s ConvertWords: 'NTgthm Ыещз,' -> 'ТЕперь Stop?' (not Ыещзб)\n", okComma ? "ok  " : "FAIL");

		const std::wstring gotParen = LayoutConvert::ConvertWords(L"NTgthm (Ыещз) и Ыещзб", en, ru, both, nextLay, wrongAlways);
		const bool okParen = gotParen == L"ТЕперь (Stop) и Stop,";
		if (!okParen) failed++;
		std::printf("%s ConvertWords: 'NTgthm (Ыещз) и Ыещзб' -> 'ТЕперь (Stop) и Stop,'\n", okParen ? "ok  " : "FAIL");

		const std::wstring bigIn(1500, L'g');
		const std::wstring bigOut = LayoutConvert::Convert(bigIn, en, ru);
		const bool okBig = bigOut == std::wstring(1500, L'п');
		if (!okBig) failed++;
		std::printf("%s Convert: > 1000 chars (1500 chars) converted in full\n", okBig ? "ok  " : "FAIL");

		const bool okSch = Translit::ToCyrillic(L"schuka") == L"щука" &&
			Translit::ToCyrillic(L"Schuka") == L"Щука" &&
			Translit::ToCyrillic(L"SCHUKA") == L"ЩУКА";
		if (!okSch) failed++;
		std::printf("%s Translit: sch -> щ (schuka/Schuka/SCHUKA)\n", okSch ? "ok  " : "FAIL");
	}

	// Retyping typed keys as text (InputSender::KeyText): the keys as the hook saw them, with scan codes.
	auto typed = [](std::initializer_list<std::pair<TScanCode, bool>> keys) {
		TKeyRevert list;
		for (auto [scan, shift] : keys) {
			TKeyBaseInfo k;
			k.scan_code = { scan, false };
			k.is_shift = shift;
			k.type = KEYTYPE_LETTER;
			list.push_back(k);
		}
		return list;
	};
	auto text = [&](const char* name, const TKeyRevert& keys, HKL lay, bool caps, const std::wstring& want) {
		std::wstring got;
		for (const auto& k : keys) got += InputSender::KeyText(k, lay, caps);
		bool ok = got == want;
		if (!ok) failed++;
		std::printf("%s %s\n", ok ? "ok  " : "FAIL", name);
	};
	// d j j , o t ?  (the ? key is Shift + /, scan 0x35)
	auto vobshe = typed({ {0x20, false}, {0x24, false}, {0x24, false}, {0x33, false}, {0x18, false}, {0x14, false}, {0x35, true} });
	text("djj,ot? -> вообще, (Shift kept)", vobshe, ru, false, L"вообще,");
	text("djj,ot? -> back in en", vobshe, en, false, L"djj,ot?");
	text("CapsLock on -> ВООБЩЕ,", vobshe, ru, true, L"ВООБЩЕ,");
	text("space key -> space", typed({ {0x39, false} }), ru, false, L" ");

	// Keys that type nothing (AnalyzeTyped.h): the volume and the player keep the typed word (08.10.2026), the browser
	// keys and F-keys end it.
	auto kind = [&](const char* name, UINT vk, TKeyType want) {
		CHotKey key((TKeyCode)vk);
		TKeyBaseInfo data;
		const TKeyType got = AnalizeTyped(key, vk, TScanCode_Ext{}, [&] { return ru; }, data);
		bool ok = got == want;
		if (!ok) failed++;
		std::printf("%s %s\n", ok ? "ok  " : "FAIL", name);
	};
	kind("Volume down keeps the word", VK_VOLUME_DOWN, KEYTYPE_COMMAND_NO_CLEAR);
	kind("Volume up keeps the word", VK_VOLUME_UP, KEYTYPE_COMMAND_NO_CLEAR);
	kind("Mute keeps the word", VK_VOLUME_MUTE, KEYTYPE_COMMAND_NO_CLEAR);
	kind("Play / pause keeps the word", VK_MEDIA_PLAY_PAUSE, KEYTYPE_COMMAND_NO_CLEAR);
	kind("Browser home ends the word", VK_BROWSER_HOME, KEYTYPE_COMMAND_CLEAR);
	kind("Calculator ends the word", VK_LAUNCH_APP2, KEYTYPE_COMMAND_CLEAR);
	kind("F5 ends the word", VK_F5, KEYTYPE_COMMAND_CLEAR);

	// WordLay: all keys of a word share one layout; a manual layout switch mid-word ("chat-бот", "Ozon-кабинет") returns 0.
	{
		CycleRevertList same;
		for (char c : { 'C', 'H', 'A', 'T' }) same.AddKeyToList(L(c), en);
		const bool okSame = same.WordLay(false) == en;
		same.AddKeyToList(Space(), en);
		const bool okAfterSpace = same.WordLay(true) == en;
		if (!okSame || !okAfterSpace) failed++;
		std::printf("%s WordLay: uniform layout before and after Space\n", okSame && okAfterSpace ? "ok  " : "FAIL");

		CycleRevertList mixed;
		for (char c : { 'C', 'H', 'A', 'T' }) mixed.AddKeyToList(L(c), en);
		mixed.AddKeyToList(Key(VK_OEM_MINUS, KEYTYPE_CUSTOM), en);
		for (char c : { 'B', 'J', 'N' }) mixed.AddKeyToList(L(c), ru);
		const bool okMixed = mixed.WordLay(false) == nullptr;
		mixed.AddKeyToList(Space(), ru);
		const bool okMixedSpace = mixed.WordLay(true) == nullptr;
		if (!okMixed || !okMixedSpace) failed++;
		std::printf("%s WordLay: manual switch inside the word -> 0\n", okMixed && okMixedSpace ? "ok  " : "FAIL");

		CycleRevertList earlySwitched;
		for (char c : { 'A', 'P', 'I' }) earlySwitched.AddKeyToList(L(c), ru);
		earlySwitched.AddKeyToList(Key(VK_OEM_MINUS, KEYTYPE_CUSTOM), ru);
		earlySwitched.SetLayFrom(0, en); // early switch updated the prefix to en
		for (char c : { 'R', 'K' }) earlySwitched.AddKeyToList(L(c), en);
		const bool okEarly = earlySwitched.WordLay(false) == en;
		if (!okEarly) failed++;
		std::printf("%s WordLay: after SetLayFrom (early switch), word layout is uniform\n", okEarly ? "ok  " : "FAIL");
	}

	// TailWords: fixedBefore + fixedWord on sign ("InSales? Z думал.") and on Space ("SQT. Z думал."), and "!" on prior words.
	{
		TKeyBaseInfo excl = Key('1', KEYTYPE_SPACE, true);
		TKeyBaseInfo paren = Key('0', KEYTYPE_SPACE, true);

		CycleRevertList onSign;
		for (char c : { 'I', 'N', 'S', 'A', 'L', 'E', 'S' }) onSign.AddKeyToList(L(c), en);
		onSign.AddKeyToList(Question(), en);
		onSign.SetSeparateLast();
		onSign.AddKeyToList(Space(), en);
		onSign.AddKeyToList(Key('Z', KEYTYPE_LETTER, true), en);
		onSign.AddKeyToList(Space(), en);
		for (char c : { 'L', 'E', 'V', 'F' }) onSign.AddKeyToList(L(c), en);
		bool fixedBefore = false;
		CycleRevertList::TailWord fixedWord;
		auto tail = onSign.TailWords(false, 6, &fixedBefore, &fixedWord);
		const bool okSign = tail.size() == 2 && fixedBefore && fixedWord.begin == 0 && fixedWord.end == 8 && fixedWord.lay == en;
		if (!okSign) failed++;
		std::printf("%s TailWords: fixed word marked on sign\n", okSign ? "ok  " : "FAIL");

		CycleRevertList onSpace;
		for (char c : { 'S', 'Q', 'T' }) onSpace.AddKeyToList(L(c), en);
		onSpace.AddKeyToList(Slash(), en);
		onSpace.AddKeyToList(Space(), en);
		onSpace.SetSeparateLast();
		onSpace.AddKeyToList(Key('Z', KEYTYPE_LETTER, true), en);
		onSpace.AddKeyToList(Space(), en);
		for (char c : { 'L', 'E', 'V', 'F' }) onSpace.AddKeyToList(L(c), en);
		fixedBefore = false;
		fixedWord = {};
		tail = onSpace.TailWords(false, 6, &fixedBefore, &fixedWord);
		const bool okSpace = tail.size() == 2 && fixedBefore && fixedWord.begin == 0 && fixedWord.end == 4 && fixedWord.lay == en;
		if (!okSpace) failed++;
		std::printf("%s TailWords: fixed word marked on Space\n", okSpace ? "ok  " : "FAIL");

		CycleRevertList withExcl;
		for (char c : { 'D', 'O', 'N', 'E' }) withExcl.AddKeyToList(L(c), en);
		withExcl.AddKeyToList(excl, en);
		withExcl.AddKeyToList(Space(), en);
		withExcl.AddKeyToList(Key('Z', KEYTYPE_LETTER, true), en);
		withExcl.AddKeyToList(Space(), en);
		for (char c : { 'L', 'E', 'V', 'F' }) withExcl.AddKeyToList(L(c), en);
		fixedBefore = false;
		tail = withExcl.TailWords(false, 6, &fixedBefore, &fixedWord);
		const bool okExcl = tail.size() == 3 && !fixedBefore && tail[2].begin == 0 && tail[2].end == 5;
		if (!okExcl) failed++;
		std::printf("%s TailWords: '!' stays attached to prior word\n", okExcl ? "ok  " : "FAIL");

		CycleRevertList oopsFixed;
		for (char c : { 'O', 'O', 'P', 'S' }) oopsFixed.AddKeyToList(L(c), en);
		oopsFixed.AddKeyToList(excl, en);
		oopsFixed.SetSeparateLast();
		oopsFixed.AddKeyToList(Space(), en);
		oopsFixed.AddKeyToList(Key('Z', KEYTYPE_LETTER, true), en);
		oopsFixed.AddKeyToList(Space(), en);
		for (char c : { 'L', 'E', 'V', 'F' }) oopsFixed.AddKeyToList(L(c), en);
		fixedBefore = false;
		fixedWord = {};
		tail = oopsFixed.TailWords(false, 6, &fixedBefore, &fixedWord);
		const bool okOops = tail.size() == 2 && fixedBefore && fixedWord.begin == 0 && fixedWord.end == 5 && fixedWord.lay == en;
		if (!okOops) failed++;
		std::printf("%s TailWords: fixed word ending with '!'\n", okOops ? "ok  " : "FAIL");

		CycleRevertList leadingExcl;
		leadingExcl.AddKeyToList(excl, en);
		for (char c : { 'G', 'H', 'B', 'D', 'T', 'N' }) leadingExcl.AddKeyToList(L(c), en);
		tail = leadingExcl.TailWords(false, 6);
		const bool okLeading = tail.size() == 1 && tail[0].begin == 1 && tail[0].end == 7;
		if (!okLeading) failed++;
		std::printf("%s TailWords: '!' before first word stays a separator\n", okLeading ? "ok  " : "FAIL");

		CycleRevertList parenCode;
		for (char c : { 'F', 'B' }) parenCode.AddKeyToList(L(c), en);
		parenCode.AddKeyToList(paren, en);
		parenCode.AddKeyToList(Space(), en);
		for (char c : { 'G', 'J', 'N', 'J', 'V' }) parenCode.AddKeyToList(L(c), en);
		tail = parenCode.TailWords(false, 6);
		const bool okParen = tail.size() == 1;
		if (!okParen) failed++;
		std::printf("%s TailWords: ')' before space stays a separator\n", okParen ? "ok  " : "FAIL");
	}

	std::printf(failed ? "\n%d FAILED\n" : "\nall ok\n", failed);
	return failed ? 1 : 0;
}
