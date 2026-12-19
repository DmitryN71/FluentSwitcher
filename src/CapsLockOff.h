#pragma once

// Решение перехвата для физического CapsLock при "Отключить CapsLock" (capslock_off):
//   - CapsLock выключен: нажатие и отпускание не доходят до Windows (ПРОПИСНЫЕ не включаются);
//   - CapsLock уже включен (просочился через UAC, экран блокировки, окно от администратора, RDP или через "Нажать CapsLock"):
//     обычное нажатие без Ctrl/Alt/Win и его парное отпускание пропускаются, чтобы CapsLock всегда можно было погасить;
//   - автоповтор удерживаемой клавиши (hold) проглатывается, а парное отпускание все равно пропускается.
struct CapsLockOffFilter {
	bool passUp = false;

	bool Swallow(bool up, bool hold, bool capsOn, bool hasCommandMod) {
		if (up) {
			if (passUp) {
				passUp = false;
				return false;
			}
			return true;
		}
		if (!hold) {
			if (capsOn && !hasCommandMod) {
				passUp = true;
				return false;
			}
			passUp = false;
		}
		return true;
	}
};
