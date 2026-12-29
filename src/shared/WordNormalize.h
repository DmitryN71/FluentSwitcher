#pragma once

#include "../TwoCaps.h"

#include <cwchar>
#include <string>
#include <vector>

// Minimal word normalization & list-matching primitives shared between AutoSwitch.h and SettingsUi
// (without pulling WinDictionary, Rules, ShortWords, WordStart into SettingsUi).
namespace AutoSwitch {

// Буквенная часть: знаки по краям отброшены (begin, end - где она в тексте). inner - внутри остались не только буквы.
struct Part {
	std::wstring core;
	bool inner = false;
	size_t begin = 0, end = 0;
};

inline Part Letters(const std::wstring& text) {
	size_t b = 0, e = text.size();
	while (b < e && !TwoCaps::IsLetter(text[b])) b++;
	while (e > b && !TwoCaps::IsLetter(text[e - 1])) e--;
	Part part{ text.substr(b, e - b), false, b, e };
	for (wchar_t c : part.core)
		if (!TwoCaps::IsLetter(c)) part.inner = true;
	return part;
}

// Знаки внутри буквенной части - только дефисы, и между ними буквы ("кто-то", "во-первых", "e-mail").
inline bool OnlyHyphens(const std::wstring& core) {
	if (core.empty()) return false;
	bool hyphen = false;
	for (size_t i = 0; i < core.size(); i++) {
		if (TwoCaps::IsLetter(core[i])) continue;
		if (core[i] != L'-' || i == 0 || core[i - 1] == L'-') return false;
		hyphen = true;
	}
	return hyphen;
}

// Знаки внутри слова там - только дефисы, и это те же клавиши, что в набранном ("у-Куышвутсн" - "e-Residency").
inline bool HyphensKept(const std::wstring& typed, const std::wstring& there, const Part& a) {
	if (!OnlyHyphens(a.core) || typed.size() != there.size()) return false;
	for (size_t i = a.begin; i < a.end; i++)
		if (there[i] == L'-' && typed[i] != L'-') return false;
	return true;
}

inline std::wstring Lower(std::wstring s) {
	for (auto& c : s) c = TwoCaps::ToLower(c);
	return s;
}

// Знаки, с которых слово в тексте может начинаться (кавычка, скобка) и какими кончаться (знаки препинания, кавычка,
// скобка).
inline constexpr const wchar_t* kLeadSigns = L"'\"(«";
inline constexpr const wchar_t* kTrailSigns = L".,;:!?'\")»";

// Знаки по краям сняты: открывающие в начале, знаки после слова в конце ("«ЗВА»," - ЗВА).
inline std::wstring Bare(const std::wstring& s) {
	size_t b = 0, e = s.size();
	while (b < e && wcschr(kLeadSigns, s[b])) b++;
	while (e > b && wcschr(kTrailSigns, s[e - 1])) e--;
	return s.substr(b, e - b);
}

// Слово из списка со знаками по краям ("C#", ".NET", "Mr.") сравнивается целиком, со знаками: от "C#" без знаков
// осталось бы "c", и под него попадал бы каждый предлог "с" (в "Переключать всегда" - переключался бы в "c").
inline bool Signed(const std::wstring& entry) {
	const Part p = Letters(entry);
	return !p.core.empty() && (p.begin > 0 || p.end < entry.size());
}

struct SignedSpan {
	bool found = false, full = false;
	size_t begin = 0, end = 0;
};

inline SignedSpan FindSigned(const std::wstring& entry, const std::wstring& word) {
	const std::wstring el = Lower(entry);
	const std::wstring bare = el.size() > 1 && el.back() == L'.' ? el.substr(0, el.size() - 1) : std::wstring();
	const std::wstring w = Lower(word);
	for (size_t b = 0;; b++) {
		std::wstring rest = w.substr(b);
		while (true) {
			if (rest == el) return { true, true, b, b + rest.size() };
			if (!bare.empty() && rest == bare) return { true, false, b, b + rest.size() };
			if (rest.empty() || !wcschr(kTrailSigns, rest.back())) break;
			rest.pop_back();
		}
		if (b >= w.size() || !wcschr(kLeadSigns, w[b])) return {};
	}
}

inline bool SameSigned(const std::wstring& entry, const std::wstring& word) {
	return FindSigned(entry, word).found;
}

// Слово из исключений - в любой из двух форм (cv или см).
inline bool Excepted(const std::wstring& typed, const std::wstring& there, const std::vector<std::wstring>& exceptions) {
	const auto tl = Lower(Letters(typed).core), al = Lower(Letters(there).core);
	for (const auto& e : exceptions) {
		if (Signed(e)) {
			if (SameSigned(e, typed) || SameSigned(e, there)) return true;
			continue;
		}
		const auto el = Lower(Letters(e).core);
		if (!el.empty() && (el == tl || el == al)) return true;
	}
	return false;
}

// Слово из списка "Переключать всегда" (в том виде, какой нужен: the, a): там - оно, а набрано не оно (набранное
// правильно не трогаем). Через дефис - тоже, и с частью в одну букву ("e-Residency", "ВСХВ-ВДНХ-ВВЦ").
inline bool Forced(const std::wstring& typed, const std::wstring& there, const std::vector<std::wstring>& forced) {
	const Part t = Letters(typed), a = Letters(there);
	if (a.core.empty() || (a.inner && !HyphensKept(typed, there, a))) return false;
	const auto tl = Lower(t.core), al = Lower(a.core);
	for (const auto& f : forced) {
		if (Signed(f)) {
			if (SameSigned(f, there) && !SameSigned(f, typed)) return true;
			continue;
		}
		const auto fl = Lower(Letters(f).core);
		if (!fl.empty() && fl == al && fl != tl) return true;
	}
	return false;
}

// Одно слово - один список: исключение закрывает запись entry "Переключать всегда", если не пропустит её клавиш keys.
inline bool Covers(const std::wstring& exception, const std::wstring& entry, const std::wstring& keys) {
	return Excepted(keys, entry, { exception });
}

// Записи "Переключать всегда", по которым переключено typed - there, которые закроет исключение word.
inline std::vector<std::wstring> ForcedCoveredBy(const std::wstring& typed, const std::wstring& there, const std::wstring& word,
                                                 const std::vector<std::wstring>& forced) {
	std::vector<std::wstring> covered;
	if (typed.size() != there.size()) return covered;
	const Part a = Letters(there);
	for (const auto& f : forced) {
		if (!Forced(typed, there, { f })) continue;
		size_t b = a.begin, e = a.end;
		if (Signed(f)) {
			const SignedSpan s = FindSigned(f, there);
			if (!s.full) continue;
			b = s.begin;
			e = s.end;
		}
		if (Covers(word, there.substr(b, e - b), typed.substr(b, e - b))) covered.push_back(f);
	}
	return covered;
}

}
