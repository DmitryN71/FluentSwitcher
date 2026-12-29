#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "AutoSwitch.h"

#include <functional>
#include <string>
#include <vector>

// Pure, Win32/HWND/HKL-free orchestration of layout auto-switch decisions.
// Used identically by WorkerImplement (live engine) and tests/test_autoswitch.cpp.
namespace AutoSwitch {

struct IDictionaryProvider {
	virtual ~IDictionaryProvider() = default;
	virtual SpellCheck::Result Check(const std::wstring& word, const std::wstring& lang) const = 0;
	virtual SpellCheck::Result CheckEvenCaps(const std::wstring& word, const std::wstring& lang) const = 0;
	virtual std::vector<std::wstring> Suggest(const std::wstring& word, const std::wstring& lang) const = 0;
	virtual bool TypedWordStart(const std::wstring& word, const std::wstring& lang) const = 0;
	virtual bool TypedWordStartEvenCaps(const std::wstring& word, const std::wstring& lang) const = 0;
	virtual bool ThereWordStart(const std::wstring& word, const std::wstring& lang) const = 0;
	virtual bool WordStartAvailable(const std::wstring& lang) const = 0;
	virtual bool IsCommonWord(const std::wstring& lower, const std::wstring& lang) const = 0;
};

struct DefaultDictionaryProvider final : IDictionaryProvider {
	bool disableTypoGuard = false;
	bool disableTypoThere = false;

	SpellCheck::Result Check(const std::wstring& word, const std::wstring& lang) const override {
		return WordStart::CheckWord(word, lang);
	}
	SpellCheck::Result CheckEvenCaps(const std::wstring& word, const std::wstring& lang) const override {
		return WordStart::CheckWordEvenCaps(word, lang);
	}
	std::vector<std::wstring> Suggest(const std::wstring& word, const std::wstring& lang) const override {
		return SpellCheck::Suggest(word, lang);
	}
	bool TypedWordStart(const std::wstring& word, const std::wstring& lang) const override {
		return WordStart::Typed(word, lang);
	}
	bool TypedWordStartEvenCaps(const std::wstring& word, const std::wstring& lang) const override {
		return WordStart::TypedEvenCaps(word, lang);
	}
	bool ThereWordStart(const std::wstring& word, const std::wstring& lang) const override {
		return WordStart::There(word, lang);
	}
	bool WordStartAvailable(const std::wstring& lang) const override {
		return WordStart::Available(lang);
	}
	bool IsCommonWord(const std::wstring& lower, const std::wstring& lang) const override {
		return WordStart::IsWord(lower, lang, true);
	}
};

struct CandidateLayout {
	std::wstring langTag;              // e.g. "en-US", "ru-RU", "uk-UA"
	std::wstring converted;            // same physical keys in this target layout
	std::vector<RetroWord> retroWords; // words before the current one (nearest first)
};

struct WordContext {
	size_t minLetters = 2;              // base minimum letters (2 normally, caller may pass higher in tests)
	size_t earlyMinLetters = kEarlyMin; // kEarlyMin (4), or kEarlyMin + 1 after click/arrows without boundary
	bool movedAfterClick = false;
	// Lazy boundary query (returns 1 = boundary before word, 0 = letter/digit, -1/-2 = unknown).
	// When unset, boundaryBefore is used directly.
	int boundaryBefore = 1;
	std::function<int()> lazyBoundary;
	// Lazy context query for the word before this one (avoids dictionary calls when not needed).
	Context prevContext = Context::Start;
	std::function<Context()> lazyPrevContext;
	bool prevHas2Letters = false;
	std::wstring prevTypedSameLayout; // previous word typed in the same layout (for shifted-space checks)
	bool atSign = false;
	bool capsLock = false;
	bool earlyEnabled = true;
	bool allowNumberFix = true;
	bool allowShortWord = true;
	bool allowHyphenTail = true;
	bool allowHyphenHead = true;
	bool disableTypoGuard = false;
	bool disableTypoThere = false;
	// Optional callback to fetch retro words lazily per candidate index when needed.
	std::function<std::vector<RetroWord>(size_t candidateIndex)> lazyRetroWords;
};

enum class SwitchKind {
	None,
	WholeWord,
	NumberFix,
	HyphenHead,
	HyphenTail,
};

struct EndDecision {
	SwitchKind kind = SwitchKind::None;
	int targetIndex = -1;
	size_t retroCount = 0;
	size_t sliceBegin = 0;    // NumberFix keep count, or HyphenTail offset
	size_t sliceEnd = 0;      // HyphenHead end offset
	bool keepLayout = false;  // NumberFix / HyphenHead keep the current layout
	bool isPair = false;      // Short::WithPartner
	bool isForced = false;
	bool isAddress = false;
	bool isKnownShort = false;
	const char* foreignNote = nullptr;
	const char* reason = nullptr; // failure reason (or reason when kind != None)
};

struct MidDecision {
	Early verdict = Early::Never;
	int targetIndex = -1;
	size_t retroCount = 0;
	bool isForced = false;
	bool isShortWhole = false;
	const char* reason = nullptr;
};

EndDecision DecideEndOfWord(const std::wstring& typed, const std::wstring& typedLang,
                            const std::vector<CandidateLayout>& candidates, const WordContext& ctx,
                            const std::vector<std::wstring>& exceptions, const std::vector<std::wstring>& forced,
                            const IDictionaryProvider& dict);

MidDecision DecideMidWord(const std::wstring& typed, const std::wstring& typedLang,
                          const std::vector<CandidateLayout>& candidates, const WordContext& ctx,
                          const std::vector<std::wstring>& exceptions, const std::vector<std::wstring>& forced,
                          const IDictionaryProvider& dict);

}
