// tools\test_autoswitch.cmd: the rule of the automatic layout switch (src\AutoSwitch.h) with this computer's Windows
// dictionaries and the real US and Russian layouts, without a keyboard and without a window.
//   1. Words typed in the wrong layout must switch, words typed right must not.
//   2. Whole texts (the arguments: files in UTF-8): every word as typed right - none may switch (each one that does is
//      listed: a false switch); and the same word typed in the wrong layout - how many switch (the misses are counted).
//   3. The same in the middle of a word (AutoSwitch::DecideEarly, from the fourth letter): beginnings of words, and the
//      texts letter by letter - a word typed right must not switch at any letter, a mistyped one - at which letter.
// --rules <rules.json>: all of it with the lists of a rules file (src\RulesFile.h) instead of the built-in ones.
#include <windows.h>
#include <vector>
#include "WinDictionary.h"
#include "LayoutConvert.h"
#include "RulesFile.h"
#include "AutoSwitch.h"
#include "WordStart.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

static HKL en, ru;
static int failed = 0;
static bool noTypoGuard = false; // --noguard: without the typo check, to see what it gives
static bool noTypoThere = false; // --notypothere: without switching to a word with a typo (AutoSwitch::TypoThere)
static FILE* missLog = nullptr;  // --misslog <file>: every word typed in the wrong layout and left as is, with the reason

static std::wstring Lang(HKL lay) { return lay == en ? L"en-US" : L"ru-RU"; }

static std::string U8(const std::wstring& s) {
	if (s.empty()) return {};
	std::string out(WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr), '\0');
	WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), (int)out.size(), nullptr, nullptr);
	return out;
}

// A frequent word of the language of `lay` (lowercase), as the engine asks it at a sign (AutoSwitchLastWord:
// RareBeforeSign; no lists of frequent words for the language - frequent).
static auto FrequentThere(HKL lay) {
	return [lang = Lang(lay)](const std::wstring& w) {
		return !WordStart::Available(lang) ||
			(w.size() <= 3 ? ShortWords::Frequent(w, lang) : WordStart::IsWord(w, lang, true));
	};
}

// The engine's dictionary of a language for capitals too, and its suggestions.
static auto SpellEvenCaps(HKL lay) {
	return [lang = Lang(lay)](const std::wstring& w) { return WordStart::CheckWordEvenCaps(w, lang); };
}
static auto Suggestions(HKL lay) {
	return [lang = Lang(lay)](const std::wstring& w) { return SpellCheck::Suggest(w, lang); };
}

// The engine's decision for a word typed in `lay`: switch to the other of the two layouts?
static bool Switches(const std::wstring& typed, HKL lay, size_t minLetters, const std::vector<std::wstring>& exceptions,
                     std::wstring* there = nullptr, const char** why = nullptr) {
	const HKL other = lay == en ? ru : en;
	const std::wstring alt = LayoutConvert::Convert(typed, lay, other);
	if (there) *there = alt;
	if (AutoSwitch::Address(typed, alt) &&
	    (std::any_of(typed.begin(), typed.end(), iswdigit) || WordStart::CheckWord(typed, Lang(lay)) != SpellCheck::Result::Word) &&
	    !AutoSwitch::Excepted(typed, alt, exceptions)) {
		if (why) *why = "an address";
		return true;
	}
	// As the engine (1.5.12): an abbreviation of the built-in lists, no dictionary decides it ("ГЫИ" - USB).
	if (AutoSwitch::KnownShort(typed, alt, Lang(lay), Lang(other), SpellEvenCaps(lay)) &&
	    !AutoSwitch::Excepted(typed, alt, exceptions)) {
		if (why) *why = "a known abbreviation";
		return true;
	}
	// As the engine (1.5.6): a word in CAPITALS from five letters - decided as one with a capital, not an abbreviation.
	const bool caps = AutoSwitch::CapsWord(typed, alt);
	const std::wstring typedAs = caps ? AutoSwitch::Titled(typed) : typed, altAs = caps ? AutoSwitch::Titled(alt) : alt;
	const char* skip = AutoSwitch::Skip(typedAs, altAs, minLetters, exceptions);
	if (why) *why = skip ? skip : "dictionaries";
	if (skip && (strcmp(skip, "abbreviation") == 0 || strcmp(skip, "no vowels (an abbreviation)") == 0) &&
	    !AutoSwitch::Excepted(typed, alt, exceptions) &&
	    AutoSwitch::CapsNotRussian(typed, alt, Lang(lay), Lang(other), SpellEvenCaps(lay), Suggestions(lay))) {
		if (why) *why = "capitals no Russian word has";
		return true;
	}
	if (skip) return false;
	auto spell = [](std::wstring lang) { return [lang](const std::wstring& w) { return WordStart::CheckWord(w, lang); }; };
	auto suggest = [lang = Lang(lay)](const std::wstring& w) {
		return noTypoGuard ? std::vector<std::wstring>{} : SpellCheck::Suggest(w, lang);
	};
	auto suggestThere = [lang = Lang(other)](const std::wstring& w) {
		return noTypoThere ? std::vector<std::wstring>{} : SpellCheck::Suggest(w, lang);
	};
	const char* w = AutoSwitch::DecideWhy(typedAs, altAs, spell(Lang(lay)), spell(Lang(other)), suggest, suggestThere,
	                                      ShortWords::TrustDictionary(Lang(lay)), Lang(lay));
	if (w && strcmp(w, "looks like a typo") == 0 &&
	    AutoSwitch::FrequentThereNotTypo(altAs, Lang(other), AutoSwitch::Context::Start))
		w = nullptr;
	// As the engine (1.5.16): an abbreviation of its own language before a hyphen ("PHP-yt") is not switched whole.
	if (!w && AutoSwitch::OwnAbbreviationPart(typed, alt, Lang(lay), Lang(other)))
		w = "an abbreviation of its own language before a hyphen";
	// ... and what no Russian word looks like, when there is no word there ("Ыфин" - Saby).
	if (w && strcmp(w, "not a word in the other layout") == 0 &&
	    AutoSwitch::NotRussian(typed, alt, Lang(lay), Lang(other), SpellEvenCaps(lay), Suggestions(lay))) {
		if (why) *why = "not a Russian word";
		return true;
	}
	// ... or letters that its language hardly has, and there few such (1.5.20: "ФЗЛЬшккщк" - APKMirror).
	if (w && strcmp(w, "not a word in the other layout") == 0 &&
	    AutoSwitch::Implausible(typed, alt, Lang(lay), Lang(other), SpellEvenCaps(lay), Suggestions(lay))) {
		if (why) *why = "letters unusual for its language";
		return true;
	}
	// ... or capitals no Russian word has, an abbreviation out of the lists (1.6.0: "ЫЙЕ" - SQT).
	if (w && strcmp(w, "not a word in the other layout") == 0 && !AutoSwitch::Excepted(typed, alt, exceptions) &&
	    AutoSwitch::CapsNotRussian(typed, alt, Lang(lay), Lang(other), SpellEvenCaps(lay), Suggestions(lay))) {
		if (why) *why = "capitals no Russian word has";
		return true;
	}
	if (w) {
		if (why) *why = w;
		return false;
	}
	if (why) *why = "a frequent short word as typed"; // as the engine: "5 шт" - not "5 in"
	return !AutoSwitch::FrequentAsTyped(typed, Lang(lay), alt);
}

static void Expect(const wchar_t* typed, HKL lay, bool want, size_t minLetters = 2, std::vector<std::wstring> exceptions = {}) {
	std::wstring there;
	const char* why = "";
	const bool got = Switches(typed, lay, minLetters, exceptions, &there, &why);
	const bool ok = got == want;
	if (!ok) failed++;
	printf("%s %-14s %s %-14s %s\n", ok ? "ok    " : "FAILED", U8(typed).c_str(), got ? "->" : "  ", U8(there).c_str(),
	       got ? "" : why);
}

// In the middle of a word: the engine's decision on the letters typed so far in `lay` (AutoSwitchEarly).
static AutoSwitch::EarlyVerdict EarlyDecision(const std::wstring& typed, HKL lay, size_t minLetters,
                                              const std::vector<std::wstring>& exceptions, std::wstring* there = nullptr) {
	const HKL other = lay == en ? ru : en;
	const std::wstring alt = LayoutConvert::Convert(typed, lay, other);
	if (there) *there = alt;
	if (AutoSwitch::KnownShortEarly(typed, alt, Lang(lay), Lang(other), minLetters, exceptions, SpellEvenCaps(lay)) ||
	    AutoSwitch::KnownShortBeforeHyphen(typed, alt, Lang(lay), Lang(other), minLetters, exceptions, SpellEvenCaps(lay)) ||
	    AutoSwitch::WordBeforeHyphen(typed, alt, Lang(lay), Lang(other), minLetters, exceptions))
		return { AutoSwitch::Early::Switch, nullptr };
	auto v = AutoSwitch::DecideEarly(typed, alt, minLetters, exceptions,
	                                 [l = Lang(lay)](const std::wstring& w) { return WordStart::Typed(w, l); },
	                                 [l = Lang(other)](const std::wstring& w) { return WordStart::There(w, l); });
	if (v.what == AutoSwitch::Early::Never && !AutoSwitch::Excepted(typed, alt, exceptions)) {
		const std::wstring l = WordStart::Lower(alt), code = WordStart::Lower(Lang(other).substr(0, 2));
		auto in = [&](const Rules::Words& list) {
			return std::ranges::any_of(list, [&](const std::wstring& sv) {
				return sv.size() > l.size() && sv.starts_with(l);
			});
		};
		const Rules::Lists& rules = Rules::Current();
		if (code == L"en" ? in(rules.shortEn) : code == L"ru" ? in(rules.shortRu) : false)
			v = { AutoSwitch::Early::NotYet, "a beginning of a word of Always switch" };
	}
	return v;
}

static void ExpectEarly(const wchar_t* typed, HKL lay, AutoSwitch::Early want, size_t minLetters = AutoSwitch::kEarlyMin,
                        std::vector<std::wstring> exceptions = {}) {
	std::wstring there;
	const auto v = EarlyDecision(typed, lay, minLetters, exceptions, &there);
	const bool ok = v.what == want;
	if (!ok) failed++;
	static const char* names[] = { "not yet", "SWITCH", "never" };
	printf("%s early %-10s %-10s %-8s %s\n", ok ? "ok    " : "FAILED", U8(typed).c_str(), U8(there).c_str(),
	       names[(int)v.what], v.why ? v.why : "");
}

static std::wstring ReadUtf8(const char* path);

// A typo by the next key (the key to the right on the US rows, or to the left at the row's end; letters only) at
// position `at` of the word typed in `lay`: "talking" - "yalking". Empty - no such key.
static std::wstring NeighbourTypo(const std::wstring& word, HKL lay, size_t at) {
	static const wchar_t* rows[] = { L"qwertyuiop", L"asdfghjkl", L"zxcvbnm" };
	std::wstring keys = lay == en ? word : LayoutConvert::Convert(word, lay, en);
	if (at >= keys.size() || keys.size() != word.size()) return {};
	const wchar_t c = TwoCaps::ToLower(keys[at]);
	for (const wchar_t* row : rows) {
		const wchar_t* p = wcschr(row, c);
		if (!p || !c) continue;
		const wchar_t n = p[1] ? p[1] : p - row > 0 ? p[-1] : 0;
		if (!n) return {};
		keys[at] = TwoCaps::IsUpper(keys[at]) ? (wchar_t)(UINT_PTR)CharUpperW((LPWSTR)(UINT_PTR)n) : n;
		const std::wstring back = lay == en ? keys : LayoutConvert::Convert(keys, en, lay);
		return back.size() == word.size() ? back : std::wstring{};
	}
	return {};
}

// ----- Sentences: typed word by word, as the engine decides (AutoSwitchLastWord, AutoSwitchEarly, the short words) -----
static HKL Other(HKL lay) { return lay == en ? ru : en; }
static auto Spell(HKL lay) {
	return [lang = Lang(lay)](const std::wstring& w) { return WordStart::CheckWord(w, lang); };
}

// A word on the screen: its keys (the word as meant in `meant`) and the layout it shows in now.
struct Shown {
	std::wstring keys;
	HKL meant = 0, lay = 0;
	bool fixed = false; // switched at its end: the engine marks it, the words before it are not looked at
	std::wstring Text(HKL l) const { return l == meant ? keys : LayoutConvert::Convert(keys, meant, l); }
};

