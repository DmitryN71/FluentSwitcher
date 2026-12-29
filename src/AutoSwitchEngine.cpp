#include "AutoSwitchEngine.h"

#include <algorithm>
#include <cstring>
#include <optional>

namespace AutoSwitch {

EndDecision DecideEndOfWord(const std::wstring& typed, const std::wstring& typedLang,
                            const std::vector<CandidateLayout>& candidates, const WordContext& ctx,
                            const std::vector<std::wstring>& exceptions, const std::vector<std::wstring>& forced,
                            const IDictionaryProvider& dict) {
	EndDecision out;
	if (typed.empty()) return out;

	std::optional<int> boundaryCache;
	auto getBoundary = [&]() -> int {
		if (!ctx.movedAfterClick) return 1;
		if (!boundaryCache) {
			boundaryCache = ctx.lazyBoundary ? ctx.lazyBoundary() : ctx.boundaryBefore;
		}
		return *boundaryCache;
	};
	auto afterBoundary = [&]() -> bool {
		if (!ctx.movedAfterClick) return true;
		return getBoundary() == 1;
	};
	auto effectiveMinLetters = [&](const std::wstring& there) -> size_t {
		if (!ctx.movedAfterClick) return ctx.minLetters;
		const size_t n = Letters(there).core.size();
		if (n < 2 || n >= 4) return (std::max<size_t>)(ctx.minLetters, 4);
		return afterBoundary() ? ctx.minLetters : (std::max<size_t>)(ctx.minLetters, 4);
	};

	std::optional<Context> contextCache;
	auto getContext = [&]() -> Context {
		if (!contextCache) {
			contextCache = ctx.lazyPrevContext ? ctx.lazyPrevContext() : ctx.prevContext;
		}
		return *contextCache;
	};

	auto spellTyped = [&](const std::wstring& w) { return dict.Check(w, typedLang); };
	auto spellTypedEC = [&](const std::wstring& w) { return dict.CheckEvenCaps(w, typedLang); };
	auto suggestTyped = [&](const std::wstring& w) {
		return ctx.disableTypoGuard ? std::vector<std::wstring>{} : dict.Suggest(w, typedLang);
	};

	const bool shiftedSpace = !ctx.prevTypedSameLayout.empty() &&
		ShiftedSpaceTypo(ctx.prevTypedSameLayout, typed, typedLang, spellTyped);

	for (size_t idx = 0; idx < candidates.size(); ++idx) {
		const auto& cand = candidates[idx];
		const std::wstring& otherLang = cand.langTag;
		const std::wstring& there = cand.converted;
		if (there.empty()) continue;
		if (Lower(there) == Lower(typed)) continue;

		auto spellThere = [&](const std::wstring& w) { return dict.Check(w, otherLang); };
		auto suggestThere = [&](const std::wstring& w) {
			return ctx.disableTypoThere ? std::vector<std::wstring>{} : dict.Suggest(w, otherLang);
		};
		auto suggestTypedRaw = [&](const std::wstring& w) { return dict.Suggest(w, typedLang); };

		std::optional<std::vector<RetroWord>> retroCache;
		auto getRetro = [&]() -> const std::vector<RetroWord>& {
			if (!cand.retroWords.empty() || !ctx.lazyRetroWords) return cand.retroWords;
			if (!retroCache) retroCache = ctx.lazyRetroWords(idx);
			return *retroCache;
		};

		// Number with dot/comma mistyped as letters ("1ю5ю3" -> "1.5.3", "м1ю5ю4" -> "v1.5.4"):
		// keep current layout, only fix signs (and optional prefix).
		if (ctx.allowNumberFix) {
			if (const int keep = NumberFix(typed, there); keep >= 0) {
				out.kind = SwitchKind::NumberFix;
				out.targetIndex = (int)idx;
				out.sliceBegin = (size_t)keep;
				out.keepLayout = true;
				out.reason = "a number: its signs only, the layout stays";
				return out;
			}
		}

		const bool userForced = Forced(typed, there, forced);
		if (shiftedSpace && !userForced) {
			out.reason = "shifted space typo";
			continue;
		}
		const bool address = Address(typed, there) &&
			(std::any_of(typed.begin(), typed.end(), iswdigit) || spellTyped(typed) != SpellCheck::Result::Word);
		const bool known = !address && KnownShort(typed, there, typedLang, otherLang, spellTypedEC);
		const bool ruleExcept = RuleExcepted(typed, there);
		const bool force = (userForced || ((address || known) && !ruleExcept)) && !Excepted(typed, there, exceptions);

		const char* foreign = nullptr;
		auto shortWord = Short::No;

		if (!force) {
			const bool caps = CapsWord(typed, there);
			const std::wstring typedAs = caps ? Titled(typed) : typed;
			const std::wstring thereAs = caps ? Titled(there) : there;
			const char* why = Skip(typedAs, thereAs, ctx.minLetters, exceptions);
			if (!why) {
				why = DecideWhy(typedAs, thereAs, spellTyped, spellThere, suggestTyped, suggestThere,
				                ShortWords::TrustDictionary(typedLang), typedLang);
			}
			if (why && std::strcmp(why, "looks like a typo") == 0 && getContext() != Context::Same &&
			    (afterBoundary() || getBoundary() != 0)) {
				const bool partner = ctx.prevHas2Letters &&
					RetroCount(getRetro(), typedLang, otherLang, exceptions, spellTyped, Letters(thereAs).core.size()) > 0;
				if (FrequentThereNotTypo(thereAs, otherLang, getContext(), partner))
					why = nullptr;
			}
			if (!why && OwnAbbreviationPart(typed, there, typedLang, otherLang))
				why = "an abbreviation of its own language before a hyphen";
			if (!why && Letters(there).core.size() < effectiveMinLetters(there))
				why = "too short";

			if (why && (std::strcmp(why, "not a word in the other layout") == 0 || std::strcmp(why, "too short") == 0)) {
				const bool wasNotWord = std::strcmp(why, "not a word in the other layout") == 0;
				if (NotRussian(typed, there, typedLang, otherLang, spellTypedEC, suggestTypedRaw))
					foreign = "not a Russian word";
				else if (Implausible(typed, there, typedLang, otherLang, spellTypedEC, suggestTypedRaw))
					foreign = "letters unusual for its language";
				if (foreign && !afterBoundary() && getBoundary() == 0) foreign = nullptr;
				if (foreign) {
					why = nullptr;
					if (!wasNotWord) foreign = nullptr;
				}
			}

			if (why && (std::strcmp(why, "abbreviation") == 0 || std::strcmp(why, "no vowels (an abbreviation)") == 0 ||
			            std::strcmp(why, "not a word in the other layout") == 0) &&
			    !Excepted(typed, there, exceptions) && !ruleExcept &&
			    CapsNotRussian(typed, there, typedLang, otherLang, spellTypedEC, suggestTypedRaw) &&
			    (afterBoundary() || getBoundary() != 0)) {
				foreign = "capitals no Russian word has";
				why = nullptr;
			}

			auto frequentThere = [&](const std::wstring& w) {
				return !dict.WordStartAvailable(otherLang) ||
					(w.size() <= 3 ? ShortWords::Frequent(w, otherLang) : dict.IsCommonWord(w, otherLang));
			};
			if (!why && ctx.atSign && RareBeforeSign(typedAs, thereAs, frequentThere))
				why = "a letter is a sign after a rare word there";

			if (!why && FrequentAsTyped(typed, typedLang, there))
				why = "a frequent short word as typed";

			if (ctx.allowShortWord && why && !Excepted(typed, there, exceptions) && !ruleExcept &&
			    (std::strcmp(why, "too short") == 0 || std::strcmp(why, "a word as typed") == 0 ||
			     std::strcmp(why, "a short word with a sign after it") == 0)) {
				shortWord = ShortWord(typed, there, typedLang, otherLang, getContext(), spellTyped);
				if (shortWord != Short::No) why = nullptr;
			}

			if (why) {
				auto partSwitches = [&](const std::wstring& ty, const std::wstring& th, bool allowShort) {
					if (Excepted(ty, th, exceptions)) return false;
					if (Forced(ty, th, forced)) return true;
					if (RuleExcepted(ty, th)) return false;
					if (KnownShort(ty, th, typedLang, otherLang, spellTypedEC)) return true;
					if (!allowShort && Letters(th).core.size() < 3) return false;
					const bool partCaps = CapsWord(ty, th);
					const std::wstring tyAs = partCaps ? Titled(ty) : ty;
					const std::wstring thAs = partCaps ? Titled(th) : th;
					const char* w = Skip(tyAs, thAs, allowShort ? 2 : 3, exceptions);
					if (!w) {
						w = DecideWhy(tyAs, thAs, spellTyped, spellThere, suggestTyped, suggestThere,
						              ShortWords::TrustDictionary(typedLang), typedLang);
					}
					if (!w) return !FrequentAsTyped(ty, typedLang, th);
					if (std::strcmp(w, "not a word in the other layout") == 0 &&
					    (NotRussian(ty, th, typedLang, otherLang, spellTypedEC, suggestTypedRaw) ||
					     Implausible(ty, th, typedLang, otherLang, spellTypedEC, suggestTypedRaw)))
						return true;
					if ((std::strcmp(w, "abbreviation") == 0 || std::strcmp(w, "no vowels (an abbreviation)") == 0 ||
					     std::strcmp(w, "not a word in the other layout") == 0) &&
					    CapsNotRussian(ty, th, typedLang, otherLang, spellTypedEC, suggestTypedRaw))
						return true;
					return allowShort && ShortTail(ty, th, typedLang, otherLang);
				};

				const size_t tailAt = ctx.allowHyphenTail
					? HyphenTail(typed, there, typedLang, spellTypedEC,
					             [&](const std::wstring& ty, const std::wstring& th) { return partSwitches(ty, th, true); },
					             otherLang)
					: 0;
				if (tailAt) {
					out.kind = SwitchKind::HyphenTail;
					out.targetIndex = (int)idx;
					out.sliceBegin = tailAt;
					out.reason = "the part after a hyphen";
					return out;
				}
				const size_t headEnd = (ctx.allowHyphenHead && !ctx.atSign)
					? HyphenHead(typed, there, typedLang, spellTypedEC,
					             [&](const std::wstring& ty, const std::wstring& th) { return partSwitches(ty, th, false); },
					             otherLang)
					: 0;
				if (headEnd) {
					out.kind = SwitchKind::HyphenHead;
					out.targetIndex = (int)idx;
					out.sliceEnd = headEnd;
					out.keepLayout = true;
					out.reason = "the part before a hyphen";
					return out;
				}
				out.reason = why;
				continue;
			}
		}

		const size_t retroCount = RetroCount(getRetro(), typedLang, otherLang, exceptions, spellTyped,
		                                     Letters(there).core.size());
		if (shortWord == Short::WithPartner && retroCount == 0) {
			out.reason = "a short word alone";
			continue;
		}

		out.kind = SwitchKind::WholeWord;
		out.targetIndex = (int)idx;
		out.retroCount = retroCount;
		out.isPair = (shortWord == Short::WithPartner);
		out.isForced = userForced;
		out.isAddress = address;
		out.isKnownShort = known;
		out.foreignNote = foreign;
		out.reason = !force ? (foreign ? foreign : "dictionaries")
		                    : (address ? "an address" : known ? "a known abbreviation" : "switch always");
		return out;
	}

	return out;
}

MidDecision DecideMidWord(const std::wstring& typed, const std::wstring& typedLang,
                          const std::vector<CandidateLayout>& candidates, const WordContext& ctx,
                          const std::vector<std::wstring>& exceptions, const std::vector<std::wstring>& forced,
                          const IDictionaryProvider& dict) {
	MidDecision out;
	if (typed.empty()) {
		out.verdict = Early::NotYet;
		return out;
	}

	auto spellTyped = [&](const std::wstring& w) { return dict.Check(w, typedLang); };
	auto spellTypedEC = [&](const std::wstring& w) { return dict.CheckEvenCaps(w, typedLang); };

	const bool shiftedSpace = !ctx.prevTypedSameLayout.empty() &&
		ShiftedSpaceEarly(ctx.prevTypedSameLayout, typed, typedLang, spellTyped,
		                  [&](const std::wstring& w) { return dict.TypedWordStart(w, typedLang); });

	bool later = false;
	const char* lastWhy = "nothing to switch to";

	for (size_t idx = 0; idx < candidates.size(); ++idx) {
		const auto& cand = candidates[idx];
		const std::wstring& otherLang = cand.langTag;
		const std::wstring& there = cand.converted;
		if (there.empty()) continue;

		if (Lower(there) == Lower(typed)) {
			later = true;
			continue;
		}

		auto forcedStarts = [&](const std::wstring& w) {
			const std::wstring l = WordStart::Lower(w);
			for (const auto& f : forced) {
				const std::wstring fl = WordStart::Lower(f);
				if (fl.size() > l.size() && fl.compare(0, l.size(), l) == 0) return true;
			}
			return false;
		};
		auto thereStarts = [&](const std::wstring& w) { return dict.ThereWordStart(w, otherLang) || forcedStarts(w); };

		const bool forcedWhole = Forced(typed, there, forced) && !Excepted(typed, there, exceptions) &&
			!ExceptionAhead(typed, there, exceptions) && !dict.TypedWordStartEvenCaps(Letters(typed).core, typedLang);

		if (shiftedSpace && !forcedWhole) {
			later = true;
			lastWhy = "shifted space typo";
			continue;
		}

		const bool shortWhole = !forcedWhole && ctx.earlyEnabled &&
			(KnownShortEarly(typed, there, typedLang, otherLang, ctx.earlyMinLetters, exceptions, spellTypedEC) ||
			 KnownShortBeforeHyphen(typed, there, typedLang, otherLang, ctx.earlyMinLetters, exceptions, spellTypedEC) ||
			 WordBeforeHyphen(typed, there, typedLang, otherLang, ctx.earlyMinLetters, exceptions));

		auto verdict = (forcedWhole || shortWhole)
			? EarlyVerdict{ Early::Switch, nullptr }
			: !ctx.earlyEnabled
				? EarlyVerdict{ Early::Never, "a word of Always switch only" }
				: DecideEarly(typed, there, ctx.earlyMinLetters, exceptions,
				              [&](const std::wstring& w) { return dict.TypedWordStart(w, typedLang); }, thereStarts);

		auto shortStarts = [&](const std::wstring& w) {
			if (otherLang.size() < 2) return false;
			const std::wstring l = WordStart::Lower(w), code = WordStart::Lower(otherLang.substr(0, 2));
			auto in = [&](const Rules::Words& list) {
				return std::ranges::any_of(list, [&](const std::wstring& v) {
					return v.size() > l.size() && v.starts_with(l);
				});
			};
			const Rules::Lists& rules = Rules::Current();
			return code == L"en" ? in(rules.shortEn) : code == L"ru" ? in(rules.shortRu) : false;
		};

		if (verdict.what == Early::Never && (forcedStarts(there) || shortStarts(there)) &&
		    !Excepted(typed, there, exceptions)) {
			verdict = { Early::NotYet, "a beginning of a word of Always switch" };
		}

		if (verdict.what != Early::Switch) {
			later = later || verdict.what == Early::NotYet;
			lastWhy = verdict.why;
			continue;
		}

		std::optional<std::vector<RetroWord>> retroCache;
		auto getRetro = [&]() -> const std::vector<RetroWord>& {
			if (!cand.retroWords.empty() || !ctx.lazyRetroWords) return cand.retroWords;
			if (!retroCache) retroCache = ctx.lazyRetroWords(idx);
			return *retroCache;
		};

		out.verdict = Early::Switch;
		out.targetIndex = (int)idx;
		out.retroCount = RetroCount(getRetro(), typedLang, otherLang, exceptions, spellTyped);
		out.isForced = forcedWhole;
		out.isShortWhole = shortWhole;
		out.reason = nullptr;
		return out;
	}

	out.verdict = later ? Early::NotYet : Early::Never;
	out.reason = lastWhy;
	return out;
}

}
