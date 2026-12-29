// Придержанные нажатия ("ДВе ЗАглавные", TwoCaps.h; автопереключение, AutoSwitch.h). Слово исправляется в конце
// (пробел, Enter, Tab или знак сразу после него) или посреди слова, а пальцы в это время печатают дальше: если их
// нажатия дойдут до программы, пока движок стирает и перепечатывает слово, буквы перемешаются. Поэтому после такой
// клавиши хук не пропускает нажатия, а копит их, и поток хука потом отправляет их в том же порядке; нажатия с
// клавиатуры - клавишей, что на том же месте в раскладке, какая стоит при отправке (SendBatch).
//
// Всё состояние - в потоке хука: вызовы хука и сообщения его окна идут в нём по очереди, блокировки не нужны. У каждой
// придержки свой номер (Start): рабочий поток получает его в сообщении о клавише, исправляет, только пока держится она
// (Allowed), и просит отпустить её же (RequestRelease) - запоздалый ответ (через 3 с всё отпускается само) не тронет
// следующую. Отпущенное уходит порциями: до конца слова (пробел, Enter, Tab), клавиши не буквы (Shift, Pause, Ctrl:
// ею могут нажать сочетание) или нажатия при Ctrl, Alt, Win (сочетание) включительно - она проходит через хук
// последней в порции, и на ней слово проверяется, а
// сочетание делается, как набранное руками (сочетание тоже держит придержку, пока движок его не сделает); остальное
// ждёт - его отправит следующая порция (Next), если эта проверка не начала новую придержку. Новые нажатия, пока что-то
// держится или возвращается, встают в очередь (Busy).
// Движок печатает исправление (Claim) - таймаут ждёт, пока он не закончит (но не дольше 15 с): длинное слово при
// медленной перепечатке печатается дольше 3 с.
//
// SendInput из потока хука прогоняет отправленное через хук тут же, внутри себя: нажатия возвращаются (OnReplayed)
// раньше, чем он вернёт управление. Поэтому возвращающиеся считаются до отправки, а следующая порция уходит только из
// цикла сообщений окна (WM_Next), не из хука. (В 1.5.0-test4 счёт шёл после отправки, не сходился, и клавиатура после
// первого переключения выпускала по клавише раз в 3 с.)
//
// Клавиатура не должна залипать ни при какой ошибке: пока что-то держится, таймер окна раз в полсекунды проверяет
// сроки (Tick) - движок не ответил за 3 с - отдать всё сразу; отправленное не вернулось через хук (его съел чужой хук:
// сразу после SendInput, если остальные вернулись внутри него, иначе через 1 с) - не ждать его; SendInput отправил не
// всё (другой рабочий стол) - остальное ещё раз по таймеру. Три неудачи подряд - 5 минут не придерживать вовсе
// (исправлений в это время нет). Чужая программа, подменившая нашу клавишу своей посреди отправки (AutoHotkey), -
// её клавиша проходит на месте нашей (InPlace).
// Проверка без клавиатуры - tools\test_hold.cmd.
//
// Придерживать стоит, только если слово может подойти под правило: хук видит лишь клавиши и Shift, поэтому
// грубо смотрит на регистр букв (Track, EndWord), а точно решает движок по символам. Автопереключению годится
// любое слово из двух букв и больше без цифр и команд: проверка в движке - доли миллисекунды, и если менять нечего,
// придержанного обычно нет вовсе (следующая клавиша приходит позже).
//
// Посреди слова (автопереключение, не дожидаясь конца слова) - так же: с четвёртой по восьмую букву хук пропускает
// букву, а следующие нажатия придерживает, пока движок решает, не переключить ли уже сейчас (EarlyPoint; проверка -
// несколько миллисекунд). Движок решил, что посреди этого слова больше нечего (переключил или не его случай), - earlyDone, и до
// конца слова буквы идут без задержки.
#pragma once

#include "globals.h"
#include "ConsolePrograms.h"
#include "RemoteDesktop.h"

#include <algorithm>
#include <deque>
#include <string>
#include <unordered_set>
#include <vector>