// The context of a word typed in `lay` after the words `shown` (WorkerImplement: ContextBefore).
static AutoSwitch::Context ContextFor(const std::vector<Shown>& shown, HKL lay) {
	if (shown.empty()) return AutoSwitch::Context::Start;
	const Shown& prev = shown.back();
	if (prev.lay != lay) return AutoSwitch::Context::Start;
	const std::wstring text = prev.Text(lay);
	if (AutoSwitch::EndsSentence(text)) return AutoSwitch::Context::Start;
	return AutoSwitch::ContextOf(text, Lang(lay), Spell(lay), true);
}

// The short words before a switched word go with it (WorkerImplement: RetroBegin); how many words.
static int RetroConvert(std::vector<Shown>& shown, HKL lay, HKL other, bool apply = true, size_t selfLetters = 4) {
	std::vector<AutoSwitch::RetroWord> words;
	for (int i = (int)shown.size() - 1; i >= 0 && words.size() < 5; i--) {
		if (shown[i].fixed) {
			if (!words.empty()) {
				words.back().fixedAfter = true;
				words.back().sentenceBefore = shown[i].lay == lay && AutoSwitch::BreaksDesignation(shown[i].Text(lay));
			}
			break;
		}
		words.push_back({ shown[i].Text(lay), shown[i].Text(other), shown[i].lay == lay });
	}
	const size_t n = AutoSwitch::RetroCount(words, Lang(lay), Lang(other), {}, Spell(lay), selfLetters);
	if (apply)
		for (size_t k = 0; k < n; k++) shown[shown.size() - 1 - k].lay = other;
	return (int)n;
}

static HKL MeantLayout(const std::wstring& token, HKL current) {
	for (wchar_t c : token) {
		const auto s = TwoCaps::ScriptOf(c);
		if (s == TwoCaps::Script::Latin) return en;
		if (s == TwoCaps::Script::Cyrillic) return ru;
	}
	return current;
}

struct Simulated {
	std::wstring screen;
	std::vector<std::wstring> events;
};

// The sentence `tokens` (as meant, word by word) typed from the layout `start`. forgot - the user does not switch the
// layout: every word goes in the current one; else the user switches by hand to each word's own layout (the engine
// leaves a word after a manual switch alone only when it is the word it has just switched, typed again - WorkerImplement:
// ByHandAfterOurs; a sentence never types a word twice that way).
static Simulated Simulate(const std::vector<std::wstring>& tokens, HKL start, bool forgot) {
	Simulated r;
	std::vector<Shown> shown;
	HKL cur = start, boundary = 0; // boundary - the layout at the last word end (m_autoWord.lay)
	const std::vector<std::wstring> forced = { L"the", L"a" };
	for (const auto& token : tokens) {
		const HKL meant = MeantLayout(token, cur);
		if (!forgot) cur = meant;
		Shown w{ token, meant, cur };
		bool latin = false, cyrillic = false;
		for (wchar_t c : token) {
			latin = latin || TwoCaps::ScriptOf(c) == TwoCaps::Script::Latin;
			cyrillic = cyrillic || TwoCaps::ScriptOf(c) == TwoCaps::Script::Cyrillic;
		}
		// "QQ-код": typed with a manual switch inside the word - not one layout, the model cannot type it; left as is.
		const bool byHand = latin && cyrillic;
		if (!byHand) {
			// In the middle of the word.
			bool earlyDone = false;
			for (size_t k = 3; k <= token.size() && k <= AutoSwitch::kEarlyMax; k++) {
				const Shown part{ token.substr(0, k), meant, cur };
				const HKL other = Other(cur);
				const std::wstring typedPart = part.Text(cur), therePart = part.Text(other);
				if (k > 1 && typedPart.back() == L'-' && therePart.back() == L'-') earlyDone = false;
				if (earlyDone) continue;
				if (k == 3) {
					const std::wstring low = AutoSwitch::Lower(therePart);
					const bool short3 = AutoSwitch::InShortList(low, Lang(other), false);
					const bool short2h = low.size() == 3 && low[2] == L'-' && typedPart[2] == L'-' &&
						AutoSwitch::InShortList(low.substr(0, 2), Lang(other), false);
					if (!short3 && !short2h) continue;
				}
				const auto v = EarlyDecision(typedPart, cur, AutoSwitch::kEarlyMin, {});
				if (v.what == AutoSwitch::Early::Never) {
					earlyDone = true;
					continue;
				}
				if (v.what == AutoSwitch::Early::Switch) {
					const int n = RetroConvert(shown, cur, other);
					r.events.push_back(L"early " + typedPart + L" -> " + therePart +
					                   (n ? L" (+" + std::to_wstring(n) + L" before)" : L""));
					cur = other;
					w.lay = cur;
					break;
				}
			}
			// At its end.
			const HKL other = Other(cur);
			const std::wstring typed = w.Text(cur), there = w.Text(other);
			bool sw = AutoSwitch::Forced(typed, there, forced) ||
				AutoSwitch::KnownShort(typed, there, Lang(cur), Lang(other), SpellEvenCaps(cur));
			const char* why = nullptr;
			if (!sw) {
				// As the engine: CAPITALS from four letters - as a word with a capital (AutoSwitch::CapsWord; "ОЩШТ" - JOIN).
				const bool caps = AutoSwitch::CapsWord(typed, there);
				const std::wstring typedAs = caps ? AutoSwitch::Titled(typed) : typed;
				const std::wstring thereAs = caps ? AutoSwitch::Titled(there) : there;
				why = AutoSwitch::Skip(typedAs, thereAs, 2, {});
				if (!why) why = AutoSwitch::DecideWhy(typedAs, thereAs, Spell(cur), Spell(other),
				                                      [l = Lang(cur)](const std::wstring& x) { return SpellCheck::Suggest(x, l); },
				                                      [l = Lang(other)](const std::wstring& x) {
					                                      return noTypoThere ? std::vector<std::wstring>{} : SpellCheck::Suggest(x, l);
				                                      },
				                                      ShortWords::TrustDictionary(Lang(cur)), Lang(cur));
				if (why && strcmp(why, "looks like a typo") == 0) {
					const auto ctx = ContextFor(shown, cur);
					const bool partner = ctx != AutoSwitch::Context::Same && !shown.empty() &&
						AutoSwitch::Letters(shown.back().Text(cur)).core.size() >= 2 &&
						RetroConvert(shown, cur, other, false, AutoSwitch::Letters(thereAs).core.size()) > 0;
					if (AutoSwitch::FrequentThereNotTypo(thereAs, Lang(other), ctx, partner))
						why = nullptr;
				}
				if (!why && AutoSwitch::OwnAbbreviationPart(typed, there, Lang(cur), Lang(other)))
					why = "an abbreviation of its own language before a hyphen";
				if (why && strcmp(why, "not a word in the other layout") == 0 &&
				    (AutoSwitch::NotRussian(typed, there, Lang(cur), Lang(other), SpellEvenCaps(cur), Suggestions(cur)) ||
				     AutoSwitch::Implausible(typed, there, Lang(cur), Lang(other), SpellEvenCaps(cur), Suggestions(cur))))
					why = nullptr;
				if (why && (strcmp(why, "abbreviation") == 0 || strcmp(why, "no vowels (an abbreviation)") == 0 ||
				            strcmp(why, "not a word in the other layout") == 0) &&
				    AutoSwitch::CapsNotRussian(typed, there, Lang(cur), Lang(other), SpellEvenCaps(cur), Suggestions(cur)))
					why = nullptr;
				if (!why && AutoSwitch::FrequentAsTyped(typed, Lang(cur), there)) why = "a frequent short word as typed";
				if (why && (strcmp(why, "too short") == 0 || strcmp(why, "a word as typed") == 0 ||
				            strcmp(why, "a short word with a sign after it") == 0)) {
					const auto s = AutoSwitch::ShortWord(typed, there, Lang(cur), Lang(other), ContextFor(shown, cur), Spell(cur));
					const size_t nLetters = AutoSwitch::Letters(there).core.size();
					if (s == AutoSwitch::Short::Now ||
					    (s == AutoSwitch::Short::WithPartner && RetroConvert(shown, cur, other, false, nLetters)))
						why = nullptr;
				}
				sw = !why;
			}
			if (sw) {
				const int n = RetroConvert(shown, cur, other, true, AutoSwitch::Letters(there).core.size());
				r.events.push_back(typed + L" -> " + there + (n ? L" (+" + std::to_wstring(n) + L" before)" : L""));
				cur = other;
				w.lay = cur;
				w.fixed = true;
			}
		}
		shown.push_back(w);
		boundary = cur;
	}
	for (size_t i = 0; i < shown.size(); i++) r.screen += (i ? L" " : L"") + shown[i].Text(shown[i].lay);
	return r;
}

// Sentences of a text: split after . ! ? and at line ends; quotes and dashes made typeable.
static std::vector<std::vector<std::wstring>> Sentences(std::wstring text) {
	for (auto& c : text) {
		if (wcschr(L"«»„“”", c)) c = L'"';
		else if (c == L'—' || c == L'–') c = L'-';
		else if (c == L'’') c = L'\'';
		else if (c == L'…') c = L'.';
		else if (c == L' ' || c == L'\t') c = L' ';
	}
	std::vector<std::vector<std::wstring>> out;
	std::vector<std::wstring> cur;
	std::wstring word;
	auto endWord = [&] {
		if (word.empty()) return;
		const bool last = wcschr(L".!?", word.back()) != nullptr;
		cur.push_back(word);
		word.clear();
		if (last) {
			out.push_back(cur);
			cur.clear();
		}
	};
	for (wchar_t c : text) {
		if (c == L'\r' || c == L'\n') {
			endWord();
			if (!cur.empty()) out.push_back(cur), cur.clear();
		}
		else if (c == L' ')
			endWord();
		else
			word += c;
	}
	endWord();
	if (!cur.empty()) out.push_back(cur);
	return out;
}

static std::wstring Join(const std::vector<std::wstring>& tokens) {
	std::wstring s;
	for (size_t i = 0; i < tokens.size(); i++) s += (i ? L" " : L"") + tokens[i];
	return s;
}

// Every sentence typed right (nothing may switch) and, if all its words are in one alphabet, typed from the wrong
// layout (it must come out as meant).
static void SentencesReport(const char* path, size_t maxSentences) {
	auto all = Sentences(ReadUtf8(path));
	if (all.size() > maxSentences) all.resize(maxSentences);
	int right = 0, falseSentences = 0, falseSwitches = 0, wrongTyped = 0, restored = 0;
	std::vector<std::string> falses, failures;
	std::map<std::string, int> leftWords; // words left wrong in the wrong-layout run, by word
	for (const auto& tokens : all) {
		bool latin = false, cyrillic = false;
		for (const auto& t : tokens)
			for (wchar_t c : t) {
				latin = latin || TwoCaps::ScriptOf(c) == TwoCaps::Script::Latin;
				cyrillic = cyrillic || TwoCaps::ScriptOf(c) == TwoCaps::Script::Cyrillic;
			}
		if (!latin && !cyrillic) continue;
		const HKL own = latin && !cyrillic ? en : cyrillic && !latin ? ru : MeantLayout(tokens[0], ru);
		right++;
		const auto typedRight = Simulate(tokens, MeantLayout(tokens[0], own), false);
		if (!typedRight.events.empty()) {
			falseSentences++;
			falseSwitches += (int)typedRight.events.size();
			if (falses.size() < 80) {
				std::wstring e;
				for (const auto& x : typedRight.events) e += L"[" + x + L"] ";
				falses.push_back(U8(e) + " in: " + U8(typedRight.screen));
			}
		}
		if (latin && cyrillic) continue;
		wrongTyped++;
		const auto mistyped = Simulate(tokens, Other(own), true);
		const std::wstring meant = Join(tokens);
		if (mistyped.screen == meant) {
			restored++;
			continue;
		}
		// Which words stayed wrong.
		std::wstringstream a(mistyped.screen), b(meant);
		for (std::wstring x, y; a >> x && b >> y;)
			if (x != y) leftWords[U8(y)]++;
		if (failures.size() < 80) failures.push_back(U8(mistyped.screen) + "   (" + U8(meant) + ")");
	}
	printf("\n--- %s: %d sentences ---\n", path, (int)all.size());
	printf("typed right:       %d, with a switch by mistake %d (%.2f %%), switches %d\n", right, falseSentences,
	       right ? 100.0 * falseSentences / right : 0.0, falseSwitches);
	for (const auto& f : falses) printf("   false: %s\n", f.c_str());
	printf("typed from the wrong layout: %d, come out right %d (%.1f %%)\n", wrongTyped, restored,
	       wrongTyped ? 100.0 * restored / wrongTyped : 0.0);
	std::vector<std::pair<int, std::string>> left;
	for (const auto& [w, n] : leftWords) left.push_back({ n, w });
	std::sort(left.rbegin(), left.rend());
	printf("   words left wrong most often:");
	for (size_t k = 0; k < left.size() && k < 40; k++) printf(" %s(%d)", left[k].second.c_str(), left[k].first);
	printf("\n");
	for (const auto& f : failures) printf("   left: %s\n", f.c_str());
}

