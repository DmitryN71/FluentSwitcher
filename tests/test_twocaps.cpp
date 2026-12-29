// tools\test_twocaps.cmd: src\TwoCaps.h - which words "ДВе ЗАглавные" fixes and which it leaves alone.
#include "TwoCaps.h"

#include <cstdio>

static int failed = 0;

static bool loneI = false; // the checks of TwoCaps::LoneI (i alone - I) instead of Analyze

static void Expect(const wchar_t* text, const wchar_t* tail, const std::vector<std::wstring>& exceptions = {}) {
	const TwoCaps::Fix fix = loneI ? TwoCaps::LoneI(text, exceptions) : TwoCaps::Analyze(text, exceptions);
	const std::wstring got = fix.tail.empty() ? L"" : std::wstring(text).substr(0, fix.from) + fix.tail;
	const std::wstring want = tail ? tail : L"";
	const bool ok = got == want;
	if (!ok) failed++;
	// The console is not UTF-16: write the words as UTF-8.
	auto u8 = [](const std::wstring& s) {
		char buf[256] = {};
		WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, buf, sizeof(buf), nullptr, nullptr);
		return std::string(buf);
	};
	printf("%s %-14s -> %-14s%s\n", ok ? "ok    " : "FAILED", u8(text).c_str(), got.empty() ? "(as is)" : u8(got).c_str(),
		ok ? "" : (" want " + (want.empty() ? std::string("(as is)") : u8(want))).c_str());
}