namespace KeyHold {

inline const ULONG_PTR c_Replayed = c_MyInjectedId ^ (ULONG_PTR)0x5EB1A7EDu; // так помечены отправленные заново
// Окну потока хука: отпустить (wParam - номер придержки, lParam 1 - по таймауту).
inline const UINT WM_Release = WM_APP + 0x61;
inline const UINT WM_Next = WM_APP + 0x62;  // окну потока хука: отправить следующую порцию
inline constexpr UINT_PTR kTimer = 0x61;    // таймер окна потока хука, пока что-то держится (Tick)
inline std::atomic<HWND> window = nullptr; // окно потока хука (HookerThread.h)

// Отправка нажатий, сообщения окну и часы - через указатели: проверка (tools\test_hold.cpp) подменяет их и гоняет
// придержку без клавиатуры.
inline UINT(WINAPI* sendInput)(UINT, LPINPUT, int) = ::SendInput;
inline BOOL(WINAPI* postMessage)(HWND, UINT, WPARAM, LPARAM) = ::PostMessageW;
inline ULONGLONG(WINAPI* now)() = ::GetTickCount64;

// Номер придержки, которую сейчас можно исправлять; 0 - никакую: отпущена (движок не ответил за 3 с), пальцы печатают
// дальше, и позднее исправление стёрло бы не то. kSending - движок её исправляет (Claim).
inline constexpr unsigned kSending = 0x80000000u;
inline std::atomic<unsigned> current = 0;
// Рабочий поток: придержка id ещё держится - исправлять можно.
inline bool Allowed(unsigned id) {
	return id != 0 && (current & ~kSending) == id;
}
// Рабочий поток: начать печатать исправление придержки id (таймаут подождёт); false - её уже отпустили.
inline bool Claim(unsigned id) {
	unsigned expected = id;
	if (id && current.compare_exchange_strong(expected, id | kSending)) return true;
	return id && expected == (id | kSending);
}
// ... и закончить.
inline void Unclaim(unsigned id) {
	if (!id) return;
	unsigned expected = id | kSending;
	current.compare_exchange_strong(expected, id);
}
struct Claimed {
	unsigned id;
	~Claimed() { Unclaim(id); }
};

// Курсор переезжал (щелчок, другое окно): рабочий поток бросает печатать исправление, иначе оно ушло бы в другое место.
inline std::atomic<unsigned> caretMoves = 0;

// ----- поток хука -----
inline unsigned generation = 0; // номер последней придержки
inline bool active = false;     // придержка: движок решает
inline ULONGLONG since = 0;     // начало придержки или последней отправки - от него сроки
inline bool timedOut = false;
// Придержанное нажатие; physical - с клавиатуры (не от другой программы): его клавишу можно назвать по месту на
// клавиатуре в раскладке, какая стоит при отправке (Send).
struct Held {
	INPUT in;
	bool physical = false;
};
inline std::deque<Held> held;
inline WORD downAs[512] = {}; // клавиша по месту (scan, 0x100 - расширенная): каким другим VK ушло её нажатие
inline size_t KeyPlace(DWORD scan, bool ext) { return (scan & 0xFF) | (ext ? 0x100 : 0); }
// Нажатие или отпускание с клавиатуры прошло мимо очереди - той клавишей, что дала Windows: то, каким VK ушло нажатие
// этой клавиши раньше, к нему уже не относится. Иначе отпускание её, придержанное потом, ушло бы чужой клавишей, а
// своя осталась бы нажатой (немецкая или французская раскладка после автопереключения).
inline void PassedLive(const KBDLLHOOKSTRUCT& k) {
	if (!(k.flags & LLKHF_INJECTED)) downAs[KeyPlace(k.scanCode, k.flags & LLKHF_EXTENDED)] = 0;
}
// Перехват подключили заново, клавиши забыли (Hooker::ClearAllKeys): забыть и это.
inline void ForgetRemaps() { std::fill(std::begin(downAs), std::end(downAs), WORD(0)); }

// Раскладка поля с фокусом - та же, что у движка (Utils::GetFocusedWndInfo): у окна впереди она бывает другой (окно
// Магазина - рамка ApplicationFrameHost, консоль - поток другой программы, окна впереди нет - поток хука).
inline HKL FocusLayout() {
	if (const HKL lay = Utils::GetFocusedWndInfo().lay) return lay;
	return GetKeyboardLayout(GetWindowThreadProcessId(GetForegroundWindow(), nullptr));
}
inline size_t replaying = 0;    // столько отправленных заново ещё не прошло через хук
// Нажатия других программ (AutoHotkey, Claude Enter Swap), отправленные заново, - с их собственной меткой (dwExtraInfo):
// по ней программа узнаёт своё и не принимает его за нажатое человеком. С нашей меткой AutoHotkey принимал наш повтор
// своего Enter за настоящий Enter, срабатывало его правило "Enter - Shift+Enter", и Ctrl+Enter в Claude отправлял
// сообщение только с третьего раза (а Shift залипал; Дмитрий 09.10.2026). Свои повторы таких нажатий узнаём по порядку:
// они возвращаются через хук в том же порядке, в каком ушли.
inline std::deque<INPUT> foreignOut;
// Отправленные заново больше не ждём (не вернулись, таймаут, перехват подключили заново).
inline void ReplaysGone() {
	replaying = 0;
	foreignOut.clear();
}
// Нажатие от программы (LLKHF_INJECTED) - наш повтор её нажатия? Да - вычеркнуть его (и пропавшие перед ним: их съел
// чужой перехват).
inline bool ForeignReplay(const KBDLLHOOKSTRUCT& k) {
	if (!(k.flags & LLKHF_INJECTED)) return false;
	const bool up = k.flags & LLKHF_UP;
	for (size_t i = 0; i < foreignOut.size(); i++) {
		const KEYBDINPUT& o = foreignOut[i].ki;
		const bool unicode = o.dwFlags & KEYEVENTF_UNICODE;
		if (o.dwExtraInfo != k.dwExtraInfo || ((o.dwFlags & KEYEVENTF_KEYUP) != 0) != up) continue;
		if (unicode ? (k.vkCode == VK_PACKET && k.scanCode == o.wScan) : k.vkCode == o.wVk) {
			foreignOut.erase(foreignOut.begin(), foreignOut.begin() + i + 1);
			return true;
		}
	}
	return false;
}
inline bool batchEnded = false; // последнее отправленное прошло через хук: что дальше - AfterKey
inline bool flushing = false;   // последняя отправка - всё сразу после неудачи (не в счёт удачи)
inline bool sending = false;    // поток хука внутри SendInput (SendBatch): хук сейчас зовётся из него
inline bool syncSendInput = true; // в Windows WH_KEYBOARD_LL вызывается синхронно внутри SendInput (для тестов с async-доставкой - false)
inline bool sendFailed = false; // последняя отправка не ушла вся: остальное - по таймеру
inline int sendFailCount = 0;   // сколько раз подряд SendInput не смог отправить порцию (лимит 5 -> AbortAll)
inline int failures = 0;        // неудач подряд (таймаут, отправленное не вернулось)
inline ULONGLONG pauseMs = 15 * 1000; // пауза после 3 неудач подряд: 15 с -> 60 с, сбрасывается на успехе
inline ULONGLONG pausedUntil = 0; // три неудачи подряд - до этого момента не придерживать

// Рабочий поток: решено, исправлять или нет, - можно отпускать придержку id.
inline void RequestRelease(unsigned id) {
	if (HWND w = window) postMessage(w, WM_Release, id, 0);
}

// Следующая порция - из цикла сообщений (OnNext): SendInput внутри хука вызвал бы хук ещё глубже.
inline void Next() {
	if (HWND w = window) postMessage(w, WM_Next, 0, 0);
}

// Пока что-то держится - таймер проверяет сроки (Tick), даже если клавиши больше не нажимают.
inline void Watch() {
	if (HWND w = window) SetTimer(w, kTimer, 500, nullptr);
}

// Нажатия держатся: идёт придержка, отправленное ещё возвращается или ждёт своей порции.
inline bool Busy() {
	return active || replaying > 0 || !held.empty();
}

// Нажатие от другой программы посреди нашей отправки - её ответ на нашу клавишу (AutoHotkey, PowerToys меняют одну
// клавишу на другую; Windows добавляет Ctrl к AltGr): пропустить на месте той клавиши, а не в конец очереди.
inline bool InPlace(const KBDLLHOOKSTRUCT& k) {
	return sending && (k.flags & LLKHF_INJECTED);
}

// Можно начать придержку на этом нажатии: ничего не держится и не возвращается (отправленное заново - последнее в
// порции), и придержка не на паузе после неудач.
inline bool CanStart() {
	return !active && replaying == 0 && now() >= pausedUntil;
}

// Консоль (командная строка, Windows Terminal, ConEmu, mintty): там команды и пути, а не слова - не исправляем.
inline bool IsConsoleWindow(HWND w) {
	wchar_t cls[64] = {};
	GetClassNameW(w, cls, 64);
	for (const wchar_t* name : { L"ConsoleWindowClass", L"CASCADIA_HOSTING_WINDOW_CLASS", L"VirtualConsoleClass", L"mintty" })
		if (wcscmp(cls, name) == 0) return true;
	return false;
}

// Кэш CanHold по (fg, pid, cfg): сбрасывается на EVENT_SYSTEM_FOREGROUND, чтобы не звать OpenProcess /
// OpenProcessToken / GetTokenInformation на каждом слове внутри WH_KEYBOARD_LL.
struct CanHoldCache {
	HWND fg = nullptr;
	DWORD pid = 0;
	const ProgramConfig* cfg = nullptr;
	bool result = false;
};
inline CanHoldCache canHoldCache;
inline void InvalidateCanHoldCache() { canHoldCache = {}; }

// Окно впереди запущено от администратора, а мы нет: Windows не даст отправить ему нажатия - придерживать нельзя,
// они бы пропали. Окно удалённого рабочего стола или виртуальной машины (RemoteDesktop.h): придерживаем, если там
// работаем (work_in_remote; без придержки нет и автопереключения - Дмитрий 09.10.2026, rc8), иначе там молчим.
// Консоль: в хуке читаем только готовый атомарный кэш ConsolePrograms::AllowedCached (без CreateToolhelp32Snapshot!).
inline bool CanHold(const std::set<std::wstring>* consolePrograms = nullptr) {
	const HWND fg = GetForegroundWindow();
	if (!fg) return false;
	if (IsConsoleWindow(fg)) {
		if (!consolePrograms || consolePrograms->empty()) return false;
		if (!ConsolePrograms::AllowedCached(fg)) return false;
	}
	DWORD pid = 0;
	GetWindowThreadProcessId(fg, &pid);
	auto cfg = conf_get_unsafe();
	if (canHoldCache.fg == fg && canHoldCache.pid == pid && canHoldCache.cfg == cfg.get())
		return canHoldCache.result;
	bool res = false;
	HANDLE process = pid ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
	if (!process) {
		res = Utils::IsSelfElevated();
	}
	else if (RemoteDesktop::IsClientProcess(process)) {
		CloseHandle(process);
		res = cfg->work_in_remote_autoswitch;
	}
	else if (Utils::IsSelfElevated()) {
		CloseHandle(process);
		res = true;
	}
	else {
		bool elevated = false;
		HANDLE token = nullptr;
		if (OpenProcessToken(process, TOKEN_QUERY, &token)) {
			TOKEN_ELEVATION e{};
			DWORD size = 0;
			elevated = GetTokenInformation(token, TokenElevation, &e, sizeof(e), &size) && e.TokenIsElevated;
			CloseHandle(token);
		}
		CloseHandle(process);
		res = !elevated;
	}
	canHoldCache = { fg, pid, cfg.get(), res };
	return res;
}

// Начать придержку; её номер - рабочему потоку. Ждущие своей порции остаются: они набраны после этой клавиши.
inline unsigned Start() {
	active = true;
	since = now();
	timedOut = false;
	if (++generation >= kSending) generation = 1;
	current = generation;
	Watch();
	return generation;
}

inline void ResetWord();

// Полный сброс придержки при UAC / блокировке экрана / исчерпании попыток SendInput: старые нажатия не вывалятся
// потом в разблокированное окно.
inline void AbortAll() {
	active = false;
	current = 0;
	timedOut = false;
	sendFailed = false;
	sendFailCount = 0;
	replaying = 0;
	flushing = false;
	batchEnded = false;
	held.clear();
	foreignOut.clear();
	ForgetRemaps();
	ResetWord();
	caretMoves++;
	if (HWND w = window) KillTimer(w, kTimer);
}

// Неудача: таймаут или отправленное не вернулось. Три подряд - короткая пауза с откатом (15 с -> 60 с), сбрасывается
// на первом успешном прохождении (вместо тихой 5-минутной паузы).
inline void Fail() {
	if (++failures < 3) return;
	failures = 0;
	pausedUntil = now() + pauseMs;
	LOG_WARN("hold: three failures in a row, pausing key hold for {} s", pauseMs / 1000);
	pauseMs = std::min<ULONGLONG>(pauseMs * 4, 60 * 1000);
}

// Сроки: отправленное не вернулось через хук за 1 с - не ждать его (не посреди отправки: она сама долгая, если
// медлит чужой хук); движок не ответил за 3 с - отпустить.
inline void CheckTimeout() {
	const ULONGLONG waited = now() - since;
	if (replaying > 0 && !sending && waited > 1000) {
		LOG_WARN("hold: {} sent keys did not come back in 1 s, not waiting for them", replaying);
		ReplaysGone();
		Fail();
		if (!active && !held.empty()) Next();
	}
	if (!active || timedOut || waited <= 3000) return;
	// Печатает исправление - подождать (не дольше 15 с); нет - забрать у него придержку, пока он не начал.
	unsigned expected = generation;
	const bool idle = current.compare_exchange_strong(expected, 0) || expected == 0;
	if (idle || waited > 15000) {
		LOG_WARN("hold: no answer for 3 s, letting the keys go");
		timedOut = true;
		current = 0;
		if (HWND w = window) postMessage(w, WM_Release, generation, 1);
	}
}

// first - в начало очереди: Enter / Tab, на котором начали придержку, а за ним уже ждут набранные позже.
inline void Hold(const KBDLLHOOKSTRUCT& k, bool first = false) {
	INPUT in{};
	in.type = INPUT_KEYBOARD;
	in.ki.wVk = (WORD)k.vkCode;
	in.ki.wScan = (WORD)k.scanCode;
	in.ki.dwFlags = ((k.flags & LLKHF_UP) ? KEYEVENTF_KEYUP : 0) | ((k.flags & LLKHF_EXTENDED) ? KEYEVENTF_EXTENDEDKEY : 0);
	// С клавиатуры - наша метка; от другой программы - её собственная (foreignOut).
	in.ki.dwExtraInfo = (k.flags & LLKHF_INJECTED) ? k.dwExtraInfo : c_Replayed;
	if (k.vkCode == VK_PACKET) { // знак Юникода от другой программы (KeePass, экранная клавиатура): он - в scanCode
		in.ki.wVk = 0;
		in.ki.dwFlags = (in.ki.dwFlags & KEYEVENTF_KEYUP) | KEYEVENTF_UNICODE;
	}
	const Held h{ in, !(k.flags & LLKHF_INJECTED) };
	if (first)
		held.push_front(h);
	else
		held.push_back(h);
	CheckTimeout();
	if (!active && replaying == 0) Next(); // ничего не держит, а очередь есть - отправить (лишнее сообщение не вредит)
}

// Отправить порцию: до первого конца слова (пробел, Enter, Tab) или клавиши не буквы включительно; all - всё сразу.
// Нажатая при Ctrl, Alt или Win буква - тоже последней: это сочетание, и на нём придержка ждёт, пока движок его
// сделает (HookerKeyboard: сочетание среди придержанных) - а набранное за ним, уйди оно той же порцией, попало бы в
// программу раньше, чем вставка или исправление.
// Клавиши с клавиатуры отправляются той клавишей, что на том же месте в раскладке сейчас: автопереключение могло
// сменить раскладку, пока они ждали, а в немецкой или французской раскладке на месте русской "н" - Z, а не Y.
// Сочетания (Ctrl, Alt, Win; не AltGr) - той клавишей, что нажата: Ctrl+Z после переключения на французскую иначе
// ушёл бы Ctrl+W и закрыл вкладку.
inline void SendBatch(bool all = false) {
	auto letter = [](WORD vk) {
		return (vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') || (vk >= VK_OEM_1 && vk <= VK_OEM_3) ||
			(vk >= VK_OEM_4 && vk <= VK_OEM_8) || vk == VK_OEM_102 || vk == VK_SPACE || vk == 0; // 0 - знак Юникода
	};
	auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
	const bool command = down(VK_CONTROL) || down(VK_MENU) || down(VK_LWIN) || down(VK_RWIN);
	// Порция кончается на каждом модификаторе: их состояние сейчас - то, при котором нажаты её клавиши.
	const bool shortcut = (down(VK_CONTROL) && !down(VK_RMENU)) || down(VK_LMENU) || down(VK_LWIN) || down(VK_RWIN);
	const HKL lay = FocusLayout();
	std::vector<INPUT> list;
	while (!held.empty()) {
		Held h = held.front();
		held.pop_front();
		INPUT& in = h.in;
		const bool up = in.ki.dwFlags & KEYEVENTF_KEYUP;
		if (h.physical && in.ki.wScan && in.ki.wVk != VK_SPACE && letter(in.ki.wVk)) {
			const bool ext = in.ki.dwFlags & KEYEVENTF_EXTENDEDKEY;
			const size_t at = KeyPlace(in.ki.wScan, ext);
			if (!up) {
				const WORD vk = shortcut ? 0 : (WORD)MapVirtualKeyExW(in.ki.wScan | (ext ? 0xE000 : 0), MAPVK_VSC_TO_VK_EX, lay);
				const bool other = vk && vk != in.ki.wVk && vk != VK_SPACE && letter(vk);
				if (other) in.ki.wVk = vk;
				downAs[at] = other ? vk : 0;
			}
			else if (downAs[at]) { // отпускание - той же клавишей, что ушло нажатие (не той, что на месте сейчас)
				in.ki.wVk = downAs[at];
				downAs[at] = 0;
			}
		}
		list.push_back(in);
		const WORD vk = in.ki.wVk;
		if (!all && (!letter(vk) || (vk == VK_SPACE && !up) || (command && !up))) break;
	}
	if (list.empty()) return;
	since = now();
	timedOut = false;
	flushing = all;
	Watch();
	replaying += list.size(); // до отправки: они возвращаются через хук ещё внутри SendInput
	for (const INPUT& in : list)
		if (in.ki.dwExtraInfo != c_Replayed) foreignOut.push_back(in);
	sending = true;
	const UINT sent = sendInput((UINT)list.size(), list.data(), sizeof(INPUT));
	const DWORD error = GetLastError();
	sending = false;
	LOG_ANY("hold: sent {} of {} held keys, {} wait", sent, list.size(), held.size());
	if (sent < list.size()) {
		// Не ушли (другой рабочий стол: UAC, блокировка) - обратно в начало очереди, ещё раз - по таймеру (Tick),
		// но не бесконечно: после 5 неудачных попыток подряд сбрасываем очередь (AbortAll).
		if (++sendFailCount >= 5) {
			LOG_WARN("hold: SendInput failed {} times in a row (error {}), aborting held queue", sendFailCount, error);
			AbortAll();
			return;
		}
		if (!sendFailed) {
			LOG_WARN("hold: {} keys not sent, error {}, will try again", list.size() - sent, error);
			Fail();
		}
		sendFailed = true;
		// Уже названные по месту (и записанные в downAs) - как есть: второй раз их не переназывать.
		for (size_t i = list.size(); i-- > sent;) {
			held.push_front({ list[i], false });
			if (list[i].ki.dwExtraInfo != c_Replayed && !foreignOut.empty()) foreignOut.pop_back(); // не ушло - не ждать
		}
		const size_t unsent = list.size() - sent;
		replaying = replaying > unsent ? replaying - unsent : 0;
	}
	else {
		sendFailed = false;
		sendFailCount = 0;
	}
	// Хук в Windows отрабатывает синхронно внутри SendInput: любой ненулевой остаток replaying сразу после возврата
	// означает, что чужой хук проглотил клавишу (включая случай sent == 1).
	if (replaying > 0 && (replaying < sent || (syncSendInput && sent > 0))) {
		LOG_WARN("hold: {} sent keys did not come back (another program's hook?), not waiting for them", replaying);
		ReplaysGone();
		if (!active && !held.empty()) Next();
	}
}

// Сообщение WM_Release в потоке хука: движок решил (или прошло 3 с - timeout).
inline void OnRelease(unsigned id, bool timeout) {
	if (id != generation || !active) return; // старая придержка или уже отпущена
	current = 0;
	active = false;
	if (timeout) {
		ReplaysGone(); // отправленные заново не вернулись - не ждать их
		Fail();
		SendBatch(true); // что-то не так - отдать клавиатуру сразу, без порций
		return;
	}
	if (replaying == 0) {
		if (held.empty()) {
			failures = 0; // ответил вовремя, держать было нечего
			pauseMs = 15 * 1000;
		}
		SendBatch();
	}
}

// Сообщение WM_Next в потоке хука: порция вернулась - следующую (на паузе - всё сразу).
inline void OnNext() {
	if (!active && replaying == 0 && !held.empty()) SendBatch(now() < pausedUntil);
}

// Таймер окна потока хука (kTimer): сроки, пока что-то держится.
inline void Tick() {
	if (!Busy()) {
		if (HWND w = window) KillTimer(w, kTimer);
		return;
	}
	CheckTimeout();
	if (!active && replaying == 0 && !held.empty()) Next();
}

// Нажатие, отправленное заново, пришло в хук (до своей обработки).
inline void OnReplayed() {
	if (replaying > 0 && --replaying == 0) {
		batchEnded = true;
		if (!flushing) {
			failures = 0; // порция вернулась вся
			pauseMs = 15 * 1000;
		}
	}
}

// После каждого нажатия: порция вернулась, а на её последней клавише придержка не началась - следующую.
inline void AfterKey() {
	if (!batchEnded) return;
	batchEnded = false;
	if (!active && replaying == 0 && !held.empty()) Next();
}

// ----- регистр букв текущего слова, как его видит хук -----
inline std::vector<bool> word; // true - заглавная
inline UINT lastLetter = 0;    // клавиша последней буквы слова
inline UINT firstKeys[2] = {}; // клавиши первых двух букв (i, 'i - fix_lone_i)
inline std::wstring keys;      // клавиши слова (буквы и цифры впереди) - сравнить со словами "Переключать всегда"
// Слова "Переключать всегда" клавишами (SetForced): набраны целиком - движок переключит сразу, без пробела и с любой
// буквы, а не с четвёртой (Дмитрий, 19.10.2026: "Разве не логичнее их сразу переключать, после ввода последнего
// символа?"). shortKeys - трёхбуквенные сокращения и расширения файлов из встроенного списка (SetShortKeys): с третьей
// буквы хук держит клавиши только для них. Только поток хука.
struct KeyTables {
	std::unordered_set<std::wstring> forced;
	std::unordered_set<std::wstring> shortKeys;
	std::vector<UINT> backslashKeys;
};
inline std::atomic<std::shared_ptr<const KeyTables>> g_keyTables;
inline std::shared_ptr<const KeyTables> CurrentTables() {
	return g_keyTables.load(std::memory_order_acquire);
}
inline std::unordered_set<std::wstring> forced;
inline std::unordered_set<std::wstring> shortKeys;
inline ULONGLONG letterAt = 0; // когда набрана последняя буква (FocusIn)
inline bool broken = false;    // в слове цифра, буква с AltGr, автоповтор, другая клавиша - не наш случай
inline bool freshMod = false;  // после буквы нажимали Ctrl / Alt / Win (смена окна - Alt+Tab / Пуск, не Listary)
// Где в слове обратная косая черта (-1 - нет): с неё - сокращение шаблона ("\рекв" в FluentClipper), путь, команда.
// Клавиши такого слова не держим (Дмитрий, 22.10.2026: придержанную букву FluentClipper получал повтором и шаблон не
// раскрывал); движок его не трогает (WorkerImplement::AfterBackslash). Черта - в слове, как буква: Backspace её сотрёт,
// и слово - как было ("ЧТ", "\", Backspace, "о" - ДВе ЗАглавные исправляются; ревью 25.10.2026).
inline int backslash = -1;
// Клавиши, что без Shift дают "\" во всех включённых раскладках: и VK_OEM_5, и клавиша у левого Shift на ISO-клавиатуре
// (VK_OEM_102); а "^" немецкой, "*" французской, "ґ" украинской (расширенной) на месте VK_OEM_5 - нет. Задаёт
// SetBackslash (HookerKeyboard - вместе с SetForced).
inline std::vector<UINT> backslashKeys;
// В слове есть цифры ("4звф" - 4pda, "мшвущюьз4" - video.mp4, "И2И" - B2B): проверит движок в конце (переключает такие
// только из "Переключать всегда", адресов и закрытого списка), посреди слова - нет.
inline bool hasDigits = false;
// Набрано с CapsLock (ПРОПИСНЫМИ): слово проверит автопереключение (от четырёх букв - AutoSwitch::CapsWord, посреди слова -
// с пятой: kCapsEarlyMin), а ДВе ЗАглавные и i - нет: регистр там от CapsLock, а не от Shift (форум, gutasiho, 11.10.2026:
// "ЗИМА ВОЗМЕЗДИЯ").
inline bool capsLock = false;
inline std::atomic<bool> earlyDone = false; // рабочий поток: посреди этого слова решать больше нечего
// Программный ввод (LLKHF_INJECTED): RustDesk / AnyDesk / экранная клавиатура печатают в человеческом темпе (десятки-сотни
// мс между клавишами), а автозамена (AutoHotkey #Hotstring R, PhraseExpress) выстреливает слово пачкой за миллисекунды
// (и у AHK своя метка dwExtraInfo 0xFFC3D440..0xFFC3D450). Первое пускаем в автопереключение, второе бракуем (1.6.7).
inline ULONGLONG injectedAt = 0;
inline int injectedFast = 0;
inline bool injectedBack = false;
inline bool IsAhkExtra(ULONG_PTR extra) {
	return extra >= 0xFFC3D440u && extra <= 0xFFC3D450u;
}
inline bool NoteInjectedBurst(UINT vk, ULONG_PTR extra) {
	const ULONGLONG t = now();
	const bool fast = injectedAt != 0 && t - injectedAt <= 15;
	injectedFast = fast ? injectedFast + 1 : 0;
	const bool backBurst = fast && injectedBack && vk != VK_BACK;
	injectedAt = t;
	injectedBack = (vk == VK_BACK);
	return IsAhkExtra(extra) || backBurst || injectedFast >= 2;
}
// Слово - число с клавишами . и , между цифрами ("1ю5ю3" в русской раскладке - 1.5.3; AutoSwitch::NumberFix), можно с
// буквами впереди ("м1ю5ю4" - v1.5.4, "пю1ю2" - п.1.2; какие буквы годятся - решает движок): 0 - ещё ничего, 1 - цифры,
// 2 - такая клавиша после цифр, 3 - буквы впереди (и минус), 4 - такая клавиша после них, 5 - дефис между числами, -1 -
// не число. numberSign - после неё пошли цифры.
inline int number = 0;
inline bool numberSign = false;
inline int numberLetters = 0; // букв впереди (до четырёх)
inline UINT numberLast = 0; // последняя клавиша числа: ещё нажата, когда уже нажали пробел, - не помеха (WordEnd)

inline bool IsLetterKey(UINT vk) {
	return (vk >= 'A' && vk <= 'Z') || (vk >= VK_OEM_1 && vk <= VK_OEM_3) || (vk >= VK_OEM_4 && vk <= VK_OEM_8) ||
		vk == VK_OEM_102;
}

// Клавиша, которая в одной из раскладок бывает знаком после слова: , . ; : ' " ? (б ю ж э и "/ ?" русской раскладки -
// буквы и точка там, где в английской знаки; Shift с 1 2 4 6 7 - знаки, разные в раскладках), и Shift+0 - ")" в
// обеих, как "!" (Shift+1). Знак ли это в другой раскладке на самом деле - решает движок.
inline bool SignKey(UINT vk, bool shift) {
	if (vk == VK_OEM_COMMA || vk == VK_OEM_PERIOD || vk == VK_OEM_1 || vk == VK_OEM_7 || vk == VK_OEM_2) return true;
	return shift && (vk == '1' || vk == '2' || vk == '4' || vk == '6' || vk == '7' || vk == '0');
}

inline void ResetWord() {
	word.clear();
	keys.clear();
	lastLetter = 0;
	firstKeys[0] = firstKeys[1] = 0;
	broken = false;
	freshMod = false;
	backslash = -1;
	hasDigits = false;
	capsLock = false;
	earlyDone = false;
	number = 0;
	numberSign = false;
	numberLetters = 0;
}

// Фокус перешёл (EVENT_OBJECT_FOCUS, Hooker::FocusProc): в другом поле слово начинается заново. Но не посреди набора:
// списки подсказок (адресная строка браузера, VS Code, упоминания в мессенджерах) передают фокус своей строке после
// каждой буквы - слово стиралось бы, и его конец не проверялся. Сочетание, которым перешли в другое поле (Ctrl+L,
// Ctrl+Shift+R), слово и так начинает заново (Track).
inline void FocusIn() {
	if (word.empty() || broken || now() - letterAt > 500) ResetWord();
}

// Другое окно вышло вперёд (EVENT_SYSTEM_FOREGROUND, Hooker::WinEventProc): обычно слово там с начала. Но если только
// что (<= 150 мс) нажали одну чистую букву без модификаторов и щелчка мыши, это окно быстрого поиска (Listary в
// Проводнике, GitHub #3: всплывает через 8 мс после первой клавиши и забирает её себе) - первую букву оставить.
inline void ForegroundIn() {
	if (word.size() != 1 || broken || freshMod || lastLetter == 0 || hasDigits || now() - letterAt > 150) ResetWord();
}

// Раскладка поля - английская (i - I, fix_lone_i: решает движок, а хук не держит клавиши зря в других).
inline bool EnglishLayout() {
	return PRIMARYLANGID(LOWORD((UINT_PTR)FocusLayout())) == LANG_ENGLISH;
}

// Раскладка поля - латиница (английская, немецкая...): латинские ДВе ЗАглавные в программах из "Без
// автопереключения" движок не исправляет (там это имена: ILogger, QString) - и держать незачем.
inline bool LatinLayout() {
	const UINT c = MapVirtualKeyExW('A', MAPVK_VK_TO_CHAR, FocusLayout()) & 0x7FFF;
	return c != 0 && c < 0x250;
}

// Клавиша - буква в раскладке поля (б ю ж э русской на месте , . ; '): слово продолжается, это не знак после него.
inline bool LetterHere(UINT vk) {
	const UINT c = MapVirtualKeyExW(vk, MAPVK_VK_TO_CHAR, FocusLayout()) & 0x7FFF;
	return c != 0 && IsCharAlphaW((wchar_t)c);
}

// Клавиша - дефис в раскладке поля (с Shift там "_"): у слова через дефис ДВе ЗАглавные видны уже по первой части
// (TwoCaps::Analyze: "ТЕст-" - "Тест-"), исправить можно сразу, как на знаке после слова.
inline bool HyphenKey(UINT vk, bool shift) {
	return !shift && (MapVirtualKeyExW(vk, MAPVK_VK_TO_CHAR, FocusLayout()) & 0x7FFF) == L'-';
}

// AltGr (LCtrl+RAlt) в текущей раскладке даёт небуквенный печатный знак (типографская раскладка Бирмана: « » — €):
// это граница/кавычка, а не диакритическая буква внутри слова (польская ą).
inline bool AltGrPunct(UINT vk, bool shift) {
	HKL lay = FocusLayout();
	if (!lay) return false;
	const UINT sc = MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, lay);
	BYTE state[256] = {};
	state[VK_CONTROL] = 0x80;
	state[VK_MENU] = 0x80;
	if (shift) state[VK_SHIFT] = 0x80;
	wchar_t buf[8] = {};
	const int n = ToUnicodeEx(vk, sc, state, buf, 8, 4, lay);
	return n == 1 && buf[0] >= L' ' && !IsCharAlphaW(buf[0]) && !iswdigit(buf[0]);
}

// Нажатие, которое движок получает как набор (не пробел). true - в слово добавилась буква. repeat - автоповтор
// зажатой клавиши: так слова не набирают ("ааааа", W в игре), слово - не наш случай (не считать буквы автоповтора, а
// с ними и придерживать пробел после них). altGr - сочетание с Ctrl и Alt сразу: так набирают буквы с AltGr.
// injected - нажатие от другой программы: пачку автозамены (AutoHotkey #Hotstring R, PhraseExpress) не придерживать и не
// переключать, а человеческий набор (RustDesk, AnyDesk, экранная клавиатура) - обычный набор (1.6.7).
inline bool Track(UINT vk, bool shift, bool caps, bool command, bool repeat = false, bool altGr = false,
                  bool injected = false, ULONG_PTR extra = 0) {
	if (CHotKey::IsKnownMods(vk)) {
		if (CHotKey::Normalize(vk) != VK_SHIFT) freshMod = true;
		return false; // сам Shift (Ctrl...) - не буква и не помеха
	}
	if (injected && NoteInjectedBurst(vk, extra)) {
		broken = true;
		number = -1;
		return false;
	}
	// Число с . и , (number): цифра, такая клавиша только после цифры; остальное - не число (громкость, NumLock - ничего).
	const bool media = (vk >= VK_VOLUME_MUTE && vk <= VK_MEDIA_PLAY_PAUSE) || vk == VK_NUMLOCK || vk == VK_SCROLL;
	if (!media) {
		const bool plain = !shift && !command && !caps && !repeat;
		if (plain && vk >= '0' && vk <= '9' && number != -1) {
			if (number == 2 || number == 4) numberSign = true;
			number = 1;
			numberLast = vk;
		}
		else if (plain && (vk == VK_OEM_PERIOD || vk == VK_OEM_COMMA) && (number == 1 || number == 3)) {
			number = number == 1 ? 2 : 4;
			numberLast = vk;
		}
		else if (plain && vk == VK_OEM_MINUS && (number == 1 || number == 2))
			number = 5; // дефис между числами: "1ю5ю8ю-1ю5ю9ю" (минус впереди - как буквы впереди, ниже)
		else if (!command && !caps && !repeat && vk != VK_OEM_PERIOD && vk != VK_OEM_COMMA && IsLetterKey(vk) &&
			(number == 0 || number == 3 || number == 4) && numberLetters < 4) {
			number = 3; // и после . и , среди букв: "б" в "табл" - буква, не знак
			numberLetters++;
		}
		else
			number = -1;
	}
	// Сочетание (Ctrl+V, Ctrl+Z, Ctrl+Backspace, Win+V) - граница слова: после него слово начинается заново, как после
	// стрелок (движок так и считает: AnalyzeTyped - очистка, CaretMoved). Раньше слово после сочетания не проверялось до
	// пробела вовсе (Дмитрий, 12.10.2026: вставил файл, набрал "Здуфыу" - не переключилось, и в журнале ничего). Буква с
	// AltGr (польская ą) - часть слова: такое слово не наше, как и было.
	if (command) {
		if (altGr) {
			if (AltGrPunct(vk, shift))
				ResetWord();
			else {
				word.clear();
				broken = true;
			}
		}
		else
			ResetWord();
		return false;
	}
	if (caps) capsLock = true;
	if (vk == VK_BACK) {
		// Опечатку в слове стёрли: посреди слова решать снова - "нет" движка было о слове с опечаткой ("facc" - "face").
		const bool wasDigit = !keys.empty() && keys.back() >= '0' && keys.back() <= '9';
		if (!keys.empty()) keys.pop_back();
		if (!wasDigit && !word.empty()) {
			word.pop_back();
			earlyDone = false;
		}
		hasDigits = std::ranges::any_of(keys, [](wchar_t k) { return k >= '0' && k <= '9'; });
		if (backslash >= 0 && (int)word.size() <= backslash) backslash = -1; // черту стёрли
		if (word.size() < 2) firstKeys[1] = 0;
		if (word.empty()) firstKeys[0] = 0;
		return false;
	}
	// Громкость и плеер, NumLock и ScrollLock текст не трогают - слово продолжается (как у движка: AnalyzeTyped.h).
	if ((vk >= VK_VOLUME_MUTE && vk <= VK_MEDIA_PLAY_PAUSE) || vk == VK_NUMLOCK || vk == VK_SCROLL) return false;
	if (repeat && IsLetterKey(vk)) {
		broken = true;
		return false;
	}
	// Обратная косая черта (backslashKeys): дальше - не наше слово, пока её не сотрут (backslash).
	const auto keyTables = CurrentTables();
	const auto& bsKeys = keyTables ? keyTables->backslashKeys : backslashKeys;
	if (!shift && std::ranges::find(bsKeys, vk) != bsKeys.end()) {
		if (backslash < 0) backslash = (int)word.size();
		word.push_back(false);
		keys.push_back((wchar_t)vk);
		lastLetter = vk;
		letterAt = now();
		return false;
	}
	if (IsLetterKey(vk)) {
		if (!word.empty() && HyphenKey(vk, shift)) earlyDone = false; // дефис кончил первую часть: проверить её на дефисе
		freshMod = false;
		word.push_back(shift);
		keys.push_back((wchar_t)vk);
		lastLetter = vk;
		if (word.size() <= 2) firstKeys[word.size() - 1] = vk;
		letterAt = now();
		return true;
	}
	if (vk >= '0' && vk <= '9') {
		// Цифра; с Shift - знак ( «"!), он по краям слова не мешает. Цифры без букв (word пуст) пробел не держат, а вместе
		// с буквами ("4звф" - 4pda, "мшвущюьз4" - video.mp4, "И2И" - B2B) проверяются в конце слова: обычные слова с цифрами
		// движок сам не трогает (AutoSwitch::Skip - "digits"), переключает только адрес, "Переключать всегда" и список.
		if (!shift) {
			hasDigits = true;
			keys.push_back((wchar_t)vk);
			lastLetter = vk;
			letterAt = now();
		}
		return false;
	}
	// Insert: с Shift - вставка из буфера, дальше слово заново (то самое "Здуфыу" - файл вставили Shift+Insert); один - режим
	// замены, текст не меняется.
	if (vk == VK_INSERT) {
		if (shift) ResetWord();
		return false;
	}
	if (vk == VK_RETURN || vk == VK_TAB || vk == VK_ESCAPE || (vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_DELETE) {
		ResetWord(); // новая строка, другое место
		return false;
	}
	broken = true;
	return false;
}

// Сборка таблиц клавиш для хука (вызывается на GUI-потоке при загрузке конфига или смене правил).
inline std::unordered_set<std::wstring> BuildForced(const std::vector<std::wstring>& words, const std::vector<HKL>& layouts) {
	std::unordered_set<std::wstring> out;
	for (const auto& w : words) {
		for (HKL lay : layouts) {
			std::wstring k;
			for (wchar_t c : w) {
				const SHORT s = VkKeyScanExW(c, lay);
				if (s == -1 || (HIBYTE(s) & ~1)) { // нет такой клавиши или она с Ctrl, Alt
					k.clear();
					break;
				}
				k.push_back((wchar_t)LOBYTE(s));
			}
			if (!k.empty()) out.insert(k);
		}
	}
	return out;
}

inline std::unordered_set<std::wstring> BuildShortKeys(const std::vector<std::wstring>& words, const std::vector<HKL>& layouts) {
	std::unordered_set<std::wstring> out;
	for (const auto& raw : words) {
		if (raw.size() != 2 && raw.size() != 3) continue;
		const std::wstring w = raw.size() == 2 ? raw + L'-' : raw;
		for (HKL lay : layouts) {
			std::wstring k;
			for (wchar_t c : w) {
				const SHORT s = VkKeyScanExW(c, lay);
				if (s == -1 || (HIBYTE(s) & ~1)) {
					k.clear();
					break;
				}
				k.push_back((wchar_t)LOBYTE(s));
			}
			if (!k.empty()) out.insert(k);
		}
	}
	return out;
}

inline std::vector<UINT> BuildBackslash(const std::vector<HKL>& layouts) {
	std::vector<UINT> out;
	for (UINT vk = 0x30; vk <= 0xFE && !layouts.empty(); vk++) {
		bool all = true;
		for (HKL lay : layouts) all = all && (MapVirtualKeyExW(vk, MAPVK_VK_TO_CHAR, lay) & 0x7FFF) == L'\\';
		if (all) out.push_back(vk);
	}
	return out;
}

inline void PublishKeyTables() {
	auto t = std::make_shared<KeyTables>();
	t->forced = forced;
	t->shortKeys = shortKeys;
	t->backslashKeys = backslashKeys;
	g_keyTables.store(std::move(t), std::memory_order_release);
}

// Собрать все таблицы клавиш на потоке GUI и атомарно подменить для хука.
inline void RebuildKeyTables(const std::vector<std::string>& forcedUtf8,
                             const std::unordered_set<std::wstring>& shortEn,
                             const std::unordered_set<std::wstring>& shortRu,
                             const std::vector<HKL>& layouts) {
	std::vector<std::wstring> forcedWords;
	forcedWords.reserve(forcedUtf8.size());
	for (const auto& e : forcedUtf8) forcedWords.push_back(StrUtils::Convert(e));
	std::vector<std::wstring> shorts;
	shorts.reserve(shortEn.size() + shortRu.size());
	for (const auto& w : shortEn) shorts.push_back(w);
	for (const auto& w : shortRu) shorts.push_back(w);
	auto t = std::make_shared<KeyTables>();
	t->forced = BuildForced(forcedWords, layouts);
	t->shortKeys = BuildShortKeys(shorts, layouts);
	t->backslashKeys = BuildBackslash(layouts);
	g_keyTables.store(std::move(t), std::memory_order_release);
}

// Слова "Переключать всегда" - клавишами в раскладках layouts (для тестов).
inline void SetForced(const std::vector<std::wstring>& words, const std::vector<HKL>& layouts) {
	forced = BuildForced(words, layouts);
	PublishKeyTables();
}
inline void SetShortKeys(const std::vector<std::wstring>& words, const std::vector<HKL>& layouts) {
	shortKeys = BuildShortKeys(words, layouts);
	PublishKeyTables();
}
inline void SetBackslash(const std::vector<HKL>& layouts) {
	backslashKeys = BuildBackslash(layouts);
	PublishKeyTables();
}
// Набрано слово "Переключать всегда" целиком (клавишами): спросить движок сейчас.
inline bool ForcedPoint() {
	const auto t = CurrentTables();
	const auto& set = t ? t->forced : forced;
	return !broken && backslash < 0 && !set.empty() && set.contains(keys);
}

// Буква, после которой движок может переключить посреди слова (AutoSwitch::DecideEarly, KnownShortEarly): с четвёртой по
// восьмую (AutoSwitch::kEarlyMin, kEarlyMax; ПРОПИСНЫМИ - с пятой, kCapsEarlyMin), а для трёхбуквенных сокращений и
// расширений из встроенного списка - на третьей, пока он не сказал, что в этом слове больше нечего.
inline bool EarlyPoint() {
	const auto t = CurrentTables();
	const auto& set = t ? t->shortKeys : shortKeys;
	return !broken && backslash < 0 && !hasDigits && !earlyDone &&
		((word.size() >= 4 && word.size() <= 8) || (word.size() == 3 && !set.empty() && set.contains(keys)));
}

// Первые n клавиш слова могут быть ДВумя ЗАглавными: две заглавные, потом строчная (от трёх; дальше не смотрим: знак с
// Shift после слова - "ЧТо," в русской раскладке - хук видит как заглавную, и "ЧТо," не проверялось вовсе).
inline bool TwoCapsShape(size_t n) {
	return !broken && backslash < 0 && !capsLock && n >= 3 && n <= word.size() && word[0] && word[1] && !word[2];
}

// Конец слова (пробел, Enter, Tab): каким оно было. Слово на этом кончается.
struct WordEnd {
	bool twoCaps = false; // могло подойти под ДВе ЗАглавные (две заглавные, потом строчные)
	bool letters = false; // буквы без команд, цифры - только впереди: его проверит автопереключение (и одну: список
	                      // "Переключать всегда")
	bool loneI = false;   // может быть i, i'm, i've, i'll, i'd ('i - с кавычкой): до четырёх клавиш, первая буква -
	                      // строчная i, за ней не буква (in, is, it, if - слова, их не держим)
	bool number = false;  // число с . и , на клавишах, что в этой раскладке буквы ("1ю5ю3"): движок поправит знаки
	size_t size = 0;      // букв
	UINT lastLetter = 0;  // клавиша последней
};
inline WordEnd EndWord() {
	WordEnd end;
	// От трёх букв ("ЧТо", "THe"; какие из них исправлять - решает движок: TwoCaps::Matches).
	end.twoCaps = TwoCapsShape(word.size());
	end.letters = !broken && backslash < 0 && !word.empty();
	auto alpha = [](UINT vk) { return vk >= 'A' && vk <= 'Z'; };
	end.loneI = end.letters && !hasDigits && !capsLock && word.size() <= 4 &&
		((firstKeys[0] == 'I' && !word[0] && !alpha(firstKeys[1])) ||
		 (firstKeys[0] == VK_OEM_7 && firstKeys[1] == 'I' && word.size() >= 2 && !word[1]));
	end.size = keys.size();
	end.lastLetter = lastLetter;
	end.number = numberSign && number > 0 && LetterHere(VK_OEM_PERIOD) && LetterHere(VK_OEM_COMMA);
	if (end.number) end.lastLetter = numberLast;
	ResetWord();
	return end;
}

}