static std::wstring ReadUtf8(const char* path) {
	std::ifstream f(path, std::ios::binary);
	std::stringstream ss;
	ss << f.rdbuf();
	std::string s = ss.str();
	if (s.size() >= 3 && (unsigned char)s[0] == 0xEF) s.erase(0, 3);
	std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), (int)w.size());
	return w;
}

int main(int argc, char** argv) {
	SetConsoleOutputCP(CP_UTF8);
	// The word lists of WordStart.h: the program has them as resources, this test reads them from the source tree
	// (test_autoswitch.cmd runs in the project folder).
	WordStart::impl::dataDir = GetFileAttributesW(L"src\\data\\words_ru.txt") != INVALID_FILE_ATTRIBUTES
		? L"src\\data" : L"source\\SimpleSwitcher\\src\\data";
	for (int i = 1; i + 1 < argc; i++)
		if (strcmp(argv[i], "--rules") == 0) {
			std::ifstream f(argv[i + 1], std::ios::binary);
			const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
			const auto r = RulesFile::Parse(text, FS_VERSION);
			if (!r.ok) {
				printf("rules %s: %s\n", argv[i + 1], r.error.c_str());
				return 1;
			}
			printf("rules %s: version %s, %zu added, %zu removed, %zu left out\n", argv[i + 1], r.version.c_str(), r.added,
			       r.removed, r.skipped.size());
			for (const auto& s : r.skipped) printf("   left out: %s\n", s.c_str());
			Rules::Set(r.lists);
		}
	for (int i = 1; i < argc; i++)
		if (strcmp(argv[i], "--no-spellcheck") == 0) {
			SpellCheck::g_disableForTests = true;
			printf("mode: --no-spellcheck (Windows SpellCheck disabled, WordStart fallback active)\n");
		}
	en = LoadKeyboardLayoutW(L"00000409", KLF_NOTELLSHELL);
	ru = LoadKeyboardLayoutW(L"00000419", KLF_NOTELLSHELL);

	if (SpellCheck::g_disableForTests) {
		printf("--- words (no-spellcheck fallback) ---\n");
		Expect(L"ghbdtn", en, true);
		Expect(L"Ghbdtn", en, true);
		Expect(L"yt", en, true);
		Expect(L"lf", en, true);
		Expect(L",fps", en, true);
		Expect(L"руддщ", ru, true);
		Expect(L"цщкдв", ru, true);
		Expect(L"hello", en, false);
		Expect(L"привет", ru, false);
		Expect(L"/yt", en, false);
		Expect(L"--yt", en, false);
		Expect(L"kubectl", en, false);
		Expect(L"EqVert", en, false);
		Expect(L"rrgbb", en, false);
	}
	else {
	printf("--- words ---\n");
	// Typed in the English layout, meant in Russian.
	Expect(L"ghbdtn", en, true);
	Expect(L"Ghbdtn", en, true);
	Expect(L"ns", en, false);         // "ns" is an English word for the dictionary (nanoseconds)
	Expect(L"yt", en, true);
	Expect(L"lf", en, true);
	Expect(L"ghbdtn?", en, true);    // "привет,"
	Expect(L"[jxe", en, true);       // "хочу"
	Expect(L"'nj", en, true);        // "это"
	Expect(L"j,]`v", en, true);      // "объём"
	Expect(L"Vjcrdf", en, true);     // "Москва": the dictionary knows it with a capital only
	Expect(L"rjvgm.nth", en, true);  // "компьютер"
	// Typed in the Russian layout, meant in English.
	Expect(L"руддщ", ru, true);
	Expect(L"цщкдв", ru, true);
	Expect(L"Ершы", ru, true);            // "This": the typo check is for words typed in Latin letters only
	Expect(L"Еруку", ru, true);           // "There"
	Expect(L"шы", ru, true);
	Expect(L"сщьзгеук", ru, true);
	// Right as they are, or not ours to touch.
	Expect(L"hello", en, false);
	Expect(L"world", en, false);
	Expect(L"привет", ru, false);
	Expect(L"Москва", ru, false);
	Expect(L"z", en, false);              // one letter: "я" or "z"
	Expect(L"GHBDTN", en, true);          // CAPITALS from five letters: a word (1.5.6, "ЗИМА ВОЗМЕЗДИЯ")
	Expect(L"DJPVTPLBZ", en, true);
	Expect(L"ВОЗМЕЗДИЯ", ru, false);      // typed right
	Expect(L"ГЫИ", ru, true);             // shorter: an abbreviation of the built-in list (1.5.12, Dmitry): USB
	Expect(L"гыи", ru, true);
	Expect(L"ЗВАб", ru, true);            // "PDF,": a sign after it
	Expect(L"Шзб", ru, true);             // "Ip,": two letters and a sign (Dmitry 07.11.2026) - no word starts with "шз"
	Expect(L"шзю", ru, true);             // "ip."
	Expect(L"Шз", ru, true);              // "Ip"
	Expect(L"зню", ru, false);            // "py." - a typo of "знаю": words start with "зн"
	Expect(L"знб", ru, false);            // "py,"
	Expect(L"ЦФКЗб", ru, true);          // "WARP,": four capitals, a word of the rules file (Dmitry 07.11.2026)
	Expect(L"API-rk.x", en, false);       // "API-ключ": not back to "ФЗШ-ключ" whole (Dmitry 10.11.2026); its tail - below
	Expect(L"LYR-ntcn", en, true);        // "ДНК-тест": whole, as before
	Expect(L"BYY", en, true);             // ИНН
	Expect(L"JJJ", en, true);             // ООО: three letters the same - the list decides
	// Russian abbreviations with dots (1.5.21, Dmitry 03.11.2026: "This b n/l/" stayed): the "/" key is the dot.
	Expect(L"n/l/", en, true);            // т.д.
	Expect(L"n/g/", en, true);            // т.п.
	Expect(L"n/t/", en, true);            // т.е.
	Expect(L"n/r/", en, true);            // т.к.
	Expect(L"N/L/", en, true);            // Т.Д.
	Expect(L"n/l/?", en, true);           // т.д., - with the comma after it
	Expect(L"lh/", en, true);             // др.
	Expect(L"lh", en, false);             // "др" without the dot - not the list
	Expect(L"n/l", en, false);            // "т.д" without the last dot - not the list
	Expect(L"a/b/", en, false);           // "ф.и." - not the list
	Expect(L"т.д.", ru, false);           // typed right
	Expect(L"Секд", ru, true);            // Ctrl: no vowels
	Expect(L"зды", ru, true);             // pls
	Expect(L"квз", ru, true);             // rdp, fs, ms, tnx, drweb: from WinnyS's list (29.10.2026)
	Expect(L"аы", ru, true);
	Expect(L"ьы", ru, true);
	Expect(L"етч", ru, true);
	Expect(L"вкцуи", ru, true);
	Expect(L"чкфн", ru, true);            // xray, github: the dictionary knows only Xray, GitHub (Dmitry, 29.10.2026) -
	Expect(L"пшерги", ru, true);          // its first suggestion (AutoSwitch::KnownInOtherCase)
	Expect(L"шзрщту", ru, true);          // iphone
	Expect(L"дштлувшт", ru, true);        // linkedin
	Expect(L"цфеыфзз", ru, true);         // whatsapp
	Expect(L"зщцукырудд", ru, true);      // powershell
	Expect(L"тыдщщлгз", ru, true);        // nslookup, tracert, ok, big, web, wav - without the list already
	Expect(L"щл", ru, true);
	Expect(L"ишп", ru, true);
	Expect(L"екфсуке", ru, true);
	Expect(L"цуи", ru, true);
	Expect(L"цфм", ru, true);
	Expect(L"vv", en, true);              // мм
	Expect(L"кг", ru, false);             // "ru" is typed on purpose (the keep list)
	Expect(L"см", ru, false);             // "cv"
	Expect(L"CIF", en, false);            // США: CIF is typed on purpose
	Expect(L"США", ru, false);
	Expect(L"ли", ru, false);             // "kb": "ли" is a Russian word
	Expect(L"ha", en, false);             // "рф": "ha" is an English word
	Expect(L"F4", en, false);             // no digits: "А4" is a paper size
	Expect(L"Шэь", ru, true);             // I'm: an apostrophe inside (1.5.12)
	Expect(L"вщтэе", ru, true);           // don't
	Expect(L"Дуеэы", ru, true);           // Let's
	Expect(L"шеэы", ru, true);            // it's
	Expect(L"СфзыДщсл", ru, true);        // CapsLock: two words with capitals (1.5.12)
	Expect(L"КгыеВуыл", ru, true);        // RustDesk
	Expect(L"DLYP", en, false);           // ВДНХ
	Expect(L"PBVF", en, true);            // from four letters (1.5.7, gutasiho): ЗИМА
	Expect(L"NASA", en, false);           // typed right: ТФЫФ is no word
	Expect(L"ФЗШ", ru, true);             // API (the built-in list)
	Expect(L"у-ьфшд", ru, true);          // a hyphen word with a part of one letter (1.5.6, WinnyS): e-mail
	Expect(L"f-kz", en, true);            // а-ля
	Expect(L"e-mail", en, false);
	Expect(L"ф-и", ru, false);            // "a-b": parts of one letter only
	Expect(L"ghb2", en, false);           // digits
	Expect(L"www.google.com", en, false); // signs inside in the other layout too
	Expect(L"ivan@mail.ru", en, false);
	Expect(L"ьщашш", ru, true);           // "mofii": not an English word, but one letter from one (TypoThere)
	Expect(L"нфдлштп", ru, true);         // "yalking": "talking" with the key next to "t" (TypoThere)
	Expect(L",elysq", en, true);          // "будный": "бедный" with a typo, starting with "," ("б")
	Expect(L",t;ysq", en, true);          // "бежный": "бедный" with ";" ("ж") next to "l" ("д")
	Expect(L"\"Next", en, false);         // "\"Next" is not "ЭТуче"
	Expect(L"ззз", ru, false);
	Expect(L"ns", en, false, 4);          // after a click in the same window: short words stay
	Expect(L"ghbdtn", en, true, 4);
	Expect(L"cv", en, false, 2, { L"см" }); // an exception in the other form
	Expect(L",s", en, true);              // "бы": one letter among signs is no word
	Expect(L"it.", en, false);            // a sign after a real word is a sign, not "шею"
	Expect(L"We,", en, false);
	Expect(L"DIB,", en, false);           // typed in capitals: an abbreviation
	Expect(L"ru", en, false);             // "кг" has no vowels: an abbreviation
	Expect(L"jyb", en, true);             // "они"
	Expect(L"ytn", en, true);             // "нет"
	Expect(L"En.", en, false);            // "Утю": the letter there comes from the full stop after a short word
	Expect(L"yjxm.", en, true);           // "ночью": the full stop is "ю", the word is long enough
	Expect(L"helo", en, false);           // a typo of "hello", not "руды"
	Expect(L"бувы", ru, false);           // a typo of "буквы": ",eds" is no English word
	Expect(L"дувх", ru, false);           // "led[": no English word ends with a bracket
	Expect(L"Руддщю", ru, true);          // "Hello.": a full stop after the word is fine
	Expect(L"еру", ru, false);            // "the", but "еру" is a Russian word for the dictionary (the letter "ер")
	Expect(L"ерую", ru, true);            // "the." - the full stop key is "ю" in the Russian layout
	Expect(L"еруб", ru, true);            // "the,"
	Expect(L"ф", ru, false);              // "a": one letter
	Expect(L"vfvf", en, true);            // "мама"
	Expect(L",elm", en, true);            // "будь": a sign first that is a letter there - not "elm"
	Expect(L"<eltn", en, true);           // "Будет": and not a typo of "elton"
	Expect(L"Bp-pf", en, true);           // "Из-за": a word with a hyphen
	Expect(L"rnj-nj", en, true);          // "кто-то"
	Expect(L"well-known", en, false);
	Expect(L"[note", en, false);          // "хтщеу": no word there
	Expect(L"`-Verb", en, false);         // "ё-Муки": a part of one letter is no word
	// What no Russian word looks like (1.5.16; Дмитрий, 22.10.2026): Ы, Ь first - the keys S, M; no word there needed.
	Expect(L"Ыфин", ru, true);            // Saby
	Expect(L"ыфин", ru, true);
	Expect(L"Ыфинб", ru, true);           // "Saby,"
	Expect(L"Ылнзу", ru, true);           // Skype
	Expect(L"Ыдфсл", ru, true);           // Slack
	Expect(L"Ьшкщ", ru, true);            // Miro
	Expect(L"Ьфшд", ru, true);            // Mail
	Expect(L"ЫЕУФЬ", ru, true);           // STEAM
	Expect(L"Ьуыы", ru, true);            // "Mess"
	// Abbreviations in CAPITALS - by the built-in list (1.5.16: guessing them by Ы, Й, Щ switched typos in capitals).
	Expect(L"АИЩ", ru, true);             // FBO
	Expect(L"АИЫ", ru, true);             // FBS
	Expect(L"ВИЫ", ru, true);             // DBS
	Expect(L"ЫЛГ", ru, true);             // SKU
	Expect(L"ЫЫВ", ru, true);             // SSD
	Expect(L"ЫЬЫ", ru, true);             // SMS
	Expect(L"ЬМЗ", ru, true);             // MVP
	Expect(L"КЩШ", ru, true);             // ROI
	Expect(L"ЩУЬ", ru, true);             // OEM
	Expect(L"ЫЙД", ru, true);             // SQL
	// Left alone.
	Expect(L"ыыы", ru, false);            // laughing
	Expect(L"ыых", ru, false);
	Expect(L"ЫЫЫ", ru, false);
	Expect(L"ыв", ru, false);             // two letters
	Expect(L"ЗЫ", ru, false);             // P.S.
	Expect(L"ЩИТ", ru, false);            // Russian words in capitals
	Expect(L"ЙОГА", ru, false);
	Expect(L"МЫЛО", ru, false);
	Expect(L"ВСЕЙ", ru, false);
	Expect(L"КРЫМ", ru, false);
	Expect(L"ЩУКА", ru, false);
	Expect(L"Щит", ru, false);
	Expect(L"ЩЕЛКОВО", ru, false);
	Expect(L"ЪУЪ", ru, false);            // "]e]": not letters there
	Expect(L"ОЩШТ", ru, true);            // JOIN: four capitals - a word ("Join"), not by Щ
	// Typos of Russian words (the review, 25.10.2026).
	Expect(L"ДНЕЬ", ru, false);           // ДЕНЬ in capitals with a slip: not "LYTM"
	Expect(L"ЕЩК", ru, false);            // ЕЩЕ: not "TOR"
	Expect(L"ВСЙЕ", ru, false);           // ВСЕЙ: not "DCQT"
	// Capitals no Russian word has: an abbreviation out of the lists (Dmitry 10.11.2026: "ЫЙЕ" - SQT).
	Expect(L"ЫЙЕ", ru, true);             // SQT
	Expect(L"ЫЙЕю", ru, true);            // "SQT."
	Expect(L"ЫЙЕЖ", ru, true);            // "SQT:"
	Expect(L"ЬЙЕЕ", ru, true);            // MQTT
	Expect(L"ЫЬИ", ru, true);             // SMB: of the list (the dictionary offers ЧЬИ)
	Expect(L"ЩЫЫ", ru, true);             // OSS
	Expect(L"ЙЩЫ", ru, true);             // QOS
	Expect(L"ЬЙ", ru, false);             // two letters: by the lists only
	Expect(L"ТЫЬ", ru, false);
	Expect(L"ВЫЙ", ru, false);
	Expect(L"ЙЕЫ", ru, false);
	Expect(L"ЩАЫ", ru, false);
	Expect(L"ЕЫЬ", ru, false);
	Expect(L"ЬЫ", ru, true);              // MS: of the list
	Expect(L"ЙОД", ru, false);
	Expect(L"ЩИТ", ru, false);
	Expect(L"ЩЕЬ", ru, false);
	Expect(L"ЫЫЫ", ru, false);            // laughter
	Expect(L"ЫГЫ", ru, false);
	Expect(L"МФЦ", ru, false);            // a Russian abbreviation out of the lists: not "VAW"
	Expect(L"ЦСКА", ru, false);           // not "WCRF"
	Expect(L"МЧС", ru, false);
	Expect(L"СЫН", ru, false);            // a word in capitals
	Expect(L"ДЕНЬ", ru, false);
	Expect(L"МЫЛ", ru, false);
	Expect(L"СЫНЬ", ru, false);           // a slip in a word in capitals
	Expect(L"МЫЬ", ru, false);            // МЫТЬ
	Expect(L"ыунт", ru, false);           // "seyn": a typo of "фунт" - S is next to A
	Expect(L"ьуман", ru, false);          // "mevfy": "туман" - M is next to N
	Expect(L"ьулдем", ru, false);         // "mekltv": "будем" with two typos - M is next to the comma (Б), and an extra Л
	Expect(L"ызнаю", ru, false);          // "spyf.": "узнаю" - the whole word is checked, not "ызна"
	Expect(L"ынок", ru, false);           // "syjr": "рынок" without its first letter
	Expect(L"ыну", ru, false);            // "sye": "сыну"
	// Letters its language hardly has, there few such (1.5.20; Дмитрий's journal, 28.10.2026: names and words with an
	// abbreviation, which no dictionary knows - "у Caramba Switcher они бы переключились").
	Expect(L"ФЗЛЬшккщк", ru, true);       // APKMirror
	Expect(L"ФЗЛЬшккщкы", ru, true);      // APKMirrors
	Expect(L"ФЗЛГзвфеук", ru, true);      // APKUpdater
	Expect(L"ФЗЛЗгку", ru, true);         // APKPure
	Expect(L"фзльшккщк", ru, true);
	Expect(L"Вшфвщс", ru, true);          // Diadoc
	Expect(L"ГтшпуеГШ", ru, true);        // UnigetUI
	Expect(L"гвфаа", ru, true);           // udaff
	Expect(L"ШтЫфдуы", ru, true);         // InSales
	Expect(L"млгымшдд", ru, true);        // vkusvill
	Expect(L"Vjcvtnhj", en, true);        // Мосметро
	Expect(L"Bpdbvbyb", en, true);        // "Извимини", a typo in Russian
	Expect(L"фив", ru, true);             // abd
	Expect(L"еив", ru, true);             // tbd
	Expect(L"ещд", ru, true);             // tol
	Expect(L"ыещ", ru, true);             // sto
	Expect(L"иьз", ru, true);             // bmp
	Expect(L"цуиз", ru, true);            // webp
	Expect(L"ьлм", ru, true);             // mkv
	Expect(L"фмш", ru, true);             // avi
	Expect(L"фзл", ru, true);             // apk
	Expect(L"чды", ru, true);             // xls
	Expect(L"ззе", ru, true);             // ppt
	Expect(L"кеа", ru, true);             // rtf
	Expect(L"еюьу", ru, true);            // t.me (Address)
	Expect(L"июля", ru, false);           // "b.kz", but "июля" is a Russian word
	Expect(L"зрщещюозп", ru, true);       // photo.jpg
	Expect(L"шьфпуюиьз", ru, true);       // image.bmp
	Expect(L"мшвущюьз4", ru, true);       // video.mp4
	Expect(L"фксршмую7я", ru, true);      // archive.7z
	// Left alone: its own language, drawn out, a syllable again and again, a typo of its own, an abbreviation in Latin.
	for (const wchar_t* typed : { L"гифка", L"гифки", L"шшшшш", L"сыыыр", L"ууааа", L"лучще", L"мыщцы", L"слышишы",
	                              L"вашы", L"кринж", L"зашквар", L"залипать", L"загуглить", L"скриншотить", L"репостнуть",
	                              L"деплоить", L"фулфилмент", L"Гринвуд", L"Кохановича", L"Озон", L"Вайлдберриз" })
		Expect(typed, ru, false);
	for (const wchar_t* typed : { L"blblblbl", L"nginx", L"chmod", L"vcpkg", L"wxWidgets", L"xaml", L"msbuild",
	                              L"systemctl", L"journalctl", L"nslookup", L"winget", L"ripgrep", L"truestats", L"mofii",
	                              L"Wildberries", L"Diadoc", L"ComfyUI", L"Ollama", L"FluentSwitcher", L"lparam",
	                              L"nullptr", L"wstring", L"strlen" })
		Expect(typed, en, false);
	// Words with a hyphen and an abbreviation (1.5.16, 1.6.0): one of its own language typed on purpose stays, a known one there
	// goes ("PHP-yt" whole is not "ЗРЗ-не" - its tail is switched alone, below).
	Expect(L"PHP-yt", en, false);
	Expect(L"POST-pfghjc", en, false);    // POST-запрос: POST stays, only the tail switches
	Expect(L"USER-frrfeyn", en, false);   // USER-аккаунт
	Expect(L"HR-lbhtrnjh", en, false);    // HR-директор
	Expect(L"QR-rjl", en, false);         // QR-код
	Expect(L"VLESS-rk.x", en, false);     // VLESS-ключ
	Expect(L"QUIC-nhfabr", en, false);    // QUIC-трафик
	Expect(L"key-afqk", en, false);       // key-файл
	Expect(L"net-ctnm", en, false);       // net-сеть
	Expect(L"put-pfghjc", en, false);     // put-запрос
	Expect(L"led-'rhfy", en, false);      // led-экран
	Expect(L"LYR-ntcn", en, true);        // ДНК-тест
	Expect(L"Dj-gthds[", en, true);       // Во-первых
	Expect(L"ФШ-зщцукув", ru, true);      // AI-powered
	Expect(L"щге-ща-еру-ищч", ru, true);  // out-of-the-box
	Expect(L"шт-рщгыу", ru, true);        // in-house
	// Russian abbreviations whose keys in English are punctuation or 2-letter chemical/SI codes (audit 10.11.2026).
	Expect(L"C<G", en, true);             // СБП
	Expect(L"c,g", en, true);             // сбп
	Expect(L"H:L", en, true);             // РЖД
	Expect(L"h;l", en, true);             // ржд
	Expect(L":R{", en, true);             // ЖКХ
	Expect(L";r[", en, true);             // жкх
	Expect(L"CG<", en, true);             // СПБ
	Expect(L"W<", en, true);              // ЦБ
	Expect(L"V<", en, true);              // МБ
	Expect(L"U<", en, true);              // ГБ
	Expect(L"R<", en, true);              // КБ
	Expect(L"N<", en, true);              // ТБ
	Expect(L"TC", en, true);              // ЕС
	Expect(L"KR", en, true);              // ЛК
	Expect(L"RG", en, true);              // КП
	Expect(L"GY", en, true);              // ПН
	Expect(L"\"WG", en, true);            // ЭЦП
	Expect(L"\"LJ", en, true);            // ЭДО
	Expect(L"CL\"R", en, true);           // СДЭК
	Expect(L"C<BC", en, true);            // СБИС
	Expect(L"VAW", en, true);             // МФЦ
	Expect(L"WCRF", en, true);            // ЦСКА
	Expect(L"VXC", en, true);             // МЧС
	Expect(L"LYR", en, true);             // ДНК
	Expect(L"v,", en, false);             // Latin letter with comma: not "мб"
	Expect(L"cg,", en, false);            // not "спб"
	Expect(L"TU\"", en, false);           // closing quote: not "ЕГЭ"
	// Tech tokens with digits, slashes and new extensions/abbreviations (audit 10.11.2026).
	Expect(L"ЙК", ru, true);              // QR
	Expect(L"ЫШЬ", ru, true);             // SIM
	Expect(L"МДУЫЫ", ru, true);           // VLESS
	Expect(L"ФЦП", ru, true);             // AWG
	Expect(L"ШЕ", ru, true);              // IT
	Expect(L"ещьд", ru, true);            // toml
	Expect(L"ньд", ru, true);             // yml
	Expect(L"адфс", ru, true);            // flac
	Expect(L"ЬЗ3", ru, true);             // MP3
	Expect(L"ЬЗ3б", ru, true);            // MP3,
	Expect(L"И2И", ru, true);             // B2B
	Expect(L"В2С", ru, true);             // D2C
	Expect(L"ГЕА-8", ru, true);           // UTF-8
	Expect(L"ч64", ru, true);             // x64
	Expect(L"2АФ", ru, true);             // 2FA
	Expect(L"ГШ.ГЧ", ru, true);           // UI/UX
	Expect(L"ЕСЗ.ШЗ", ru, true);          // TCP/IP
	Expect(L"СШ.СВ", ru, true);           // CI/CD
	Expect(L",|e", en, true);             // б/у
	Expect(L"h|c", en, true);             // р/с
	Expect(L"r|c", en, true);             // к/с
	Expect(L"7я", ru, false);             // "семья", not 7z
	Expect(L"А4", ru, false);             // paper size, not F4
	Expect(L"шею", ru, false);            // Russian word "шею", not "it."
	Expect(L"и.д", ru, false);            // Russian initials, not "b/l"
	Expect(L"з.д", ru, false);            // not "p/l"
	Expect(L"'rdfqhbyu", en, true);       // эквайринг (' maps to э)
	Expect(L"дув", ru, true);             // led ("дув" is in not_word_ru)
	Expect(L"[f,", en, false);            // "[f," in code ([f, g]), not "хаб"
	Expect(L"VNC", en, false);            // VNC stays VNC, not МТС
	// LooksLikeTypo noise cleanup (1.6.2): split words ("ds it"), proper nouns/acronyms ("Rajat", "Gibb", "PBS") and rare
	// words out of words_en_common.txt ("gibe", "duple") no longer block Russian words, while real English typos stay safe.
	Expect(L"dsit", en, true);            // выше (not "ds it" / "Dusit")
	Expect(L"dsit/", en, true);           // выше.
	Expect(L"rjat", en, true);            // кофе (not "Rajat")
	Expect(L"rjat?", en, true);           // кофе,
	Expect(L"Rjat", en, true);            // Кофе
	Expect(L"RJAT", en, true);            // КОФЕ
	Expect(L"gbde", en, true);            // пиву (not "Gbe")
	Expect(L"gbib", en, true);            // пиши (not "Gibb")
	Expect(L"Gbib", en, true);            // Пиши
	Expect(L"gbie", en, true);            // пишу (not "gibe")
	Expect(L"pbvs", en, true);            // зимы (not "PBS")
	Expect(L"PBVS", en, true);            // ЗИМЫ
	Expect(L"djple[/", en, true);         // воздух. (not "duple")
	Expect(L"bltz[", en, true);           // идеях (`[` is Cyrillic х: a.end > t.end)
	// Everyday target words (words_ru_often.txt, 900+ occurrences) switch outside English context (1.6.3; gutasiho & Dmitry,
	// 15.11.2026: "botn" - "ищет", "boen" - "ищут"), while isolated English typos hitting rare Russian forms stay untouched.
	Expect(L"botn", en, true);            // ищет (alone / start of line)
	Expect(L"botn/", en, true);           // ищет.
	Expect(L"Botn", en, true);            // Ищет
	Expect(L"BOTN", en, true);            // ИЩЕТ
	Expect(L"boen", en, true);            // ищут
	Expect(L"iner", en, true);            // штук
	Expect(L"bltz", en, true);            // идея
	Expect(L"genm", en, true);            // путь
	Expect(L"buhs", en, true);            // игры
	Expect(L"pder", en, true);            // звук
	Expect(L"hert", en, true);            // руке
	Expect(L"hekm", en, true);            // руль
	Expect(L"ntoe", en, false);           // typo of "note" (vs rare "тещу")
	Expect(L"nmae", en, false);           // typo of "name" (vs "тьфу")
	Expect(L"Nere", en, false);           // typo of "Mere" (vs "Туку")
	Expect(L"abve", en, false);           // typo of "above" (vs "фиму")
	Expect(L"first-botn", en, false);     // typo of "first-born" stays untouched
	// 1.6.11 Pack 06 quick wins: ",fps" -> "базы", compound Russian hyphens, technical leading prefixes,
	// Birman quotes, and the 3 deferred false positives (kubectl, EqVert, rrgbb).
	Expect(L",fps", en, true);                 // базы (leading comma becomes letter б: a.begin < t.begin)
	Expect(L"j,jhjnyj-cfkmljde.", en, true);   // оборотно-сальдовую (compound hyphenated word)
	Expect(L"njhujdj-ghjvsiktyysq", en, true); // торгово-промышленный
	Expect(L"/yt", en, false);                 // technical prefixes stay untouched
	Expect(L"--yt", en, false);
	Expect(L"#yt", en, false);
	Expect(L"@yt", en, false);
	Expect(L"$yt", en, false);
	Expect(L"_yt", en, false);
	Expect(L"**yt**", en, false);
	Expect(L"«ghbdtn»", en, true);             // Birman quotes: «привет»
	Expect(L"(ghbdtn)", en, true);
	Expect(L"kubectl", en, false);             // no multi-word Suggest in TypoThere
	Expect(L"EqVert", en, false);              // no Cyrillic CamelWords split ("Уй" + "Муке")
	Expect(L"rrgbb", en, false);               // FingerSlip guard in TypoThere ("ккпии" vs "копии")
	// CapsLock Retro: "XNJ NS [JXTIM" -> "ЧТО ТЫ ХОЧЕШЬ"
	{
		std::vector<AutoSwitch::RetroWord> capsWords = {
			{ L"NS", L"ТЫ", true, false, false, true },
			{ L"XNJ", L"ЧТО", true, false, false, true },
		};
		const size_t n = AutoSwitch::RetroCount(capsWords, L"en-US", L"ru-RU", {}, Spell(en), 6);
		const bool ok = n == 2;
		if (!ok) failed++;
		printf("%s %-14s %s (count=%zu)\n", ok ? "ok    " : "FAILED", "XNJ NS [JXTIM", ok ? "CapsLock Retro takes both" : "CapsLock Retro failed", n);
	}
	// At a sign, in the middle of typing: a letter that is a sign there ends a frequent word only (1.5.16; Дмитрий's journal,
	// 22-23.10.2026: a typo in a Russian word with Ж (;), Б (,), Ю (.) is not a rare English word). Words with a sign or a
	// capital inside are not judged so (the review: "ПшеРгию" - "GitHub." stayed).
	for (auto [typed, want] : { std::pair<const wchar_t*, bool>{ L"Нуцж", true }, { L"Удж", true }, { L"Яндж", true },
	                            { L"Руддщю", false }, { L"ПшеРгию", false }, { L"Шэьб", false }, { L"вщтэею", false },
	                            { L"у-ьфшдб", false } }) {
		const std::wstring there = LayoutConvert::Convert(typed, ru, en);
		const bool got = AutoSwitch::RareBeforeSign(typed, there, FrequentThere(en));
		if (got != want) failed++;
		printf("%s at a sign %-10s %-10s %s\n", got == want ? "ok    " : "FAILED", U8(typed).c_str(), U8(there).c_str(),
		       got ? "waits: a rare word there" : "may switch");
	}
	// A word with a hyphen where only the part after it is in the wrong layout: that part alone (1.5.16; Дмитрий,
	// 25.10.2026: "legacy-yfcnhjqrb").
	for (auto [typed, lay, want] : { std::tuple<const wchar_t*, HKL, size_t>{ L"legacy-yfcnhjqrb", en, 7 },
	                                 { L"PHP-yt", en, 4 }, { L"(legacy-yfcnhjqrb", en, 8 }, { L"legacy-mode", en, 0 },
	                                 { L"у-ьфшд", ru, 0 }, { L"ghbdtn-vbh", en, 0 },
	                                 { L"TCP-cthdth", en, 4 }, { L"MCP-cthdth", en, 4 },
	                                 { L"API-rk.x", en, 4 }, { L"API-rk.x/", en, 4 },
	                                 { L"POST-pfghjc", en, 5 }, { L"USER-frrfeyn", en, 5 },
	                                 { L"HR-lbhtrnjh", en, 3 }, { L"QR-rjl", en, 3 },
	                                 { L"VLESS-rk.x", en, 6 }, { L"QUIC-nhfabr", en, 5 },
	                                 { L"key-afqk", en, 4 }, { L"net-ctnm", en, 4 },
	                                 { L"put-pfghjc", en, 4 }, { L"led-'rhfy", en, 4 },
	                                 { L"github-htgjpbnjhbq", en, 7 }, { L"linux-cthdth", en, 6 },
	                                 { L"mofii-rkfdbfnehf", en, 6 }, { L"Saby-jnx`n", en, 5 },
	                                 { L"VIP-rkbtyn", en, 4 }, { L"телеграм-ище", ru, 9 },
	                                 { L"USB-C-rf,tkm", en, 6 }, { L"API-'ylgjbyn", en, 4 },
	                                 { L"USB-hfp]`v", en, 4 } }) {
		const HKL other = lay == en ? ru : en;
		const std::wstring there = LayoutConvert::Convert(typed, lay, other);
		auto tailSwitches = [&](const std::wstring& ty, const std::wstring& th) {
			return Switches(ty, lay, 2, {}) || AutoSwitch::ShortTail(ty, th, Lang(lay), Lang(other));
		};
		const size_t got = AutoSwitch::HyphenTail(typed, there, Lang(lay), SpellEvenCaps(lay), tailSwitches, Lang(other));
		if (got != want) failed++;
		printf("%s hyphen tail %-18s %-18s from %d\n", got == want ? "ok    " : "FAILED", U8(typed).c_str(), U8(there).c_str(),
		       (int)got);
	}
	// A word with a hyphen where only the part before it is in the wrong layout: that part alone (audit 10.11.2026:
	// "ШЗ-адрес" - "IP-адрес", "ПшеРги-репозиторий" - "GitHub-репозиторий").
	for (auto [typed, lay, want] : { std::tuple<const wchar_t*, HKL, size_t>{ L"ШЗ-адрес", ru, 2 },
	                                 { L"ГШ-элемент", ru, 2 }, { L"ФШ-агент", ru, 2 }, { L"ШЕ-отдел", ru, 2 },
	                                 { L"ПшеРги-репозиторий", ru, 6 }, { L"Цуи-сайт", ru, 3 },
	                                 { L"Цш-Аш-роутер", ru, 5 }, { L"у-ьфшд-адрес", ru, 6 },
	                                 { L"дув-экран", ru, 3 }, { L"C<G-pay", en, 3 },
	                                 { L"\"LJ-doc", en, 3 }, { L"CL\"R-box", en, 4 },
	                                 { L"dj-set", en, 0 }, { L"ns-record", en, 0 },
	                                 { L"vs-code", en, 0 }, { L"yt-dlp", en, 0 }, { L"ин-лайн", ru, 0 } }) {
		const HKL other = lay == en ? ru : en;
		const std::wstring there = LayoutConvert::Convert(typed, lay, other);
		auto headSwitches = [&](const std::wstring& ty, const std::wstring& th) {
			return Switches(ty, lay, 3, {});
		};
		const size_t got = AutoSwitch::HyphenHead(typed, there, Lang(lay), SpellEvenCaps(lay), headSwitches, Lang(other));
		if (got != want) failed++;
		printf("%s hyphen head %-18s %-18s to %d\n", got == want ? "ok    " : "FAILED", U8(typed).c_str(), U8(there).c_str(),
		       (int)got);
	}

	// A word of "switch always" typed whole is switched at once unless a word of its own language begins so
	// (WorkerImplement::AutoSwitchEarly): in CAPITALS asked as with a capital - the dictionary takes any capitals (1.5.16:
	// the learned FBO, "АИЩ", waited for the space).
	for (auto [letters, want] : { std::pair<const wchar_t*, bool>{ L"АИЩ", false }, { L"АИЫ", false }, { L"Аищ", false },
	                              { L"РЕЕ", true }, { L"рее", true }, { L"ПРИВЕТ", true } }) {
		const bool got = WordStart::TypedEvenCaps(letters, L"ru-RU");
		if (got != want) failed++;
		printf("%s typed %-8s %s\n", got == want ? "ok    " : "FAILED", U8(letters).c_str(),
		       got ? "a word or its beginning" : "no Russian word begins so");
	}

	// The "switch always" list (as the words should be).
	auto forced = [](const wchar_t* typed, const wchar_t* there, bool want) {
		const bool got = AutoSwitch::Forced(typed, there, { L"the", L"a" });
		if (got != want) failed++;
		printf("%s forced %-6s -> %-6s %s\n", got == want ? "ok    " : "FAILED", U8(typed).c_str(), U8(there).c_str(), got ? "yes" : "no");
	};
	forced(L"еру", L"the", true);
	forced(L"Еру", L"The", true);
	forced(L"еру.", L"the/", true);   // the Russian full stop after it
	forced(L"ф", L"a", true);
	forced(L"the", L"еру", false);    // typed right: stays
	forced(L"a", L"ф", false);
	forced(L"руддщ", L"hello", false); // not in the list: the dictionaries decide
	// A word of "Always switch" that begins a longer word of "Never switch" waits for the end (Дмитрий, 26.10.2026).
	auto ahead = [](const wchar_t* typed, const wchar_t* there, const std::vector<std::wstring>& exceptions, bool want) {
		const bool got = AutoSwitch::ExceptionAhead(typed, there, exceptions);
		if (got != want) failed++;
		printf("%s ahead  %-8s -> %-8s %s\n", got == want ? "ok    " : "FAILED", U8(typed).c_str(), U8(there).c_str(),
		       got ? "waits: a longer exception" : "no");
	};
	ahead(L"Гранде", L"Uhfylt", { L"Uhfyltt" }, true);  // "Грандее" in Never switch
	ahead(L"Гранде", L"Uhfylt", { L"Грандее" }, true);  // the same in the other layout
	ahead(L"Грандее", L"Uhfyltt", { L"Uhfylt" }, false); // the exception is shorter: Always switch at once
	ahead(L"Гранде", L"Uhfylt", { L"Uhfylt" }, false);  // the same word: Excepted decides
	ahead(L"еру", L"the", { L"cv" }, false);
	// Which "Always switch" entries leave the list when the word goes into "Never switch" (one word - one list, 1.5.19).
	auto covered = [](const wchar_t* typed, const wchar_t* there, const wchar_t* word, const std::vector<std::wstring>& forced,
	                  const std::vector<std::wstring>& want) {
		const auto got = AutoSwitch::ForcedCoveredBy(typed, there, word, forced);
		if (got != want) failed++;
		std::string list;
		for (const auto& g : got) list += (list.empty() ? "" : ", ") + U8(g);
		printf("%s leaves  %-8s -> %-8s exception %-6s: %s\n", got == want ? "ok    " : "FAILED", U8(typed).c_str(),
		       U8(there).c_str(), U8(word).c_str(), list.empty() ? "(none)" : list.c_str());
	};
	covered(L"ghbdtn", L"привет", L"ghbdtn", { L"привет", L"the" }, { L"привет" });
	covered(L"ещё", L"to`", L"ещё", { L"to" }, {});            // the exception does not cover "ещ" - "to" stays
	covered(L"4звф", L"4pda", L"звф", { L"4pda" }, { L"4pda" }); // digits first: the whole word
	covered(L"ютуе", L".NET", L"ютуе", { L".NET" }, { L".NET" });
	covered(L"уес", L"etc", L"уес", { L"etc", L"etc." }, { L"etc" }); // "etc." without its dot: "уесю" still switches
	covered(L"уесю", L"etc.", L"уесю", { L"etc", L"etc." }, { L"etc." }); // with it: covered
	covered(L"ЭюТУЕ", L"\".NET", L"эютуе", { L".NET" }, {});  // in quotes: "юТУЕ" alone still switches
	// The same rule in the settings window: the exception covers the entry typed in the other layout.
	auto covers = [](const wchar_t* exception, const wchar_t* entry, const wchar_t* keys, bool want) {
		const bool got = AutoSwitch::Covers(exception, entry, keys);
		if (got != want) failed++;
		printf("%s covers  %-8s %-8s (%s) %s\n", got == want ? "ok    " : "FAILED", U8(exception).c_str(), U8(entry).c_str(),
		       U8(keys).c_str(), got ? "yes" : "no");
	};
	covers(L"ещё", L"to", L"ещ", false);
	covers(L"см", L"cv", L"см", true);
	covers(L"cv", L"см", L"cv", true);
	covers(L"C#", L"с", L"c", false);   // a signed exception: only the whole word
	covers(L"уес", L"etc.", L"уесю", false);
	covers(L"звф", L"4pda", L"4звф", true);
	covers(L"привет", L"привет", L"ghbdtn", true);

	// In the middle of a word.
	printf("\n--- in the middle of a word ---\n");
	if (!WordStart::Available(L"en-US") || !WordStart::Available(L"ru-RU")) {
		printf("FAILED: no word lists (source\\SimpleSwitcher\\src\\data\\words_*.txt)\n");
		failed++;
	}
	using AutoSwitch::Early;
	ExpectEarly(L"njkm", en, Early::Switch);    // "толь(ко)"
	ExpectEarly(L"vj;y", en, Early::Switch);    // "можн(о)": ";" there is "ж"
	ExpectEarly(L"ghbd", en, Early::Switch);    // "прив(ет)"
	ExpectEarly(L"Ghbd", en, Early::Switch);
	ExpectEarly(L"rjvg", en, Early::Switch);    // "комп"
	ExpectEarly(L"штеу", ru, Early::NotYet);    // "inte(r)", but a letter before - "ште" (штекер, штепсель)
	ExpectEarly(L"штеук", ru, Early::Switch);   // "inter"
	ExpectEarly(L"ыщьу", ru, Early::Switch);    // "some" - the example in the settings window
	ExpectEarly(L"ыекш", ru, Early::Switch);    // "stri(ng)"
	ExpectEarly(L"руддщ", ru, Early::Switch);   // "hello"
	ExpectEarly(L"рудд", ru, Early::NotYet);    // "руд" a letter before - a beginning of a Russian word ("руда")
	ExpectEarly(L"njk", en, Early::NotYet);     // three letters: too early
	// An abbreviation of the list and a hyphen: the part has ended, switched at the hyphen (Dmitry 08.11.2026, 10.11.2026).
	ExpectEarly(L"ЕСЗ-", ru, Early::Switch);    // "TCP-(сервер)"
	ExpectEarly(L"ЬСЗ-", ru, Early::Switch);    // "MCP-"
	ExpectEarly(L"зва-", ru, Early::Switch);    // "pdf-": "зва" begins "звать", but the hyphen ended it
	ExpectEarly(L"ШЗ-", ru, Early::Switch);     // "IP-" (two letters + hyphen)
	ExpectEarly(L"ГШ-", ru, Early::Switch);     // "UI-"
	ExpectEarly(L"ФШ-", ru, Early::Switch);     // "AI-"
	ExpectEarly(L"ШЕ-", ru, Early::Switch);     // "IT-"
	ExpectEarly(L"BG-", en, Early::Switch);     // "ИП-"
	ExpectEarly(L"W<-", en, Early::Switch);     // "ЦБ-"
	ExpectEarly(L"C<G-", en, Early::Switch);    // "СБП-"
	ExpectEarly(L"CL\"R-", en, Early::Switch);  // "СДЭК-"
	ExpectEarly(L"\"LJ-", en, Early::Switch);   // "ЭДО-"
	ExpectEarly(L"ПшеРги-", ru, Early::Switch); // "GitHub-" (WordBeforeHyphen)
	ExpectEarly(L"Цуи-", ru, Early::Switch);    // "Web-"
	ExpectEarly(L"Цш-Аш-", ru, Early::Switch);  // "Wi-Fi-"
	ExpectEarly(L"у-ьфшд-", ru, Early::Switch); // "e-mail-"
	ExpectEarly(L"Ыфин-", ru, Early::Switch);   // "Saby-"
	ExpectEarly(L"ЕСЗ-", ru, Early::Never, AutoSwitch::kEarlyMin + 1); // after a click: could be the middle of a word
	ExpectEarly(L"кто-", ru, Early::Never);     // "rnj-": not an abbreviation of the list
	ExpectEarly(L"телеграм-", ru, Early::Never);
	ExpectEarly(L"русско-", ru, Early::Never);
	ExpectEarly(L"еруу", ru, Early::NotYet);    // "еру" is a Russian word for the dictionary
	ExpectEarly(L"then", en, Early::NotYet);
	ExpectEarly(L"inte", en, Early::NotYet);
	ExpectEarly(L"прив", ru, Early::NotYet);
	ExpectEarly(L"толь", ru, Early::NotYet);
	ExpectEarly(L"луше", ru, Early::NotYet);    // a typo of "лучше": "keit" is no beginning
	ExpectEarly(L"ыек", ru, Early::NotYet);     // "str": no vowels yet
	ExpectEarly(L"ghbd", en, Early::NotYet, 5); // after a click: from the fifth letter
	ExpectEarly(L"GHBD", en, Early::NotYet);    // four capitals: an abbreviation so far
	ExpectEarly(L"GHBDT", en, Early::Switch);   // five: "ПРИВЕ(Т)" (1.5.11; Maz: "PFVJHJPRF" - "ЗАМОРОЗКА")
	ExpectEarly(L"PFVJH", en, Early::Switch);
	ExpectEarly(L"ЫЩЬУЕ", ru, Early::Switch);   // "SOMET(HING)"
	ExpectEarly(L"HTTPS", en, Early::NotYet);   // typed right
	ExpectEarly(L"ПРИВЕ", ru, Early::NotYet);
	ExpectEarly(L"GHBD", en, Early::NotYet, 5); // after a click: from the fifth letter as well
	ExpectEarly(L"GHbd", en, Early::Never);     // capitals inside: LShift, or ДВе ЗАглавные - the end of the word decides
	ExpectEarly(L"LShi", en, Early::Never);
	ExpectEarly(L"gh2d", en, Early::Never);
	ExpectEarly(L"wwwd", en, Early::Never);
	ExpectEarly(L"ш.фы", ru, Early::Never);     // "i/as": a sign there
	ExpectEarly(L"mofi", en, Early::NotYet, 4, { L"mofii" }); // typing an exception
	ExpectEarly(L"lshi", en, Early::NotYet, 4, { L"lsh" });   // a beginning learned from undoing
	ExpectEarly(L"<htt", en, Early::NotYet);    // "<https": not "Брее" - a sign first is for the end of the word
	ExpectEarly(L"\"cre", en, Early::NotYet);  // "\"credential": not "Эску"
	// Abbreviations and file extensions of the built-in list switched at their last letter (1.5.21-beta2; Дмитрий, 31.10.2026).
	ExpectEarly(L"иьз", ru, Early::Switch);     // bmp
	ExpectEarly(L"озп", ru, Early::Switch);     // jpg
	ExpectEarly(L"зтп", ru, Early::Switch);     // png
	ExpectEarly(L"цуиз", ru, Early::Switch);    // webp
	ExpectEarly(L"ьлм", ru, Early::Switch);     // mkv
	ExpectEarly(L"фмш", ru, Early::Switch);     // avi
	ExpectEarly(L"фзл", ru, Early::Switch);     // apk
	ExpectEarly(L"чды", ru, Early::Switch);     // xls
	ExpectEarly(L"гыи", ru, Early::Switch);     // usb
	ExpectEarly(L"ГЫИ", ru, Early::Switch);     // USB
	ExpectEarly(L"вщсч", ru, Early::Switch);    // docx
	ExpectEarly(L"BYY", en, Early::Switch);     // ИНН
	ExpectEarly(L"JJJ", en, Early::Switch);     // ООО
	ExpectEarly(L"C<G", en, Early::Switch);     // СБП (shifted punctuation key '<' -> 'Б')
	ExpectEarly(L"H:L", en, Early::Switch);     // РЖД
	ExpectEarly(L":R{", en, Early::Switch);     // ЖКХ
	ExpectEarly(L"CL\"R", en, Early::Switch);   // СДЭК
	ExpectEarly(L"C<BC", en, Early::Switch);    // СБИС
	ExpectEarly(L"\"LJ", en, Early::Never);     // leading quote: wait for '-' or space so English quotes stay safe
	ExpectEarly(L"аез", ru, Early::NotYet);     // "ftp", but one key from "вез(де)"
	ExpectEarly(L"еир", ru, Early::NotYet);     // "tbh", but one key from "кир(иллица)"
	ExpectEarly(L"реь", ru, Early::NotYet);     // "htm", but one key from "реб(ёнок)", "рел(екс)"
	ExpectEarly(L"сыы", ru, Early::NotYet);     // "css", but a doubled letter in "сы(рым)"
	ExpectEarly(L"иьз", ru, Early::NotYet, 5);  // after a click: waits for the end of the word
	// Everyday digital/service words added to *_common.txt (Дмитрий, 11.11.2026: "Zyltrc" waited for the dot).
	ExpectEarly(L"Zyltr", en, Early::Switch);   // Яндек(с)
	ExpectEarly(L"Dfqkl", en, Early::Switch);   // Вайлд(берриз)
	ExpectEarly(L"Dfncf", en, Early::Switch);   // Ватса(п)
	ExpectEarly(L"Ujcec", en, Early::Switch);   // Госус(луги)
	ExpectEarly(L"нфтв", ru, Early::Switch);    // yand(ex)
	ExpectEarly(L"пшер", ru, Early::NotYet);    // "пше(ница)" at 3 letters: waits one more key
	ExpectEarly(L"пшерг", ru, Early::Switch);   // githu(b)
	ExpectEarly(L"щящт", ru, Early::Switch);    // ozon
	Expect(L".ne,", en, true);                  // ютуб (sign at start: decided at word end via CheckWord)
	Expect(L",'rfg", en, true);                 // бэкап
	Expect(L",k.nep", en, true);                // блютуз
	// Standalone 2 letters + backtick / bracket on key (` [ ]): "dc`" -> "всё", "DC~" -> "ВСЁ", "yb[" -> "них" (GitHub #1).
	Expect(L"dc`", en, true);                   // всё
	Expect(L"Dc`", en, true);                   // Всё
	Expect(L"dc`/", en, true);                  // всё. ('/' on EN = '.' on RU)
	Expect(L"dc`?", en, true);                  // всё, ('?' on EN = ',' on RU)
	Expect(L"dc`!", en, true);                  // всё!
	Expect(L"DC~", en, true);                   // ВСЁ
	Expect(L"DC~/", en, true);                  // ВСЁ.
	Expect(L"DC~?", en, true);                  // ВСЁ,
	Expect(L"DC~!", en, true);                  // ВСЁ!
	Expect(L"yt`", en, true);                   // неё
	Expect(L"YT~", en, true);                   // НЕЁ
	Expect(L"vj`", en, true);                   // моё
	Expect(L"VJ~", en, true);                   // МОЁ
	Expect(L"yb[", en, true);                   // них
	Expect(L"YB{", en, true);                   // НИХ
	Expect(L"nt[", en, true);                   // тех
	Expect(L"NT{", en, true);                   // ТЕХ
	Expect(L"cb[", en, true);                   // сих
	Expect(L"CB{", en, true);                   // СИХ
	Expect(L"<>L:TN", en, true);                // БЮДЖЕТ
	Expect(L"K><JDM", en, true);                // ЛЮБОВЬ
	Expect(L"N~GKSQ", en, true);                // ТЁПЛЫЙ
	Expect(L"J<}~V", en, true);                 // ОБЪЁМ
	{ // CapsLock on: '`' stays '`' in EN and becomes 'Ё' in RU
		const bool ok = AutoSwitch::CapsWord(L"DC`", L"ВСЁ") && AutoSwitch::Skip(L"Dc`", L"Всё", 2, {}) == nullptr;
		if (!ok) failed++;
		printf("%s %-14s %s %-14s\n", ok ? "ok    " : "FAILED", "DC` (CapsLock)", ok ? "->" : "  ", "ВСЁ");
	}
	Expect(L"ВСЁ", ru, false);
	Expect(L"SC~", en, false);                  // ЫСЁ (typo in ВСЁ) stays
	Expect(L"T`", en, false);                   // `#Hotstring T`
	Expect(L"to`", en, false);                  // `go to`
	Expect(L"TO~", en, false);                  // ~GO TO~
	Expect(L"if[", en, false);                  // if[ ... ]
	Expect(L"IF{", en, false);
	Expect(L"DC>", en, false);                  // std::vector<DC> stays (not ВСЮ)
	Expect(L"dc>", en, false);                  // vector<dc> stays (not всю)
	Expect(L"CB>", en, false);                  // vector<CB> stays (not СИЮ)
	Expect(L"<TR", en, false);                  // <TR tag stays (not БЕК)
	Expect(L"<EH>", en, false);                 // <EH> tag stays (not БУРЮ)
	Expect(L"<JKM>", en, false);                // <JKM> tag stays (not БОЛЬЮ)

	// Whole sentences: the short words by their neighbours (AutoSwitch::ContextOf, ShortWord, Retro).
	printf("\n--- sentences ---\n");
	auto sentence = [](const wchar_t* text, bool fromWrong) {
		std::vector<std::wstring> tokens;
		std::wstringstream ss(text);
		for (std::wstring w; ss >> w;) tokens.push_back(w);
		HKL own = 0; // the layout of the first word with letters
		for (const auto& t : tokens)
			if (!own && AutoSwitch::Letters(t).core.size()) own = MeantLayout(t, 0);
		if (!own) own = en;
		const auto r = Simulate(tokens, fromWrong ? Other(own) : own, fromWrong);
		const bool ok = r.screen == text && (fromWrong || r.events.empty());
		if (!ok) failed++;
		std::wstring e;
		for (const auto& x : r.events) e += L"[" + x + L"] ";
		printf("%s %s %-28s -> %-28s %s\n", ok ? "ok    " : "FAILED", fromWrong ? "wrong" : "right", U8(text).c_str(),
		       U8(r.screen).c_str(), U8(e).c_str());
	};
	// Typed from the wrong layout: must come out as meant.
	sentence(L"а можно?", true);
	sentence(L"и я тоже", true);
	sentence(L"а ты где?", true);
	sentence(L"а вы?", true);
	sentence(L"ты где?", true);
	sentence(L"у них всё есть", true);
	sentence(L"с тех пор прошло", true);
	sentence(L"в общем, работай", true);
	sentence(L"мы уже едем", true);
	sentence(L"во-первых, нет", true);
	sentence(L"кто-то звонил", true);
	sentence(L"I think so", true);
	sentence(L"a lot of work", true);
	sentence(L"в 10 минут", true);         // a number between: passed
	sentence(L"а?", true);                 // "f&": the sign is the evidence
	sentence(L"ты?", true);
	sentence(L"ты где?", true);            // "ns ult&"
	sentence(L"ты где", true);             // "ns ult": a pair
	sentence(L"чё?", true);                // "x`&": the sign after the letter of "ё"
	sentence(L"всё?", true);
	sentence(L"ещё?", true);               // "to`&": not "to"
	sentence(L"а ещё", true);
	sentence(L"а её нет", true);
	sentence(L"всё, давай", true);
	sentence(L"всё", true);
	// One-letter second partner ("tot b" - "еще и", "ye b" - "ну и", "jy b" - "он и", "иге Ш" - "but I"; Дмитрий, 11.11.2026).
	sentence(L"еще и", true);
	sentence(L"ну и", true);
	sentence(L"он и", true);
	sentence(L"мы с тобой", true);          // "vs" is English ("b vs c"), so "vs c" waits for the third word
	sentence(L"ты и", true);
	sentence(L"ты в", true);
	sentence(L"вы с", true);
	sentence(L"еще и,", true);
	sentence(L"еще и.", true);
	sentence(L"but I", true);
	sentence(L"by u", true);
	// Typed from a given layout (Latin words typed in English on purpose, the Russian ones forgotten).
	auto mixed = [](std::vector<std::wstring> tokens, const wchar_t* expected) {
		const auto r = Simulate(tokens, en, true);
		const bool ok = r.screen == expected;
		if (!ok) failed++;
		std::wstring e;
		for (const auto& x : r.events) e += L"[" + x + L"] ";
		printf("%s mixed %-28s -> %-28s %s\n", ok ? "ok    " : "FAILED", U8(expected).c_str(), U8(r.screen).c_str(),
		       U8(e).c_str());
	};
	mixed({ L"ok,", L"ты", L"где?" }, L"ok, ты где?");
	mixed({ L"type", L"C", L"длиной" }, L"type C длиной");   // "C" after an English word stays Latin
	mixed({ L"plan", L"B", L"годится" }, L"plan B годится"); // a capital - a name of something
	// A lowercase letter that is no English word, and a Russian one there ("d" - "в"), goes with the word after it even
	// after an English word (Дмитрий 07.10: "GitHub d if,kjyf[" stayed "d шаблонах").
	mixed({ L"GitHub", L"в", L"шаблонах" }, L"GitHub в шаблонах");
	mixed({ L"beta", L"и", L"всё" }, L"beta и всё");
	// "This b n/l/": the abbreviation with dots takes the "и" before it along (1.5.21, Dmitry 03.11.2026).
	mixed({ L"This", L"и", L"т.д." }, L"This и т.д.");
	mixed({ L"that", L"и", L"т.п." }, L"that и т.п.");
	mixed({ L"email,", L"сайт", L"и", L"т.д." }, L"email, сайт и т.д.");
	// A capital after the end of a sentence begins it: "North west. B gjnjve" (Дмитрий 07.10).
	mixed({ L"North", L"west.", L"И", L"потому" }, L"North west. И потому");
	mixed({ L"Done!", L"А", L"теперь" }, L"Done! А теперь");
	{ // ... and after a word the engine switched itself ("ПшеРги" - GitHub, then the layout is English)
		const auto r = Simulate({ L"GitHub", L"в", L"шаблонах" }, ru, true);
		const bool ok = r.screen == L"GitHub в шаблонах";
		if (!ok) failed++;
		printf("%s from ru %-26s -> %s\n", ok ? "ok    " : "FAILED", U8(L"GitHub в шаблонах").c_str(), U8(r.screen).c_str());
	}
	// "I" is always a capital, not a name of something: after a Russian word it goes with the English word after it (1.5.15;
	// Дмитрий, 19.10.2026: "так Ш цфы" stayed "так Ш was"). "plan B" above stays.
	for (auto [tokens, expected] : { std::pair<std::vector<std::wstring>, const wchar_t*>
			{ { L"так", L"I", L"was" }, L"так I was" }, { { L"ну", L"I", L"think" }, L"ну I think" },
			// Capitals stay with the English word after them (1.5.16-test3 took "KDE" along - and "МП", "ПВЗ" before "Ozon").
			{ { L"МП", L"Ozon" }, L"МП Ozon" }, { { L"ООО", L"Connect" }, L"ООО Connect" } }) {
		const auto r = Simulate(tokens, ru, true);
		const bool ok = r.screen == expected;
		if (!ok) failed++;
		printf("%s from ru %-26s -> %s\n", ok ? "ok    " : "FAILED", U8(expected).c_str(), U8(r.screen).c_str());
	}
	mixed({ L"TV", L"на", L"стену" }, L"TV на стену");
	mixed({ L"50", L"kb", L"будет" }, L"50 kb будет");        // after a number: a unit
	mixed({ L"USB", L"C", L"длиной" }, L"USB C длиной");      // "C" after an ALL-CAPS acronym stays Latin too
	mixed({ L"API", L"а?" }, L"API а?");                      // ALL-CAPS acronym is neutral for short words
	mixed({ L"API", L"еще", L"и" }, L"API еще и");
	{ // Exact report (Дмитрий, 11.11.2026): "подключить через API еще и Яндекс." switches right at "tot b" ("еще и").
		const auto r = Simulate({ L"подключить", L"через", L"API", L"еще", L"и", L"Яндекс." }, ru, true);
		const bool switchedAtB = r.events.size() == 2 && r.events[1].starts_with(L"b -> и");
		const bool ok = r.screen == L"подключить через API еще и Яндекс." && switchedAtB;
		if (!ok) failed++;
		std::wstring e;
		for (const auto& x : r.events) e += L"[" + x + L"] ";
		printf("%s from ru %-26s -> %s %s\n", ok ? "ok    " : "FAILED", U8(L"подключить через API еще и Яндекс.").c_str(),
		       U8(r.screen).c_str(), U8(e).c_str());
	}
	// Exact report (Дмитрий, 12.11.2026): after a word fixed at its end with sentence punctuation ("InSales?", "InSalkes?",
	// "InOut?", "\"InSales?\"", "OSS."), a capital Z at the start of the next sentence converts to "Я" along with "думал.".
	{
		const auto r = Simulate({ L"InSales?", L"Я", L"думал." }, ru, true);
		const bool earlySwitch = r.events.size() >= 2 && r.events[1].starts_with(L"early ");
		const bool ok = r.screen == L"InSales? Я думал." && earlySwitch;
		if (!ok) failed++;
		std::wstring e;
		for (const auto& x : r.events) e += L"[" + x + L"] ";
		printf("%s from ru %-26s -> %s %s\n", ok ? "ok    " : "FAILED", U8(L"InSales? Я думал.").c_str(),
		       U8(r.screen).c_str(), U8(e).c_str());
	}
	for (auto [tokens, expected] : { std::pair<std::vector<std::wstring>, const wchar_t*>
			{ { L"InSalkes?", L"Я", L"думал." }, L"InSalkes? Я думал." },
			{ { L"InOut?", L"Я", L"думал." }, L"InOut? Я думал." },
			{ { L"InOut,", L"Я", L"думал." }, L"InOut, Я думал." },
			{ { L"InSales,", L"Я", L"думал" }, L"InSales, Я думал" },
			{ { L"Так", L"InOut,", L"Я", L"думал." }, L"Так InOut, Я думал." },
			{ { L"Sales?", L"Я", L"думал." }, L"Sales? Я думал." },
			{ { L"Sales,", L"Я", L"думал." }, L"Sales, Я думал." },
			{ { L"Oops/", L"Я", L"думал" }, L"Oops/ Я думал" },
			{ { L"Note:", L"В", L"итоге" }, L"Note: В итоге" },
			{ { L"\"InSales?\"", L"Я", L"думал." }, L"\"InSales?\" Я думал." },
			{ { L"OSS.", L"Я", L"думал." }, L"OSS. Я думал." },
			{ { L"ВСЁ" }, L"ВСЁ" },
			{ { L"InSales?", L"а?" }, L"InSales? а?" },
			{ { L"Sales?", L"а?" }, L"Sales? а?" },
			{ { L"IP", L"а?" }, L"IP а?" },
			{ { L"InSales?", L"еще", L"и" }, L"InSales? еще и" },
			{ { L"InSales", L"B", L"годится" }, L"InSales B годится" },
			{ { L"IP", L"C", L"длиной" }, L"IP C длиной" } }) {
		const auto r = Simulate(tokens, ru, true);
		const bool ok = r.screen == expected;
		if (!ok) failed++;
		printf("%s from ru %-26s -> %s\n", ok ? "ok    " : "FAILED", U8(expected).c_str(), U8(r.screen).c_str());
	}
	mixed({ L"Oiops/", L"Я", L"думал" }, L"Oiops/ Я думал");
	mixed({ L"options", L"A,", L"B", L"или" }, L"options A, B или");
	// Context-aware LooksLikeTypo (1.6.3; gutasiho & Dmitry, 15.11.2026): frequent Russian words switch at sentence start or
	// after Russian / neutral words, while genuine English typos after English words keep LooksLikeTypo protection.
	sentence(L"ищет", true);
	sentence(L"ищут", true);
	sentence(L"не ищет", true);
	sentence(L"кто ищет", true);
	sentence(L"все ищут", true);
	sentence(L"для игры", true);
	sentence(L"пять штук", true);
	sentence(L"еще штук", true);                              // "tot iner": "tot" waits for partner, "iner" rescues both
	sentence(L"в руке", true);                                // "d hert": "d" waits for partner, "hert" rescues both
	sentence(L"про тещу", true);                              // "ghj ntoe": short partner confirms "тещу"
	sentence(L"за тещу", true);                               // "pf ntoe": waiting partner "pf" confirms "тещу"
	mixed({ L"That", L"is.", L"ищет" }, L"That is. ищет");
	mixed({ L"GitHub", L"не", L"ищет" }, L"GitHub не ищет");
	mixed({ L"API", L"ищет" }, L"API ищет");
	// Typed right: nothing may switch.
	sentence(L"He was botn in 1990", false);
	sentence(L"That is botn", false);
	sentence(L"those boen here", false);
	sentence(L"in the buhs", false);
	sentence(L"an iner loop", false);
	sentence(L"a rare genm", false);
	sentence(L"first-botn child", false);
	sentence(L"ntoe to self", false);
	sentence(L"nmae of file", false);
	sentence(L"plan B is fine", false);
	sentence(L"vitamin C please", false);
	sentence(L"usb type c cable", false);
	sentence(L"option b vs c", false);
	sentence(L"a b c d e f", false);
	sentence(L"b - c", false);
	sentence(L"I think b is right", false);
	sentence(L"option c is better", false);
	sentence(L"x = 5", false);
	sentence(L"int b = c + d;", false);
	sentence(L"std::vector<DC> v;", false);
	sentence(L"void foo(int x, f&);", false);
	sentence(L"Hello, ns", false);
	sentence(L"ща приду", false);
	sentence(L"щас приду", false);
	sentence(L"щас", false);
	{ // Clean Windows without "щас" in user's default.dic: FrequentAsTyped protects it from switching to "ofc" (1.6.7).
		const bool ok = AutoSwitch::FrequentAsTyped(L"щас", L"ru-RU") && ShortWords::Band(L"щас", L"ru-RU") >= 1;
		if (!ok) failed++;
		printf("%s %-14s %s\n", ok ? "ok    " : "FAILED", "щас (clean ru)", ok ? "FrequentAsTyped protects from ofc" : "not protected");
	}
	sentence(L"нет рук", false);
	sentence(L"мы где", false);
	sentence(L"а я тут", false);
	sentence(L"5 шт", false);
	sentence(L"ща буду", false);
	sentence(L"Рук не хватает", false);
	sentence(L"vs code python", false);
	sentence(L"Ozon vs WB", false);
	sentence(L"ds = xr.open_dataset(path)", false);
	sentence(L"ns", false);
	sentence(L"latency is 50 ns", false);
	sentence(L"Plan B vs Plan C", false);
	sentence(L"100 руб.", false);
	sentence(L"на ул. Ленина", false);
	sentence(L"в рф", false);
	sentence(L"16 gb", false);
	sentence(L"void f(const B& b);", false);
	sentence(L"B& b = x;", false);
	sentence(L"C$ 100", false);
	sentence(L"Use `go to` settings", false);
	} // end !g_disableForTests

	// Whole texts.
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--no-spellcheck") == 0 || strcmp(argv[i], "--unit") == 0) continue;
		if (strcmp(argv[i], "--rules") == 0 && i + 1 < argc) {
			i++;
			continue;
		}
		if (strcmp(argv[i], "--noguard") == 0) {
			noTypoGuard = true;
			continue;
		}
		if (strcmp(argv[i], "--notypothere") == 0) {
			noTypoThere = true;
			continue;
		}
		if (strcmp(argv[i], "--misslog") == 0 && i + 1 < argc) {
			missLog = fopen(argv[++i], "wb");
			continue;
		}
		// --sentences <file> [max]: the sentences of a text typed word by word (Simulate).
		if (strcmp(argv[i], "--sentences") == 0 && i + 1 < argc) {
			size_t max = 1000000;
			if (i + 2 < argc && isdigit((unsigned char)argv[i + 2][0])) max = (size_t)atoi(argv[i + 2]);
			SentencesReport(argv[i + 1], max);
			i += max != 1000000 ? 2 : 1;
			continue;
		}
		const std::wstring text = ReadUtf8(argv[i]);
		std::set<std::wstring> words;
		std::wstringstream ss(text);
		for (std::wstring w; ss >> w;) words.insert(w);
		int right = 0, falseSwitch = 0, wrong = 0, caught = 0, typos = 0, typoSwitch = 0, typoWrong = 0, typoCaught = 0;
		std::vector<std::string> falses, misses, typoFalses, typoMisses;
		// In the middle of a word, letter by letter: the first verdict that is not "not yet".
		int earlyFalse = 0, earlyTypo = 0, earlyCaught = 0;
		std::map<size_t, int> earlyAt;
		std::vector<std::string> earlyFalses, earlyTypoFalses, earlyMisses;
		auto earlyWhen = [](const std::wstring& word, HKL lay, std::wstring* there = nullptr) -> size_t {
			const HKL other = lay == en ? ru : en;
			bool earlyDone = false;
			for (size_t k = 3; k <= word.size() && k <= AutoSwitch::kEarlyMax; k++) {
				const std::wstring sub = word.substr(0, k);
				const std::wstring alt = LayoutConvert::Convert(sub, lay, other);
				if (k > 1 && sub.back() == L'-' && alt.back() == L'-') earlyDone = false;
				if (earlyDone) continue;
				if (k == 3) {
					const std::wstring low = AutoSwitch::Lower(alt);
					const bool short3 = AutoSwitch::InShortList(low, Lang(other), false);
					const bool short2h = low.size() == 3 && low[2] == L'-' && sub[2] == L'-' &&
						AutoSwitch::InShortList(low.substr(0, 2), Lang(other), false);
					if (!short3 && !short2h) continue;
				}
				const auto v = EarlyDecision(sub, lay, AutoSwitch::kEarlyMin, {}, there);
				if (v.what == AutoSwitch::Early::Switch) return k;
				if (v.what == AutoSwitch::Early::Never) earlyDone = true;
			}
			return 0;
		};
		for (const auto& w : words) {
			bool latin = false, cyrillic = false, digit = false;
			for (wchar_t c : w) {
				const auto s = TwoCaps::ScriptOf(c);
				latin = latin || s == TwoCaps::Script::Latin;
				cyrillic = cyrillic || s == TwoCaps::Script::Cyrillic;
				digit = digit || iswdigit(c);
			}
			if (latin == cyrillic || digit) continue; // no letters, both alphabets, or digits
			const HKL own = latin ? en : ru, other = latin ? ru : en;
			if (AutoSwitch::Letters(w).core.size() < 2) continue;
			right++;
			std::wstring there;
			if (Switches(w, own, 2, {}, &there)) {
				falseSwitch++;
				falses.push_back(U8(w) + " -> " + U8(there));
			}
			if (const size_t k = earlyWhen(w, own, &there)) {
				earlyFalse++;
				earlyFalses.push_back(U8(w.substr(0, k)) + " -> " + U8(there) + " (" + U8(w) + ")");
			}
			// A typo in the word (a letter left out in the middle, two letters swapped, the next key in the middle or at the
			// start): it must stay as it is; and typed in the wrong layout, it should switch (AutoSwitch::TypoThere).
			const auto core = AutoSwitch::Letters(w);
			if (!core.inner && core.core.size() >= 4) {
				std::wstring dropped = core.core, swapped = core.core;
				dropped.erase(dropped.size() / 2, 1);
				std::swap(swapped[1], swapped[2]);
				for (const auto& typo : { dropped, swapped, NeighbourTypo(core.core, own, core.core.size() / 2),
				                          NeighbourTypo(core.core, own, 0) }) {
					if (typo.empty() || typo == core.core) continue;
					if (WordStart::CheckWord(typo, Lang(own)) == SpellCheck::Result::Word) continue; // another word
					typos++;
					const std::wstring typoMistyped = LayoutConvert::Convert(typo, own, other);
					if (LayoutConvert::Convert(typoMistyped, other, own) == typo) {
						typoWrong++;
						const char* why = "";
						if (Switches(typoMistyped, other, 2, {}, nullptr, &why)) typoCaught++;
						else if (typoMisses.size() < 400) typoMisses.push_back(U8(typoMistyped) + " (" + U8(typo) + "): " + why);
					}
					std::wstring there;
					if (Switches(typo, own, 2, {}, &there)) {
						typoSwitch++;
						if (typoFalses.size() < 40) typoFalses.push_back(U8(typo) + " (" + U8(w) + ") -> " + U8(there));
					}
					if (const size_t k = earlyWhen(typo, own, &there)) {
						earlyTypo++;
						if (earlyTypoFalses.size() < 40)
							earlyTypoFalses.push_back(U8(typo.substr(0, k)) + " (" + U8(w) + ") -> " + U8(there));
					}
				}
			}
			// The same keys in the wrong layout: does it come back?
			const std::wstring mistyped = LayoutConvert::Convert(w, own, other);
			if (LayoutConvert::Convert(mistyped, other, own) != w) continue; // not the same keys both ways
			wrong++;
			const char* why = "";
			if (Switches(mistyped, other, 2, {}, nullptr, &why)) caught++;
			else {
				if (misses.size() < 400) misses.push_back(U8(mistyped) + " (" + U8(w) + "): " + why);
				if (missLog) fprintf(missLog, "%s\t%s\t%s\t%s\n", argv[i], U8(mistyped).c_str(), U8(w).c_str(), why);
			}
			if (const size_t k = earlyWhen(mistyped, other)) {
				earlyCaught++;
				earlyAt[k]++;
			}
			else if (earlyMisses.size() < 400 && AutoSwitch::Letters(w).core.size() >= 3)
				earlyMisses.push_back(U8(mistyped) + " (" + U8(w) + ")");
		}
		printf("\n--- %s: %d words ---\n", argv[i], (int)words.size());
		printf("typed right:  %d, switched by mistake %d (%.2f %%)\n", right, falseSwitch, right ? 100.0 * falseSwitch / right : 0.0);
		for (const auto& f : falses) printf("   false: %s\n", f.c_str());
		printf("typos:        %d, switched by mistake %d (%.2f %%)\n", typos, typoSwitch, typos ? 100.0 * typoSwitch / typos : 0.0);
		for (const auto& f : typoFalses) printf("   typo: %s\n", f.c_str());
		printf("mistyped:     %d, switched %d (%.1f %%)\n", wrong, caught, wrong ? 100.0 * caught / wrong : 0.0);
		for (size_t k = 0; k < misses.size() && k < 60; k++) printf("   missed: %s\n", misses[k].c_str());
		printf("mistyped with a typo: %d, switched %d (%.1f %%)\n", typoWrong, typoCaught,
		       typoWrong ? 100.0 * typoCaught / typoWrong : 0.0);
		for (size_t k = 0; k < typoMisses.size() && k < 30; k++) printf("   missed: %s\n", typoMisses[k].c_str());
		printf("in the middle of a word:\n");
		printf("  typed right: switched by mistake %d (%.2f %%)\n", earlyFalse, right ? 100.0 * earlyFalse / right : 0.0);
		for (const auto& f : earlyFalses) printf("   false: %s\n", f.c_str());
		printf("  typos:       switched by mistake %d (%.2f %%)\n", earlyTypo, typos ? 100.0 * earlyTypo / typos : 0.0);
		for (const auto& f : earlyTypoFalses) printf("   typo: %s\n", f.c_str());
		printf("  mistyped:    switched %d (%.1f %%), at the letter:", earlyCaught, wrong ? 100.0 * earlyCaught / wrong : 0.0);
		for (const auto& [k, n] : earlyAt) printf(" %d - %d", (int)k, n);
		printf("\n");
		for (size_t k = 0; k < earlyMisses.size() && k < 60; k++) printf("   left to the end of the word: %s\n", earlyMisses[k].c_str());
	}
	printf(failed ? "\n%d FAILED\n" : "\nall words ok\n", failed);
	return failed ? 1 : 0;
}
