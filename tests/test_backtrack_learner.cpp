// Unit tests for BacktrackLearner (Plan 08), IsProtectedCore, ShiftedSpaceTypo, and ForcedCoveredBy lock.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "AutoSwitch.h"
#include "AutoSwitchEngine.h"
#include "BacktrackLearner.h"
#include "WordStart.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {
int failed = 0;

void Check(const char* name, bool ok) {
	if (!ok) failed++;
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", name);
}

constexpr BacktrackLearner::LayoutId kEn = 0x0409;
constexpr BacktrackLearner::LayoutId kRu = 0x0419;
}

int main() {
	SetConsoleOutputCP(CP_UTF8);
	WordStart::impl::dataDir = GetFileAttributesW(L"src\\data\\words_ru.txt") != INVALID_FILE_ATTRIBUTES
		? L"src\\data" : L"source\\SimpleSwitcher\\src\\data";
	SpellCheck::g_disableForTests = true; // deterministic CI mode using WordStart lists

	// 1. Stream A: normal backtrack undo of an auto-switched word (mofii -> ьщашш -> 5xBS -> EN -> mofii)
	{
		BacktrackLearner bl;
		bl.OnAutoSwitch(L"mofii", L"ьщашш", kEn, kRu, L"en-US", L"ru-RU", false, false, 1000);
		for (int i = 0; i < 5; i++) bl.OnBackspace(1100 + i * 50);
		bl.OnLayoutChange(kEn, 1400);
		const auto r = bl.OnWordCommitted(L"mofii", kEn, 2000);
		Check("Stream A: full erase + layout return + retype -> BacktrackUndo(mofii)",
		      r.action == BacktrackLearner::Action::BacktrackUndo && r.word == L"mofii" && !r.wasForced);
		// Must not trigger twice.
		const auto r2 = bl.OnWordCommitted(L"mofii", kEn, 2500);
		Check("Stream A: consumed after first trigger", r2.action == BacktrackLearner::Action::None);
	}

	// 2. Stream A: early switch (lshi -> дырш -> BS -> EN -> lshift) learns full word "lshift", not prefix "lshi"
	{
		BacktrackLearner bl;
		bl.OnAutoSwitch(L"lshi", L"дырш", kEn, kRu, L"en-US", L"ru-RU", true, false, 1000);
		for (int i = 0; i < 4; i++) bl.OnBackspace(1100 + i * 50);
		bl.OnLayoutChange(kEn, 1400);
		const auto r = bl.OnWordCommitted(L"lshift", kEn, 2200);
		Check("Stream A early: learns full word lshift instead of 4-letter prefix lshi",
		      r.action == BacktrackLearner::Action::BacktrackUndo && r.word == L"lshift" && r.wasEarly);
	}

	// 3. Stream A: partial erase (only 1 BS on 5-letter word) does NOT trigger
	{
		BacktrackLearner bl;
		bl.OnAutoSwitch(L"mofii", L"ьщашш", kEn, kRu, L"en-US", L"ru-RU", false, false, 1000);
		bl.OnBackspace(1100);
		bl.OnLayoutChange(kEn, 1200);
		const auto r = bl.OnWordCommitted(L"mofii", kEn, 1500);
		Check("Stream A: 1 Backspace on 5-letter word is not enough", r.action == BacktrackLearner::Action::None);
	}

	// 4. Stream A: timeout > 30s expires
	{
		BacktrackLearner bl;
		bl.OnAutoSwitch(L"mofii", L"ьщашш", kEn, kRu, L"en-US", L"ru-RU", false, false, 1000);
		for (int i = 0; i < 5; i++) bl.OnBackspace(2000 + i * 50);
		bl.OnLayoutChange(kEn, 2500);
		const auto r = bl.OnWordCommitted(L"mofii", kEn, 32000);
		Check("Stream A: timeout > 30s does not trigger", r.action == BacktrackLearner::Action::None);
	}

	// 5. Stream A: window switch / mouse click resets pending state
	{
		BacktrackLearner bl;
		bl.OnAutoSwitch(L"mofii", L"ьщашш", kEn, kRu, L"en-US", L"ru-RU", false, false, 1000);
		for (int i = 0; i < 5; i++) bl.OnBackspace(1100 + i * 50);
		bl.OnLayoutChange(kEn, 1400);
		bl.OnWindowOrClick();
		const auto r = bl.OnWordCommitted(L"mofii", kEn, 2000);
		Check("Stream A: click/window change clears pending undo", r.action == BacktrackLearner::Action::None);
	}

	// 6. Stream A: forced word carries wasForced = true (WinnyS lock)
	{
		BacktrackLearner bl;
		bl.OnAutoSwitch(L"еру", L"the", kRu, kEn, L"ru-RU", L"en-US", false, true, 1000);
		for (int i = 0; i < 3; i++) bl.OnBackspace(1100 + i * 50);
		bl.OnLayoutChange(kRu, 1400);
		const auto r = bl.OnWordCommitted(L"еру", kRu, 2000);
		Check("Stream A: forced word reports wasForced=true",
		      r.action == BacktrackLearner::Action::BacktrackUndo && r.wasForced);
	}

	// 7. Stream A: different retyped word does NOT trigger
	{
		BacktrackLearner bl;
		bl.OnAutoSwitch(L"mofii", L"ьщашш", kEn, kRu, L"en-US", L"ru-RU", false, false, 1000);
		for (int i = 0; i < 5; i++) bl.OnBackspace(1100 + i * 50);
		bl.OnLayoutChange(kEn, 1400);
		const auto r = bl.OnWordCommitted(L"other", kEn, 2000);
		Check("Stream A: different word does not trigger", r.action == BacktrackLearner::Action::None);
	}

	// 8. Stream A: layout stayed at toLay -> does NOT trigger
	{
		BacktrackLearner bl;
		bl.OnAutoSwitch(L"mofii", L"ьщашш", kEn, kRu, L"en-US", L"ru-RU", false, false, 1000);
		for (int i = 0; i < 5; i++) bl.OnBackspace(1100 + i * 50);
		const auto r = bl.OnWordCommitted(L"mofii", kRu, 2000);
		Check("Stream A: wrong layout does not trigger", r.action == BacktrackLearner::Action::None);
	}

	// 9. Stream B: missed word -> full BS -> manual layout switch -> same keys -> BacktrackFix
	{
		BacktrackLearner bl;
		bl.OnWordMissed(L"ьщашш", kRu, L"ru-RU", { { kEn, L"en-US", L"mofii" } }, 1000);
		for (int i = 0; i < 5; i++) bl.OnBackspace(1100 + i * 50);
		bl.OnLayoutChange(kEn, 1400);
		const auto r = bl.OnWordCommitted(L"mofii", kEn, 2200);
		Check("Stream B: missed word erased + switched + retyped -> BacktrackFix(mofii)",
		      r.action == BacktrackLearner::Action::BacktrackFix && r.word == L"mofii" && r.typed == L"ьщашш");
	}

	// 10. Stream B: erased word + switched layout + typed DIFFERENT word -> NO BacktrackFix!
	{
		BacktrackLearner bl;
		bl.OnWordMissed(L"ghbdtn", kEn, L"en-US", { { kRu, L"ru-RU", L"привет" } }, 1000);
		for (int i = 0; i < 6; i++) bl.OnBackspace(1100 + i * 50);
		bl.OnLayoutChange(kRu, 1500);
		const auto r = bl.OnWordCommitted(L"пока", kRu, 2200);
		Check("Stream B: different word in other layout does NOT learn", r.action == BacktrackLearner::Action::None);
	}

	// 11. Stream B: timeout > 15s expires
	{
		BacktrackLearner bl;
		bl.OnWordMissed(L"ьщашш", kRu, L"ru-RU", { { kEn, L"en-US", L"mofii" } }, 1000);
		for (int i = 0; i < 5; i++) bl.OnBackspace(2000 + i * 50);
		bl.OnLayoutChange(kEn, 2500);
		const auto r = bl.OnWordCommitted(L"mofii", kEn, 17000);
		Check("Stream B: timeout > 15s expires", r.action == BacktrackLearner::Action::None);
	}

	// 12. Stream B: insufficient Backspace count does NOT trigger
	{
		BacktrackLearner bl;
		bl.OnWordMissed(L"ьщашш", kRu, L"ru-RU", { { kEn, L"en-US", L"mofii" } }, 1000);
		for (int i = 0; i < 3; i++) bl.OnBackspace(1100 + i * 50);
		bl.OnLayoutChange(kEn, 1400);
		const auto r = bl.OnWordCommitted(L"mofii", kEn, 2000);
		Check("Stream B: partial erase (< len) does not trigger", r.action == BacktrackLearner::Action::None);
	}

	// 13. Stream B: window switch / click resets
	{
		BacktrackLearner bl;
		bl.OnWordMissed(L"ьщашш", kRu, L"ru-RU", { { kEn, L"en-US", L"mofii" } }, 1000);
		for (int i = 0; i < 5; i++) bl.OnBackspace(1100 + i * 50);
		bl.OnLayoutChange(kEn, 1400);
		bl.OnWindowOrClick();
		const auto r = bl.OnWordCommitted(L"mofii", kEn, 2000);
		Check("Stream B: window/click clears pending miss", r.action == BacktrackLearner::Action::None);
	}

	// 14. Stream B: recent auto-switch guard (does NOT learn late undo backwards)
	{
		BacktrackLearner bl;
		bl.OnAutoSwitch(L"kju", L"лог", kEn, kRu, L"en-US", L"ru-RU", false, false, 1000);
		bl.OnWindowOrClick(); // clears pendingUndo, keeps m_recentSwitches
		bl.OnWordMissed(L"лог", kRu, L"ru-RU", { { kEn, L"en-US", L"kju" } }, 5000);
		for (int i = 0; i < 3; i++) bl.OnBackspace(5100 + i * 50);
		bl.OnLayoutChange(kEn, 5300);
		const auto r = bl.OnWordCommitted(L"kju", kEn, 5600);
		Check("Stream B: recent auto-switch guard blocks reverse learning", r.action == BacktrackLearner::Action::None);
	}

	// 15. Stream B: 1-letter missed word is ignored
	{
		BacktrackLearner bl;
		bl.OnWordMissed(L"f", kEn, L"en-US", { { kRu, L"ru-RU", L"а" } }, 1000);
		Check("Stream B: 1-letter word is not tracked as pending miss", !bl.HasPendingMiss());
	}

	// 16. Stream B: case-insensitive match ("Mofii" matches "mofii")
	{
		BacktrackLearner bl;
		bl.OnWordMissed(L"Ьщашш", kRu, L"ru-RU", { { kEn, L"en-US", L"Mofii" } }, 1000);
		for (int i = 0; i < 5; i++) bl.OnBackspace(1100 + i * 50);
		bl.OnLayoutChange(kEn, 1400);
		const auto r = bl.OnWordCommitted(L"mofii", kEn, 2000);
		Check("Stream B: case-insensitive match works",
		      r.action == BacktrackLearner::Action::BacktrackFix && r.word == L"mofii");
	}

	// 17-22. Protected language core (IsProtectedCore)
	Check("IsProtectedCore: ghbdtn -> привет is protected",
	      AutoSwitch::IsProtectedCore(L"ghbdtn", L"привет", L"en-US", L"ru-RU"));
	Check("IsProtectedCore: xnj -> что is protected",
	      AutoSwitch::IsProtectedCore(L"xnj", L"что", L"en-US", L"ru-RU"));
	Check("IsProtectedCore: ершы -> this is protected",
	      AutoSwitch::IsProtectedCore(L"ершы", L"this", L"ru-RU", L"en-US"));
	Check("IsProtectedCore: еру -> the is protected",
	      AutoSwitch::IsProtectedCore(L"еру", L"the", L"ru-RU", L"en-US"));
	Check("IsProtectedCore: rare/brand mofii is NOT protected",
	      !AutoSwitch::IsProtectedCore(L"mofii", L"ьщашш", L"en-US", L"ru-RU"));
	Check("IsProtectedCore: real own word (cv -> см) is NOT protected",
	      !AutoSwitch::IsProtectedCore(L"cv", L"см", L"en-US", L"ru-RU"));

	// 23-31. ShiftedSpaceTypo & ShiftedSpaceEarly (notAlx case: "ест ьу" -> "есть у")
	auto spellRu = [](const std::wstring& w) { return WordStart::CheckWord(w, L"ru-RU"); };
	auto spellEn = [](const std::wstring& w) { return WordStart::CheckWord(w, L"en-US"); };
	auto startRu = [](const std::wstring& w) { return WordStart::Typed(w, L"ru-RU"); };

	Check("ShiftedSpaceTypo left: ест + ьу (есть у) -> true",
	      AutoSwitch::ShiftedSpaceTypo(L"ест", L"ьу", L"ru-RU", spellRu));
	Check("ShiftedSpaceTypo left: быт + ьу (быть у) -> true",
	      AutoSwitch::ShiftedSpaceTypo(L"быт", L"ьу", L"ru-RU", spellRu));
	Check("ShiftedSpaceTypo left: очен + ьего (очень его) -> true",
	      AutoSwitch::ShiftedSpaceTypo(L"очен", L"ьего", L"ru-RU", spellRu));
	Check("ShiftedSpaceTypo left: т + ыне (ты не) -> true",
	      AutoSwitch::ShiftedSpaceTypo(L"т", L"ыне", L"ru-RU", spellRu));
	Check("ShiftedSpaceTypo right: неб + ыло (не было) -> true",
	      AutoSwitch::ShiftedSpaceTypo(L"неб", L"ыло", L"ru-RU", spellRu));
	Check("ShiftedSpaceTypo right: под + елу (по делу) -> true",
	      AutoSwitch::ShiftedSpaceTypo(L"под", L"елу", L"ru-RU", spellRu));
	Check("ShiftedSpaceTypo left EN: thi + sis (this is) -> true",
	      AutoSwitch::ShiftedSpaceTypo(L"thi", L"sis", L"en-US", spellEn));
	Check("ShiftedSpaceTypo negative: мост + ьу (мость not word) -> false",
	      !AutoSwitch::ShiftedSpaceTypo(L"мост", L"ьу", L"ru-RU", spellRu));
	Check("ShiftedSpaceTypo negative: ест + ьфтпщ (фтпщ not word) -> false",
	      !AutoSwitch::ShiftedSpaceTypo(L"ест", L"ьфтпщ", L"ru-RU", spellRu));
	Check("ShiftedSpaceTypo negative: ест, + ьу (comma between words) -> false",
	      !AutoSwitch::ShiftedSpaceTypo(L"ест,", L"ьу", L"ru-RU", spellRu));
	Check("ShiftedSpaceTypo negative: ин + г (by u, single-letter right shift) -> false",
	      !AutoSwitch::ShiftedSpaceTypo(L"ин", L"г", L"ru-RU", spellRu));
	Check("ShiftedSpaceEarly: очен + ьеще -> true",
	      AutoSwitch::ShiftedSpaceEarly(L"очен", L"ьеще", L"ru-RU", spellRu, startRu));
	Check("ShiftedSpaceEarly: ест + ьмен -> true",
	      AutoSwitch::ShiftedSpaceEarly(L"ест", L"ьмен", L"ru-RU", spellRu, startRu));

	// 32-34. End-to-end AutoSwitchEngine with ShiftedSpaceTypo
	{
		AutoSwitch::DefaultDictionaryProvider dict;
		AutoSwitch::WordContext ctx;
		ctx.prevTypedSameLayout = L"ест";
		const auto d1 = AutoSwitch::DecideEndOfWord(L"ьу", L"ru-RU", { { L"en-US", L"me", {} } }, ctx, {}, {}, dict);
		Check("Engine: 'ест ьу' does NOT switch to 'me'", d1.kind == AutoSwitch::SwitchKind::None);

		ctx.prevTypedSameLayout = L"мост";
		const auto d2 = AutoSwitch::DecideEndOfWord(L"ьу", L"ru-RU", { { L"en-US", L"me", {} } }, ctx, {}, {}, dict);
		Check("Engine: 'мост ьу' DOES switch to 'me'", d2.kind == AutoSwitch::SwitchKind::WholeWord);

		ctx.prevTypedSameLayout = L"ест";
		const auto d3 = AutoSwitch::DecideEndOfWord(L"ьфтпщ", L"ru-RU", { { L"en-US", L"mango", {} } }, ctx, {}, {}, dict);
		Check("Engine: 'ест ьфтпщ' DOES switch to 'mango'", d3.kind == AutoSwitch::SwitchKind::WholeWord);
	}

	std::printf(failed ? "\n%d FAILED\n" : "\nall ok\n", failed);
	return failed ? 1 : 0;
}
