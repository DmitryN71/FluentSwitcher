#include "BacktrackLearner.h"

#include <algorithm>

void BacktrackLearner::OnAutoSwitch(const std::wstring& rawTyped, const std::wstring& rawSwitched,
                                    LayoutId fromLay, LayoutId toLay,
                                    const std::wstring& fromLang, const std::wstring& toLang,
                                    bool isEarly, bool isForced, uint64_t nowMs) {
	const std::wstring typedCore = AutoSwitch::Lower(AutoSwitch::Letters(rawTyped).core);
	const std::wstring switchedCore = AutoSwitch::Lower(AutoSwitch::Letters(rawSwitched).core);
	if (typedCore.empty() || switchedCore.empty()) return;

	m_pendingUndo = {};
	m_pendingUndo.active = true;
	m_pendingUndo.rawTyped = rawTyped;
	m_pendingUndo.rawSwitched = rawSwitched;
	m_pendingUndo.typedCoreLower = typedCore;
	m_pendingUndo.switchedCoreLower = switchedCore;
	m_pendingUndo.fromLay = fromLay;
	m_pendingUndo.toLay = toLay;
	m_pendingUndo.fromLang = fromLang;
	m_pendingUndo.toLang = toLang;
	m_pendingUndo.isEarly = isEarly;
	m_pendingUndo.isForced = isForced;
	m_pendingUndo.ts = nowMs;
	m_pendingUndo.erasedCount = 0;
	m_pendingUndo.fullWordLen = rawSwitched.size();
	m_pendingUndo.layoutReturned = (fromLay == toLay);

	// An auto-switch invalidates any previous missed-word tracking.
	m_pendingMiss = {};

	m_recentSwitches.emplace_back(typedCore, switchedCore);
	if (m_recentSwitches.size() > 64) m_recentSwitches.pop_front();
}

void BacktrackLearner::OnWordMissed(const std::wstring& rawTyped, LayoutId layA, const std::wstring& langA,
                                    std::vector<ConversionCandidate> conversions, uint64_t nowMs) {
	const std::wstring core = AutoSwitch::Lower(AutoSwitch::Letters(rawTyped).core);
	if (core.size() < 2 || conversions.empty()) return;

	// If Stream A is actively waiting for the user to retype after erasing, do not overwrite it;
	// Stream B only starts on a fresh missed word when Stream A is not mid-backtrack.
	m_pendingMiss = {};
	m_pendingMiss.active = true;
	m_pendingMiss.rawTyped = rawTyped;
	m_pendingMiss.typedCoreLower = core;
	m_pendingMiss.layA = layA;
	m_pendingMiss.langA = langA;
	m_pendingMiss.conversions = std::move(conversions);
	m_pendingMiss.ts = nowMs;
	m_pendingMiss.erasedCount = 0;
	m_pendingMiss.layoutSwitched = false;
	m_pendingMiss.switchedTo = 0;
}

void BacktrackLearner::OnBackspace(uint64_t nowMs) {
	if (m_pendingUndo.active) {
		if (nowMs >= m_pendingUndo.ts && nowMs - m_pendingUndo.ts <= kUndoWindowMs) {
			m_pendingUndo.erasedCount++;
		} else {
			m_pendingUndo = {};
		}
	}
	if (m_pendingMiss.active) {
		if (nowMs >= m_pendingMiss.ts && nowMs - m_pendingMiss.ts <= kMissWindowMs) {
			m_pendingMiss.erasedCount++;
		} else {
			m_pendingMiss = {};
		}
	}
}

void BacktrackLearner::OnLayoutChange(LayoutId newLay, uint64_t nowMs) {
	if (m_pendingUndo.active) {
		if (nowMs >= m_pendingUndo.ts && nowMs - m_pendingUndo.ts <= kUndoWindowMs) {
			if (newLay == m_pendingUndo.fromLay) m_pendingUndo.layoutReturned = true;
		} else {
			m_pendingUndo = {};
		}
	}
	if (m_pendingMiss.active) {
		if (nowMs >= m_pendingMiss.ts && nowMs - m_pendingMiss.ts <= kMissWindowMs) {
			if (newLay != m_pendingMiss.layA && newLay != 0) {
				m_pendingMiss.layoutSwitched = true;
				m_pendingMiss.switchedTo = newLay;
			}
		} else {
			m_pendingMiss = {};
		}
	}
}

