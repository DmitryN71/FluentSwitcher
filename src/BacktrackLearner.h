#pragma once

#include "shared/WordNormalize.h"

#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

// Pure, Win32-free state machine for Caramba-style silent learning via Backspace + manual layout switch + retype.
// Stream A (negative feedback): user backspaces an auto-switched word, switches back to fromLay, and retypes it.
// Stream B (positive feedback): user backspaces a missed word, manually switches layout, and retypes the same keys.
class BacktrackLearner {
public:
	static constexpr uint64_t kUndoWindowMs = 30000;
	static constexpr uint64_t kMissWindowMs = 15000;

	using LayoutId = uintptr_t;

	enum class Action {
		None,
		BacktrackUndo, // Stream A: learn into autoswitch_exceptions (if allowed by core/force/config checks)
		BacktrackFix,  // Stream B: learn into autoswitch_force (after LearnableFix check)
	};

	struct Outcome {
		Action action = Action::None;
		std::wstring word;        // Stream A: full lowercased word (R); Stream B: fixed word Y
		std::wstring typed;       // Stream A: raw switched; Stream B: original missed word X
		std::wstring typedLang;   // Stream A: fromLang; Stream B: layA language
		std::wstring targetLang;  // Stream A: toLang; Stream B: layB language
		std::wstring switchedCore;// Stream A: lowercased switched core (for IsProtectedCore check)
		bool wasForced = false;   // Stream A: switched via autoswitch_force (WinnyS lock: never auto-move to exceptions)
		bool wasEarly = false;
	};

	struct ConversionCandidate {
		LayoutId layout = 0;
		std::wstring lang;
		std::wstring converted; // same physical keys as missed word X in this layout
	};

	// Record an auto-switch event (Stream A start).
	void OnAutoSwitch(const std::wstring& rawTyped, const std::wstring& rawSwitched,
	                  LayoutId fromLay, LayoutId toLay,
	                  const std::wstring& fromLang, const std::wstring& toLang,
	                  bool isEarly, bool isForced, uint64_t nowMs);

	// Record a word that auto-switch did NOT switch (Stream B start).
	// Should NOT be called in password fields, consoles, or autoswitch_off apps.
	void OnWordMissed(const std::wstring& rawTyped, LayoutId layA, const std::wstring& langA,
	                  std::vector<ConversionCandidate> conversions, uint64_t nowMs);

	// User pressed Backspace (in the same window, without mouse click).
	void OnBackspace(uint64_t nowMs);

	// Layout changed manually to newLay.
	void OnLayoutChange(LayoutId newLay, uint64_t nowMs);

	// User finished a word (Space / Enter / Tab / sign) in curLay.
	// Returns Action::BacktrackUndo or Action::BacktrackFix if matched.
	Outcome OnWordCommitted(const std::wstring& rawWord, LayoutId curLay, uint64_t nowMs);

	// Window switch, mouse click, cursor jump, password field, or autoswitch_off: drop all pending state.
	void OnWindowOrClick();

	bool HasPendingUndo() const { return m_pendingUndo.active; }
	bool HasPendingMiss() const { return m_pendingMiss.active; }

private:
	struct PendingUndo {
		bool active = false;
		std::wstring rawTyped;
		std::wstring rawSwitched;
		std::wstring typedCoreLower;
		std::wstring switchedCoreLower;
		LayoutId fromLay = 0;
		LayoutId toLay = 0;
		std::wstring fromLang;
		std::wstring toLang;
		bool isEarly = false;
		bool isForced = false;
		uint64_t ts = 0;
		size_t erasedCount = 0;
		size_t fullWordLen = 0;
		bool layoutReturned = false;
	};

	struct PendingMiss {
		bool active = false;
		std::wstring rawTyped;
		std::wstring typedCoreLower;
		LayoutId layA = 0;
		std::wstring langA;
		std::vector<ConversionCandidate> conversions;
		uint64_t ts = 0;
		size_t erasedCount = 0;
		bool layoutSwitched = false;
		LayoutId switchedTo = 0;
	};

	PendingUndo m_pendingUndo;
	PendingMiss m_pendingMiss;
	// Recent auto-switches (typedCoreLower, switchedCoreLower) to prevent Stream B from learning a late undo backwards.
	std::deque<std::pair<std::wstring, std::wstring>> m_recentSwitches;
};
