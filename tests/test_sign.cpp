// tools\test_sign.cmd: the guard of the check at a sign after a word (WorkerImplement::AutoSwitchAtSign) - what is typed
// up to the sign key is a word or the beginning of one in its own language (WordStart::Typed): then the key is left as
// it is; else the word is checked as at its end. Windows dictionaries and the built-in word lists.
#include <windows.h>
#include <cstdio>
#include <string>

#include "AutoSwitch.h"
#include "WordStart.h"

static int failed = 0;

static void Expect(const wchar_t* typed, const wchar_t* lang, bool beginning, const char* why) {
	const std::wstring core = AutoSwitch::Letters(typed).core;
	const bool got = WordStart::TypedEvenCaps(core, lang);
	printf("%s  %-12ls %ls: %s (%s)\n", got == beginning ? "ok  " : "FAIL", typed, lang,
	       got ? "a word or its beginning - left as it is" : "checked as at its end", why);
	if (got != beginning) failed++;
}

int main() {
	SetConsoleOutputCP(CP_UTF8);
	CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	WordStart::impl::dataDir = GetFileAttributesW(L"src\\data\\words_ru.txt") != INVALID_FILE_ATTRIBUTES
		? L"src\\data" : L"source\\SimpleSwitcher\\src\\data";
	// Typed in the wrong layout, the sign key last: checked at once.
	Expect(L"ПшеРгию", L"ru", false, "GitHub.");
	Expect(L"Руддщб", L"ru", false, "Hello,");
	Expect(L"Ghbdtn?", L"en", false, "Привет,");
	Expect(L"xnj&", L"en", false, "что?");
	Expect(L"ghbdtn/", L"en", false, "привет.");
	// ! and ) - the same in both layouts, they end the word too (Дмитрий 07.10: "Щщзы!" after a click waited for a space).
	Expect(L"Щщзы!", L"ru", false, "Oops!");
	Expect(L"(ghbdtn)", L"en", false, "(привет)");
	Expect(L"Привет!", L"ru", true, "a word and !");
	Expect(L"(Hello)", L"en", true, "a word in brackets");
	// Typed right, the key is a letter of a word being typed: left alone.
	Expect(L"шаб", L"ru", true, "шаблон (there: if,)");
	Expect(L"меж", L"ru", true, "между");
	Expect(L"делаю", L"ru", true, "a word");
	Expect(L"любою", L"ru", true, "a word");
	Expect(L"Привет,", L"ru", true, "a word and a comma");
	Expect(L"ПРИВЕТ,", L"ru", true, "a word in capitals and a comma");
	Expect(L"Hello,", L"en", true, "a word and a comma");
	Expect(L"обж", L"ru", true, "обжора");
	// Capitals typed in the wrong layout at a sign: Windows spellchecker accepts any capitals, TypedEvenCaps checks as titled.
	Expect(L"РЕЕЗЖ", L"ru", false, "HTTP:");
	Expect(L"РЕЕЗЫЖ", L"ru", false, "HTTPS:");
	Expect(L"ГЫИЖ", L"ru", false, "USB:");
	printf(failed ? "\n%d FAILED\n" : "\nall passed\n", failed);
	return failed ? 1 : 0;
}