int main() {
	SetConsoleOutputCP(CP_UTF8);
	// Frequent English words, as the engine's list (WORDS_EN_COMMON) has them - with pcs, ids, oss, which are there too.
	TwoCaps::KnownEnglish = [](const std::wstring& w) {
		for (const wchar_t* k : { L"the", L"was", L"app", L"try", L"sad", L"nod", L"old", L"pcs", L"ids", L"oss", L"ips",
		                          L"pos", L"has" })
			if (w == k) return true;
		return false;
	};
	// Fixed.
	Expect(L"ДВух", L"Двух");
	Expect(L"ПРивет", L"Привет");
	Expect(L"МОсква", L"Москва");
	Expect(L"THis", L"This");
	Expect(L"WOrld", L"World");
	Expect(L"«ДВух»,", L"«Двух»,");
	Expect(L"(ПРивет)", L"(Привет)");
	Expect(L"ДВух.", L"Двух.");
	Expect(L"ÉCole", L"École");
	// Cyrillic from three letters (Maz, 08.10.2026: "ДВе, ДЛя, НЕт и т.д.").
	Expect(L"ДВе", L"Две");
	Expect(L"ДЛя", L"Для");
	Expect(L"НЕт", L"Нет");
	Expect(L"ЧТо,", L"Что,");
	Expect(L"ТАк", L"Так");
	Expect(L"ЩО", nullptr);       // two letters
	Expect(L"СШа", L"Сша");       // США with Shift let go a letter early: as wrong as it was
	// Latin of three letters: frequent English words only (Dmitry: "THe OLd TRy...").
	Expect(L"THe", L"The");
	Expect(L"WAs,", L"Was,");
	Expect(L"TRy", L"Try");
	Expect(L"OLd", L"Old");
	Expect(L"APp", L"App");
	Expect(L"OSs", nullptr);       // in the list, but an abbreviation
	Expect(L"IPs", nullptr);       // two capitals and "s" - an abbreviation in the plural (08.10.2026)
	Expect(L"POs", nullptr);
	Expect(L"HAs", L"Has");        // ... unless it is a word: was, has, his, its, yes
	Expect(L"ТДж", nullptr);       // a unit
	Expect(L"XYz", nullptr);       // not a word
	// Left alone: written so on purpose.
	Expect(L"МГц", nullptr);
	Expect(L"ГГц", nullptr);
	Expect(L"МВт", nullptr);
	Expect(L"МПа", nullptr);
	Expect(L"МДж", nullptr);
	Expect(L"ВКонтакте", nullptr);
	Expect(L"PCs", nullptr);
	Expect(L"IDs", nullptr);
	Expect(L"CDs", nullptr);
	Expect(L"GHz", nullptr);
	Expect(L"MHz", nullptr);
	Expect(L"eM", nullptr);
	Expect(L"iPhone", nullptr);
	Expect(L"YouTube", nullptr);
	Expect(L"macOS", nullptr);
	Expect(L"PhD", nullptr);
	Expect(L"США", nullptr);
	Expect(L"URLs", nullptr);
	Expect(L"2FA", nullptr);
	Expect(L"MP3s", nullptr);
	Expect(L"Двух", nullptr);
	Expect(L"двух", nullptr);
	Expect(L"ДВУХ", nullptr);
	Expect(L"ДВ-ух", nullptr);
	// A word with a hyphen - by its first part (1.5.16; Maz, 20.10, and Дмитрий, 25.10.2026: "ЧТо-то" stayed).
	Expect(L"ЧТо-то", L"Что-то");
	Expect(L"ТЕст-драйв", L"Тест-драйв");
	Expect(L"ЧТо-то,", L"Что-то,");
	Expect(L"КТо-нибудь-то", L"Кто-нибудь-то");
	Expect(L"IPs-адреса", nullptr);   // an abbreviation in the plural
	Expect(L"ЧТо--то", nullptr);      // two hyphens in a row: not a word with a hyphen
	Expect(L"ЧТо-", L"Что-");         // a hyphen at its end: a sign after the word
	Expect(L"ТЕст-", L"Тест-");       // ... and so at the hyphen itself, before the rest is typed (Дмитрий, 25.10.2026)
	Expect(L"IPs-", nullptr);
	Expect(L"ДВ-", nullptr);
	Expect(L"ДВухx", nullptr);    // two alphabets
	Expect(L"2ДВух", nullptr);
	// Built-in exceptions, also as the start of a word.
	Expect(L"VMware", nullptr);
	Expect(L"OAuth", nullptr);
	Expect(L"IPsec", nullptr);
	Expect(L"DBeaver", nullptr);
	Expect(L"MBps", nullptr);
	Expect(L"CMake", nullptr);
	Expect(L"JUnit,", nullptr);
	Expect(L"NUnit", nullptr);
	Expect(L"KDevelop", nullptr);
	// Own exceptions: the word and the words starting with it.
	Expect(L"ИПшник", L"Ипшник");
	Expect(L"ИПшник", nullptr, { L"ИПшник" });
	Expect(L"ИПшники", nullptr, { L"ИПшник" });
	Expect(L"ИПшника,", nullptr, { L"ИПшник" });
	Expect(L"ДВух", L"Двух", { L"ИПшник" });
	// A whole text (after a layout fix): each word by the rule, the length the same.
	auto text = [](const wchar_t* in, const wchar_t* want, const std::vector<std::wstring>& exceptions = {}) {
		const std::wstring got = TwoCaps::FixText(in, exceptions);
		const bool ok = got == want;
		if (!ok) failed++;
		char a[256] = {}, b[256] = {};
		WideCharToMultiByte(CP_UTF8, 0, in, -1, a, sizeof(a), nullptr, nullptr);
		WideCharToMultiByte(CP_UTF8, 0, got.c_str(), -1, b, sizeof(b), nullptr, nullptr);
		printf("%s text \"%s\" -> \"%s\"\n", ok ? "ok    " : "FAILED", a, b);
	};
	text(L"ДВух", L"Двух");
	text(L"ДВух ПРивет PCs", L"Двух Привет PCs");
	text(L"  «ДВух»,  МОсква.", L"  «Двух»,  Москва.");
	text(L"ИПшник ДВух", L"ИПшник Двух", { L"ИПшник" });
	text(L"", L"");
	text(L"PCs and IDs", L"PCs and IDs");
	text(L"ЧТо-то и ТЕст-драйв", L"Что-то и Тест-драйв");
	// The English i alone - I (fix_lone_i): the pronoun and its short forms, signs around it; else as is.
	printf("\ni alone:\n");
	loneI = true;
	Expect(L"i", L"I");
	Expect(L"i'm", L"I'm");
	Expect(L"i've", L"I've");
	Expect(L"i'll", L"I'll");
	Expect(L"i'd", L"I'd");
	Expect(L"(i", L"(I");
	Expect(L"i,", L"I,");
	Expect(L"\"i'm", L"\"I'm");
	Expect(L"I", nullptr);        // already
	Expect(L"in", nullptr);       // a word that begins with i
	Expect(L"i.e.", nullptr);     // id est
	Expect(L"i2", nullptr);       // a variable
	Expect(L"i++", nullptr);      // code: only the signs of text around it
	Expect(L"[i", nullptr);
	Expect(L"i:", L"I:");
	Expect(L"is", nullptr);
	Expect(L"i", nullptr, { L"i" }); // learned: three undos
	// A whole text after a layout fix (1.5.16; Дмитрий, 22.10.2026: "ш цшдд" came out "i will"): each word by LoneI.
	auto lone = [](const wchar_t* in, const wchar_t* want, const std::vector<std::wstring>& exceptions = {}) {
		const std::wstring got = TwoCaps::LoneIText(in, exceptions);
		const bool ok = got == want;
		if (!ok) failed++;
		char a[256] = {}, b[256] = {};
		WideCharToMultiByte(CP_UTF8, 0, in, -1, a, sizeof(a), nullptr, nullptr);
		WideCharToMultiByte(CP_UTF8, 0, got.c_str(), -1, b, sizeof(b), nullptr, nullptr);
		printf("%s text \"%s\" -> \"%s\"\n", ok ? "ok    " : "FAILED", a, b);
	};
	lone(L"i will", L"I will");
	lone(L"so i think i'm right", L"so I think I'm right");
	lone(L"i.e. this", L"i.e. this");
	lone(L"in it is", L"in it is");
	lone(L"(i will", L"(I will");
	lone(L"i will", L"i will", { L"i" });
	lone(L"", L"");
	printf(failed ? "%d FAILED\n" : "all passed\n", failed);
	return failed ? 1 : 0;
}
