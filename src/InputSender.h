#pragma once

#include "KeysStruct.h"

struct InputSender
{
private:
	std::vector<INPUT> list;
public:

	void Send();

	void Clear()
	{
		list.clear();
	}
	void Add(TKeyCode key, KeyState state, TScanCode_Ext scan = {})
	{
		INPUT cur;
		SwZeroMemory(cur);
		cur.type = INPUT_KEYBOARD;

		if (scan.scan != 0) {
			cur.ki.wScan = scan.scan;
			SetFlag(cur.ki.dwFlags, KEYEVENTF_SCANCODE);
			if (scan.is_ext) {
				SetFlag(cur.ki.dwFlags, KEYEVENTF_EXTENDEDKEY);
			}
		}
		else {
			if (key == 0) {
				LOG_WARN(L"try add empty key");
				return;
			}
			cur.ki.wVk = key;
			// Скан-код и флаг extended - как у настоящей клавиши. Без KEYEVENTF_EXTENDEDKEY Windows принимает
			// отпускание VK_RCONTROL за отпускание левого Ctrl: правый остаётся нажатым, и напечатанный следом
			// текст уходит как Ctrl+буквы. То же с правым Alt, Win, стрелками, Insert/Delete, Home/End и т. п.
			if (key < 0x100) {
				UINT sc = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
				if (HIBYTE(sc) != 0xE1) { // Pause (E1 1D 45) одним скан-кодом не описать
					cur.ki.wScan = LOBYTE(sc);
					// Для Home, End, стрелок, Insert, Delete, PageUp/PageDown Windows отдаёт скан-код цифрового
					// блока (0x47 и т. п.) без E0. Без флага это клавиша цифрового блока, и при включённом NumLock
					// Windows отпускает для неё Shift: Shift+Home становился Home, выделения не было.
					if (HIBYTE(sc) == 0xE0 || Utils::is_in(key, VK_HOME, VK_END, VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN,
						VK_INSERT, VK_DELETE, VK_PRIOR, VK_NEXT)) {
						SetFlag(cur.ki.dwFlags, KEYEVENTF_EXTENDEDKEY);
					}
				}
			}
		}

		if (state == KEY_STATE_UP)
			SetFlag(cur.ki.dwFlags, KEYEVENTF_KEYUP);

		list.push_back(cur);
	}
	void AddScanCode(const TKeyBaseInfo& key, KeyState keyState = KEY_STATE_DOWN)
	{
		if (key.is_shift) {
			Add(VK_LSHIFT, keyState);
		}

		if (key.scan_code.scan == 0) {
			Add(key.vk_code, keyState);
		}
		else {
			Add(0, keyState, key.scan_code);
		}
	}
	void AddPressVk(TKeyCode vk, int num = 1)	{
		for (int i = 0; i < num; i++) {
			Add(vk, KEY_STATE_DOWN);
			Add(vk, KEY_STATE_UP);
		}
	}
	static void SendVkKey(TKeyCode vk, int num = 1) {
		InputSender is;
		is.AddPressVk(vk, num);
		is.Send();
	}
	void AddDownVk(const CHotKey& key) {
		for (const auto& k : key ) {
			Add(k, KEY_STATE_DOWN);
		}
	}
	void AddUpVk(const CHotKey& key) {
		for (const auto& k : key | std::views::reverse) {
			Add(k, KEY_STATE_UP);
		}
	}
	static void SendWithPause(const CHotKey& key)
	{
		if (key.Size() == 0) return;
		// Модификатор и основная клавиша отдельно с паузами (SleepMs): иначе быстрое Ctrl+V в занятом окне
		// (после смены раскладки или повторной конвертации) иногда приходит уже без Ctrl и заменяет текст на "v".
		if (key.Size() == 2) {
			const TKeyCode* p = key.begin();
			if (CHotKey::IsKnownMods(p[0]) && !CHotKey::IsKnownMods(p[1])) {
				auto one = [](TKeyCode vk, KeyState st) {
					InputSender is;
					is.Add(vk, st);
					is.Send();
				};
				one(p[0], KEY_STATE_DOWN);
				SleepMs(10);
				one(p[1], KEY_STATE_DOWN);
				SleepMs(15);
				one(p[1], KEY_STATE_UP);
				SleepMs(10);
				one(p[0], KEY_STATE_UP);
				return;
			}
		}
		InputSender is;
		is.AddDownVk(key);
		is.Send();
		SleepMs(15);
		is.Clear();
		is.AddUpVk(key);
		is.Send();
	}
	void AddPressVk(const CHotKey& key)	{
		if (key.Size() == 0) return;
		AddDownVk(key);
		AddUpVk(key);
	}
	void AddUnicodePress(wchar_t symbol) {
		INPUT cur = {};
		cur.type = INPUT_KEYBOARD;
		cur.ki.wScan = symbol;
		cur.ki.dwFlags = KEYEVENTF_UNICODE;
		list.push_back(cur);
		cur.ki.dwFlags |= KEYEVENTF_KEYUP;
		list.push_back(cur);
	}
	static void SendHotKey(const CHotKey& key) {
		InputSender is;
		is.AddPressVk(key);
		is.Send();
	}
	void AddPressBase(const TKeyBaseInfo& key)
	{
		AddScanCode(key, KEY_STATE_DOWN);
		AddScanCode(key, KEY_STATE_UP);
	}
	// Те же клавиши, но готовыми символами (KEYEVENTF_UNICODE): что даёт каждая клавиша с её Shift в
	// раскладке lay, считаем сами. Программе не нужно ни состояние Shift, ни уже сменённая раскладка.
	// Клавиша без символа уходит клавишей.
	// Что печатает клавиша с её Shift в раскладке lay; пусто - клавиша без символа (Tab, Enter и т. п.).
	static std::wstring KeyText(const TKeyBaseInfo& key, HKL lay, bool is_now_caps) {
		if (key.altgr_char) return std::wstring(1, key.altgr_char);
		UINT vk = key.scan_code.scan ? key.scan_code.to_vk_or_def(lay, key.vk_code) : key.vk_code;
		UINT sc = key.scan_code.scan ? key.scan_code.scan : MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, lay);
		BYTE state[256] = {};
		if (key.is_shift) state[VK_SHIFT] = 0x80;
		if (is_now_caps) state[VK_CAPITAL] = 0x01;
		wchar_t buf[8] = {};
		// Флаг 4: не трогать состояние клавиатуры (мёртвые клавиши), Windows 10 1607 и новее.
		int n = vk ? ToUnicodeEx(vk, sc, state, buf, 8, 4, lay) : 0;
		if (n <= 0 || buf[0] < L' ') return {};
		return std::wstring(buf, n);
	}

	// Мёртвая клавиша (надстрочный знак), что висит в Windows, примешивается к букве: ToUnicodeEx отдаёт её вместе с буквой и
	// с флагом 4 (Keira, раскладка Бирмана, 1.5.5: "п˘ри¨вет", "hel˝lǒ" - на одни клавиши по два знака, хотя мёртвых клавиш
	// не нажимала). Пока перепечатываем, человек не печатает (его клавиши придержаны) - висящий знак ничей: сбросить. Висит
	// ли - пробел без изменения состояния (флаг 4) даёт не пробел; сброс - тот же пробел с изменением. В раскладках без мёртвых
	// клавиш (русская, английская) - один вызов на букву, и только.
	static void DropDeadKey(HKL lay) {
		const UINT sc = MapVirtualKeyExW(VK_SPACE, MAPVK_VK_TO_VSC, lay);
		BYTE state[256] = {};
		wchar_t buf[8] = {};
		for (int i = 0; i < 2; i++) {
			if (ToUnicodeEx(VK_SPACE, sc, state, buf, 8, 4, lay) == 1 && buf[0] == L' ') return;
			LOG_ANY("retype: a dead key was waiting in Windows, dropped");
			ToUnicodeEx(VK_SPACE, sc, state, buf, 8, 0, lay);
		}
	}

	// Точная пауза в миллисекундах (таймер высокого разрешения Windows 10 1803+): обычный Sleep(1..8) ждёт до следующего
	// тика системного таймера (15,6 мс), поэтому уменьшение задержки ниже 8 мс не ускоряло перепечатку (форум,
	// AlexPORTrb, 30.10.2026).
	static void SleepMs(int ms) {
		if (ms <= 0) return;
		struct WaitTimer {
			HANDLE h = CreateWaitableTimerExW(
				nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
			~WaitTimer() {
				if (h) CloseHandle(h);
			}
		};
		static thread_local WaitTimer timer;
		if (timer.h) {
			LARGE_INTEGER due{};
			due.QuadPart = -10000LL * ms;
			if (SetWaitableTimer(timer.h, &due, 0, nullptr, nullptr, FALSE)) {
				WaitForSingleObject(timer.h, (DWORD)ms + 20);
				return;
			}
		}
		Sleep((DWORD)ms);
	}

	// delay_ms > 0: по одной клавише, с паузой после каждой (см. retype_delay_ms); stop() - бросить (курсор переехал).
	// per_key_caps = true: брать is_caps каждой клавиши (не один флаг на весь буфер).
	static void SendKeysAsText(const TKeyRevert& sendData, HKL lay, bool is_now_caps, int delay_ms = 0,
	                           const std::function<bool()>& stop = nullptr, bool per_key_caps = false) {

		InputSender inputSender;

		LOG_ANY("Send {} keys as text, lay {}, is_now_caps: {}, delay {}", sendData.size(), (void*)lay, is_now_caps, delay_ms);

		// KeyText вызывает ToUnicodeEx с флагом 4 (состояние клавиатуры не меняется), поэтому достаточно сбросить
		// висящий мертвый знак один раз перед циклом, а не на каждый символ.
		if (!sendData.empty()) DropDeadKey(lay);

		for (const auto& key : sendData) {
			auto text = KeyText(key, lay, per_key_caps ? key.is_caps : is_now_caps);
			if (text.empty()) {
				inputSender.AddPressBase(key);
			}
			for (wchar_t c : text) {
				inputSender.AddUnicodePress(c);
			}
			if (delay_ms > 0) {
				if (stop && stop()) return;
				inputSender.Send();
				inputSender.Clear();
				SleepMs(delay_ms);
			}
		}

		if (stop && stop()) return;
		inputSender.Send();
	}

	// Готовые символы (KEYEVENTF_UNICODE); delay_ms > 0 - по одному, с паузой после каждого.
	static void SendTextPaced(const std::wstring& text, int delay_ms, const std::function<bool()>& stop = nullptr) {
		InputSender inputSender;
		for (wchar_t c : text) {
			inputSender.AddUnicodePress(c);
			if (delay_ms > 0) {
				if (stop && stop()) return;
				inputSender.Send();
				inputSender.Clear();
				SleepMs(delay_ms);
			}
		}
		if (stop && stop()) return;
		inputSender.Send();
	}

	// count нажатий клавиши; delay_ms > 0 - по одному, с паузой после каждого.
	static void SendVkKeyPaced(TKeyCode vk, int count, int delay_ms, const std::function<bool()>& stop = nullptr) {
		if (delay_ms <= 0) {
			if (!(stop && stop())) SendVkKey(vk, count);
			return;
		}
		for (int i = 0; i < count; i++) {
			if (stop && stop()) return;
			SendVkKey(vk);
			SleepMs(delay_ms);
		}
	}

	static void SendKeys(const TKeyRevert& sendData, bool is_now_caps) {

		InputSender inputSender;

		LOG_ANY("Send {} keys. is_now_caps: {}", sendData.size(), is_now_caps);

		for (auto key : sendData)
		{
			//if (isCaps) key.revert_shift();
			inputSender.AddPressBase(key);
		}

		inputSender.Send();
	}

};
