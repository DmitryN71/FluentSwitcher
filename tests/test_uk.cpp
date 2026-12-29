// tools\test_uk.cmd: the Ukrainian word lists (src\data\words_uk*.txt, WordStart.h) and short words (ShortWords.h), and
// the decision in the middle of a word with them (AutoSwitch::DecideEarly): English keys typed for a Ukrainian word
// switch, Russian words are not Ukrainian ones.
#include <windows.h>
#include <vector>
#include "WinDictionary.h"
#include "AutoSwitch.h"
#include "WordStart.h"
#include "ShortWords.h"

#include <cstdio>

static int failed = 0;

static void Check(bool ok, const wchar_t* what) {
	if (!ok) failed++;
	char b[256] = {};
	WideCharToMultiByte(CP_UTF8, 0, what, -1, b, sizeof(b), nullptr, nullptr);
	printf("%s %s\n", ok ? "ok    " : "FAILED", b);
}

using R = WordStart::Result;
using E = AutoSwitch::Early;

// Typed in `typedLang`, the same keys `there` in Ukrainian: the decision in the middle of the word.
static E Early(const wchar_t* typed, const wchar_t* there, const wchar_t* typedLang) {
	return AutoSwitch::DecideEarly(typed, there, AutoSwitch::kEarlyMin, {},
	                               [&](const std::wstring& w) { return WordStart::Typed(w, typedLang); },
	                               [](const std::wstring& w) { return WordStart::There(w, L"uk-UA"); }).what;
}

int main() {
	SetConsoleOutputCP(CP_UTF8);
	WordStart::impl::dataDir = GetFileAttributesW(L"src\\data\\words_uk.txt") != INVALID_FILE_ATTRIBUTES
		? L"src\\data" : L"source\\SimpleSwitcher\\src\\data";
	Check(WordStart::Available(L"en-US"), L"English lists are there (the setup)");
	Check(WordStart::Available(L"uk-UA"), L"Ukrainian lists are there");
	for (const wchar_t* w : { L"привіт", L"мова", L"будь", L"так", L"тебе", L"дякую", L"зараз", L"їжак", L"друг" })
		Check(WordStart::Known(w, L"uk-UA") == R::Yes, (std::wstring(w) + L" - a Ukrainian word").c_str());
	// The frequent list decides a switch into Ukrainian (There); the full one - only that one's own typing is left (rare
	// broken words are in it: кбйьменз, чтобя).
	for (const wchar_t* w : { L"что", L"когда", L"сейчас", L"почему", L"только", L"пожалуйста", L"кбй", L"мпх" })
		Check(WordStart::Known(w, L"uk-UA", true) == R::No,
		      (std::wstring(w) + L" - not the beginning of a frequent Ukrainian word").c_str());
	Check(WordStart::Known(L"прив", L"uk-UA", true) == R::Yes, L"прив - the beginning of a frequent Ukrainian word");
	Check(ShortWords::Band(L"що", L"uk-UA") == 3 && ShortWords::Band(L"цей", L"uk-UA") == 2, L"short words: що, цей");
	Check(ShortWords::OneLetter(L"є", L"uk-UA") && ShortWords::OneLetter(L"і", L"uk-UA"), L"one letter: є, і");
	Check(ShortWords::TrustDictionary(L"uk-UA") && ShortWords::NotWord(L"еру", L"uk-UA"), L"the dictionary, еру - the");
	Check(Early(L"ghbd", L"прив", L"en-US") == E::Switch, L"ghbd - прив…: switched in the middle");
	Check(Early(L"vjdf", L"мова", L"en-US") == E::Switch, L"vjdf - мова: switched in the middle");
	Check(Early(L"lzre", L"дяку", L"en-US") == E::Switch, L"lzre - дяку…: switched in the middle");
	Check(Early(L"work", L"цщкл", L"en-US") != E::Switch, L"work - left: an English word");
	Check(Early(L"привы", L"приві", L"ru-RU") != E::Switch, L"привы - left: a Russian beginning (привык)");
	printf(failed ? "\n%d FAILED\n" : "\nall passed\n", failed);
	return failed ? 1 : 0;
}
