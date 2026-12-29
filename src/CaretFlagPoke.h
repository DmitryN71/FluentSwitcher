#pragma once

#include <atomic>
#include <mutex>

// Окно флажка у текстового курсора (CaretFlag.h). Хуки клавиатуры и мыши из своих потоков только
// "толкают" его: что-то могло сдвинуть каретку - проверить через delay мс.

namespace CaretFlagDetails {
	inline std::atomic<HWND> g_wnd{};
	constexpr UINT WM_Poke = WM_APP + 0x51;
	constexpr UINT WM_ProbeDone = WM_APP + 0x52;

	enum PokeReason : LPARAM {
		PokeNormal = 0,       // движение каретки / прокрутка (не триггер "ненадолго")
		PokeClick = 1,        // клик мышью в поле (brief_on_click)
		PokeLayoutOrCaps = 2, // смена раскладки / CapsLock (brief_on_layout)
		PokeTypingKey = 3,    // печатная клавиша: в режиме "При паузе в наборе" прячет флажок и перезапускает таймер
	};

	// Системная каретка окна впереди в последний раз, когда нажали кнопку мыши или сменилось окно (CaretMark).
	struct Mark {
		HWND wnd = nullptr;
		RECT rc{};
	};
	inline std::mutex g_markMtx;
	inline Mark g_mark;
}

// reason - причина толчка (клик, CapsLock/раскладка, печатная клавиша).
inline void CaretFlagPoke(UINT delay = 40, CaretFlagDetails::PokeReason reason = CaretFlagDetails::PokeNormal) {
	if (HWND wnd = CaretFlagDetails::g_wnd.load(std::memory_order_relaxed)) {
		PostMessage(wnd, CaretFlagDetails::WM_Poke, delay, (LPARAM)reason);
	}
}
inline void CaretFlagPoke(UINT delay, bool brief) {
	CaretFlagPoke(delay, brief ? CaretFlagDetails::PokeClick : CaretFlagDetails::PokeNormal);
}

// Запомнить, где сейчас системная каретка окна впереди: перехват мыши - на нажатии кнопки и прокрутке колесом, до
// программы (щелчок её ещё не сдвинул), флажок - при смене окна. PowerPoint (CaretFlag.h, CaretMoved): каретка с тех пор не сдвинулась - текст
// не редактируют, она стоит там, где была.
inline void CaretMark() {
	HWND fg = GetForegroundWindow();
	GUITHREADINFO gti = { sizeof(gti) };
	if (!fg || !GetGUIThreadInfo(GetWindowThreadProcessId(fg, nullptr), &gti)) return;
	std::lock_guard lock(CaretFlagDetails::g_markMtx);
	CaretFlagDetails::g_mark = { gti.hwndCaret, gti.rcCaret };
}