BacktrackLearner::Outcome BacktrackLearner::OnWordCommitted(const std::wstring& rawWord, LayoutId curLay, uint64_t nowMs) {
	Outcome out;
	const std::wstring core = AutoSwitch::Lower(AutoSwitch::Letters(rawWord).core);

	// --- Stream A: Backtrack undo of a recent auto-switch ---
	if (m_pendingUndo.active) {
		const bool withinWindow = nowMs >= m_pendingUndo.ts && nowMs - m_pendingUndo.ts <= kUndoWindowMs;
		const size_t minErased = (std::max<size_t>)(2, m_pendingUndo.fullWordLen > 0 ? m_pendingUndo.fullWordLen - 1 : 2);
		const bool erasedEnough = m_pendingUndo.erasedCount >= minErased;
		const bool backToFrom = curLay == m_pendingUndo.fromLay && (m_pendingUndo.layoutReturned || m_pendingUndo.fromLay == m_pendingUndo.toLay);
		const bool wordMatches = !core.empty() &&
			(core == m_pendingUndo.typedCoreLower ||
			 (m_pendingUndo.isEarly && core.starts_with(m_pendingUndo.typedCoreLower)));

		if (withinWindow && erasedEnough && backToFrom && wordMatches) {
			out.action = Action::BacktrackUndo;
			out.word = core;
			out.typed = m_pendingUndo.rawSwitched;
			out.typedLang = m_pendingUndo.fromLang;
			out.targetLang = m_pendingUndo.toLang;
			out.switchedCore = m_pendingUndo.switchedCoreLower;
			out.wasForced = m_pendingUndo.isForced;
			out.wasEarly = m_pendingUndo.isEarly;
			m_pendingUndo = {};
			m_pendingMiss = {};
			return out;
		}
		if (!withinWindow) {
			m_pendingUndo = {};
		}
	}

	// --- Stream B: Backtrack fix of a missed word ---
	if (m_pendingMiss.active) {
		const bool withinWindow = nowMs >= m_pendingMiss.ts && nowMs - m_pendingMiss.ts <= kMissWindowMs;
		const bool erasedEnough = m_pendingMiss.erasedCount >= m_pendingMiss.rawTyped.size();
		const bool switchedLayout = curLay != m_pendingMiss.layA && curLay != 0;

		if (withinWindow && erasedEnough && switchedLayout && !core.empty()) {
			const ConversionCandidate* matched = nullptr;
			for (const auto& c : m_pendingMiss.conversions) {
				if (c.layout != curLay) continue;
				const std::wstring convCore = AutoSwitch::Lower(AutoSwitch::Letters(c.converted).core);
				if (!convCore.empty() && convCore == core) {
					matched = &c;
					break;
				}
			}

			if (matched) {
				// Guard against late undo of a recent auto-switch (would otherwise teach the reverse).
				bool isLateUndo = false;
				for (const auto& [was, became] : m_recentSwitches) {
					if (!became.empty() && m_pendingMiss.typedCoreLower.starts_with(became) && core.starts_with(was)) {
						isLateUndo = true;
						break;
					}
				}
				if (!isLateUndo) {
					out.action = Action::BacktrackFix;
					out.word = rawWord;
					out.typed = m_pendingMiss.rawTyped;
					out.typedLang = m_pendingMiss.langA;
					out.targetLang = matched->lang;
					m_pendingMiss = {};
					return out;
				}
			}
			// Erased and typed a DIFFERENT word in the new layout -> consume pendingMiss without learning.
			m_pendingMiss = {};
		} else if (!withinWindow) {
			m_pendingMiss = {};
		}
	}

	return out;
}

void BacktrackLearner::OnWindowOrClick() {
	m_pendingUndo = {};
	m_pendingMiss = {};
}
