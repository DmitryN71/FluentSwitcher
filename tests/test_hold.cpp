// Checks the key hold (src\KeyHold.h) without a keyboard: SendInput, the hook window's messages and the clock are
// fakes, nothing reaches Windows. The fake SendInput runs the sent keys through the hook inside itself, as Windows
// does when the hook thread calls it: 1.5.0-test4 counted them after the call, the count never came to zero, and
// after the first automatic switch the keyboard let one key through every 3 seconds.
// Built and run by tools\test_hold.cmd against the engine's own headers and object files.
#include "precompl.h"
#include "KeyHold.h"
#include <cstdio>

namespace {
int failed = 0;

namespace fake {
bool nested = true;      // the hook runs inside SendInput (Windows), or later, from the message loop
bool swallow = false;    // another program's hook eats what we send
bool fail = false;       // SendInput sends nothing
UINT limit = 0;          // SendInput sends only this many (0 - all)
WORD interleave = 0;     // a real key that comes in while SendInput runs (after the first sent key)
ULONGLONG slow = 0;      // ... and the clock goes on this much before it (another program's slow hook)
size_t replayingThen = 0; // KeyHold::replaying after that key
WORD remapFrom = 0, remapTo = 0; // another program's hook eats this key of ours and sends its own instead
ULONGLONG clock = 1000000;
std::deque<MSG> posted;
std::deque<INPUT> later; // sent, comes through the hook later (nested = false)
std::vector<ULONG_PTR> marks; // the marks (dwExtraInfo) of what was sent
}

std::string typed;        // what the program got
bool wordLetters = false; // the hook's word: letters since the last Space / Enter
int wordKeys = 0;         // ... how many (the hook checks a word at a sign key from two: "мю" - "v.")
bool signHolds = false;   // the hook also holds at the dot key after a word of two keys or more (HookerKeyboard.cpp)
std::vector<unsigned> asks; // holds the engine was asked about and has not answered
int holds = 0;

bool Hook(WORD vk, bool up, bool replayed, bool injected = false, WORD scan = 0, ULONG_PTR extra = 0);
void Replay(const INPUT& in) {
	const bool unicode = in.ki.dwFlags & KEYEVENTF_UNICODE;
	Hook(unicode ? VK_PACKET : in.ki.wVk, in.ki.dwFlags & KEYEVENTF_KEYUP, true, true, in.ki.wScan, in.ki.dwExtraInfo);
}

UINT WINAPI Send(UINT n, LPINPUT in, int) {
	if (fake::fail) return 0;
	if (fake::limit && n > fake::limit) n = fake::limit;
	for (UINT i = 0; i < n; i++) {
		fake::marks.push_back(in[i].ki.dwExtraInfo); // ours (c_Replayed) or another program's own
		if (fake::swallow) continue;
		if (fake::remapFrom && in[i].ki.wVk == fake::remapFrom)
			Hook(fake::remapTo, in[i].ki.dwFlags & KEYEVENTF_KEYUP, false, true);
		else if (fake::nested)
			Replay(in[i]);
		else
			fake::later.push_back(in[i]);
		if (i == 0 && fake::interleave) {
			const WORD vk = fake::interleave;
			fake::interleave = 0;
			fake::clock += fake::slow;
			Hook(vk, false, false);
			Hook(vk, true, false);
			fake::replayingThen = KeyHold::replaying;
		}
	}
	return n;
}
BOOL WINAPI Post(HWND h, UINT m, WPARAM w, LPARAM l) {
	fake::posted.push_back(MSG{ h, m, w, l });
	return TRUE;
}
ULONGLONG WINAPI Now() { return fake::clock; }

// The hook's part about holding (HookerKeyboard.cpp, the hook thread). true - the key is held.
bool Hook(WORD vk, bool up, bool replayed, bool injected, WORD scan, ULONG_PTR extra) {
	bool held = false;
	const KBDLLHOOKSTRUCT k{ .vkCode = vk, .scanCode = scan,
		.flags = (up ? (DWORD)LLKHF_UP : 0u) | (injected ? (DWORD)LLKHF_INJECTED : 0u), .dwExtraInfo = extra };
	// As the hook does (HookerKeyboard.cpp): ours by our mark, another program's key sent again - by the order.
	(void)replayed;
	[&] {
		if (extra == KeyHold::c_Replayed || KeyHold::ForeignReplay(k))
			KeyHold::OnReplayed();
		else if (KeyHold::Busy() && !KeyHold::InPlace(k)) {
			KeyHold::Hold(k);
			held = true;
			return;
		}
		if (up) return;
		if (vk == VK_SPACE || vk == VK_RETURN) {
			const bool check = KeyHold::CanStart() && wordLetters;
			wordLetters = false;
			wordKeys = 0;
			if (check && vk == VK_RETURN) { // Enter waits for the word check itself
				asks.push_back(KeyHold::Start());
				holds++;
				KBDLLHOOKSTRUCT k{ .vkCode = vk };
				KeyHold::Hold(k, true);
				held = true;
				return;
			}
			if (check) {
				asks.push_back(KeyHold::Start());
				holds++;
			}
		}
		else {
			wordLetters = true;
			wordKeys++;
			if (signHolds && vk == VK_OEM_PERIOD && wordKeys >= 2 && KeyHold::CanStart()) {
				asks.push_back(KeyHold::Start());
				holds++;
			}
		}
	}();
	KeyHold::AfterKey();
	if (!held && !up)
		typed += vk == VK_SPACE ? ' ' : vk == VK_RETURN ? '\n' : vk == VK_PACKET ? (char)scan : vk == VK_OEM_PERIOD ? '.' :
			(char)std::tolower(vk);
	return held;
}

// The hook thread's message loop (HookerThread.h): keys coming through the hook first, then posted messages.
void Pump() {
	for (int guard = 0; guard < 100000; guard++) {
		if (!fake::later.empty()) {
			const INPUT in = fake::later.front();
			fake::later.pop_front();
			Replay(in);
			continue;
		}
		if (fake::posted.empty()) return;
		const MSG m = fake::posted.front();
		fake::posted.pop_front();
		if (m.message == KeyHold::WM_Release)
			KeyHold::OnRelease((unsigned)m.wParam, m.lParam == 1);
		else if (m.message == KeyHold::WM_Next)
			KeyHold::OnNext();
	}
	std::printf("FAIL the message loop never settles\n");
	failed++;
}

void Press(WORD vk) {
	Hook(vk, false, false);
	Pump();
	Hook(vk, true, false);
	Pump();
}
void Type(const char* s) {
	for (; *s; s++) Press(*s == ' ' ? VK_SPACE : *s == '\n' ? VK_RETURN : (WORD)std::toupper(*s));
}
// The engine answers the oldest question (WorkerImplement.cpp: RequestRelease on every key message with a hold).
void AnswerOne() {
	if (asks.empty()) return;
	KeyHold::RequestRelease(asks.front());
	asks.erase(asks.begin());
	Pump();
}
void AnswerAll() {
	for (int guard = 0; !asks.empty() && guard < 100; guard++) AnswerOne();
}
void Later(ULONGLONG ms) {
	fake::clock += ms;
	KeyHold::Tick(); // the hook window's timer
	Pump();
}

void Reset() {
	KeyHold::active = false;
	KeyHold::held.clear();
	KeyHold::replaying = 0;
	KeyHold::batchEnded = false;
	KeyHold::flushing = false;
	KeyHold::sending = false;
	KeyHold::syncSendInput = true;
	KeyHold::sendFailed = false;
	KeyHold::sendFailCount = 0;
	KeyHold::failures = 0;
	KeyHold::pauseMs = 15 * 1000;
	KeyHold::pausedUntil = 0;
	KeyHold::timedOut = false;
	KeyHold::current = 0;
	fake::nested = true;
	fake::swallow = false;
	fake::fail = false;
	fake::limit = 0;
	fake::interleave = 0;
	fake::slow = 0;
	fake::remapFrom = fake::remapTo = 0;
	fake::clock += 10 * 60 * 1000;
	fake::posted.clear();
	fake::later.clear();
	fake::marks.clear();
	KeyHold::ReplaysGone();
	typed.clear();
	wordLetters = false;
	asks.clear();
	holds = 0;
}

std::string Show(const std::string& s) {
	std::string r;
	for (char c : s) r += c == '\n' ? std::string("\\n") : std::string(1, c);
	return r;
}

void Check(const char* name, bool ok, const std::string& note = {}) {
	if (!ok) failed++;
	std::printf("%s %s%s%s\n", ok ? "ok  " : "FAIL", name, note.empty() ? "" : ": ", note.c_str());
}

void Idle(const char* name) {
	Check(name, !KeyHold::Busy() && fake::posted.empty(),
		std::format("busy {}, held {}, coming back {}, active {}", KeyHold::Busy(), KeyHold::held.size(),
			KeyHold::replaying, KeyHold::active));
}

void TypingDuringCheck(bool nested) {
	Reset();
	fake::nested = nested;
	KeyHold::syncSendInput = nested;
	Type("ghbdtn ");
	Type("rfr");
	Check("  keys typed during the check wait", typed == "ghbdtn " && KeyHold::held.size() == 7, Show(typed));
	AnswerAll();
	Check("  they come out after it, in order", typed == "ghbdtn rfr", Show(typed));
	Idle("  nothing is held after that");
	Type("x");
	Check("  the next key goes straight through", typed == "ghbdtn rfrx" && !KeyHold::Busy(), Show(typed));
	Type(" ntrcn ");
	AnswerAll();
	Check("  and the next words are checked as usual", typed == "ghbdtn rfrx ntrcn " && holds == 3, std::format("{} holds", holds));
	Idle("  and nothing stays held");
}
}

int main() {
	KeyHold::sendInput = Send;
	KeyHold::postMessage = Post;
	KeyHold::now = Now;
	KeyHold::window = (HWND)(ULONG_PTR)0x1234; // not a window: SetTimer fails, the test calls Tick itself

	std::printf("Typing on during the check, the hook runs inside SendInput (as in Windows; broke 1.5.0-test4):\n");
	TypingDuringCheck(true);
	std::printf("The same, the hook runs after SendInput:\n");
	TypingDuringCheck(false);

	std::printf("A space typed during the check: the next word is checked in its turn:\n");
	Reset();
	Type("ab ");
	Type("cd ef");
	AnswerOne();
	Check("  the first portion goes up to the space, its word is checked", typed == "ab cd " && holds == 2 && asks.size() == 1,
		Show(typed));
	AnswerAll();
	Check("  then the rest", typed == "ab cd ef", Show(typed));
	Idle("  nothing is held after that");

	std::printf("Enter after a word waits for the check, keys typed after it go after it:\n");
	Reset();
	Type("ab\n");
	Type("cd");
	Check("  Enter waits", typed == "ab", Show(typed));
	AnswerAll();
	Check("  Enter, then the letters", typed == "ab\ncd", Show(typed));
	Idle("  nothing is held after that");

	std::printf("A real key comes in while the held keys are being sent:\n");
	Reset();
	Type("ab ");
	Type("cd");
	fake::interleave = 'X';
	AnswerAll();
	Check("  it goes after them", typed == "ab cdx", Show(typed));
	Idle("  nothing is held after that");

	std::printf("The engine never answers:\n");
	Reset();
	Type("ab ");
	Type("cd");
	Later(1000);
	Check("  keys wait up to 3 s", typed == "ab ", Show(typed));
	Later(2100);
	Check("  then all go out at once, without waiting for a key", typed == "ab cd", Show(typed));
	Idle("  nothing is held after that");
	AnswerAll();
	Check("  a late answer changes nothing", typed == "ab cd" && !KeyHold::Busy(), Show(typed));

	std::printf("What we send never comes back (another program's hook eats it):\n");
	Reset();
	fake::swallow = true;
	Type("ab ");
	Type("cd");
	AnswerAll();
	Check("  swallowed keys are cleared immediately after SendInput", !KeyHold::Busy() && KeyHold::replaying == 0,
		std::format("busy {} replaying {}", KeyHold::Busy(), KeyHold::replaying));
	fake::swallow = false;
	Type("e");
	Check("  next key goes straight through without waiting 1 s", typed == "ab e", Show(typed));
	Idle("  nothing is held after that");

	std::printf("Single key (sent == 1) swallowed by another program's hook:\n");
	Reset();
	fake::swallow = true;
	Type("ab ");
	Hook('X', false, false); // hold exactly 1 key event (plus space-up -> test single-event batch via Enter)
	KeyHold::held.clear();
	KBDLLHOOKSTRUCT oneKey{ .vkCode = 'X' };
	KeyHold::Hold(oneKey); // held.size() == 1
	AnswerAll();
	Check("  sent == 1 swallowed does not hang replaying", KeyHold::replaying == 0 && !KeyHold::Busy(),
		std::format("replaying {} busy {}", KeyHold::replaying, KeyHold::Busy()));
	fake::swallow = false;
	Idle("  nothing is held after that");

	std::printf("SendInput fails 5 times in a row -> AbortAll:\n");
	Reset();
	fake::fail = true;
	Type("ab ");
	Type("cd");
	AnswerAll(); // fail 1
	for (int i = 0; i < 4; i++) Later(600); // fails 2..5
	Check("  after 5 failed retries queue is aborted", !KeyHold::Busy() && KeyHold::held.empty() && KeyHold::sendFailCount == 0,
		std::format("busy {} held {}", KeyHold::Busy(), KeyHold::held.size()));
	fake::fail = false;
	Idle("  nothing is held after that");

	std::printf("AbortAll on UAC / session lock clears everything:\n");
	Reset();
	Type("ab ");
	Type("cd");
	Check("  something is held before AbortAll", KeyHold::Busy() && !KeyHold::held.empty());
	KeyHold::AbortAll();
	Check("  nothing stays held after AbortAll", !KeyHold::Busy() && KeyHold::held.empty() && KeyHold::current == 0);
	Type("ef");
	Check("  typing after AbortAll goes straight through", typed == "ab ef", Show(typed));

	std::printf("SendInput sends nothing (a secure desktop: UAC, lock):\n");
	Reset();
	fake::fail = true;
	Type("ab ");
	Type("cd");
	AnswerAll();
	Later(600);
	Check("  the keys wait, nothing is lost", typed == "ab " && KeyHold::held.size() == 5, Show(typed));
	fake::fail = false;
	Later(600);
	Check("  they go out when it sends again, by the timer", typed == "ab cd", Show(typed));
	Idle("  nothing is held after that");

	std::printf("SendInput sends only a part:\n");
	Reset();
	Type("ab ");
	Type("cd");
	fake::limit = 2;
	AnswerAll();
	Check("  the rest waits", typed == "ab c" && KeyHold::held.size() == 3, Show(typed));
	fake::limit = 0;
	Later(600);
	Check("  and goes out by the timer, key-ups too", typed == "ab cd", Show(typed));
	Idle("  nothing is held after that");

	std::printf("Another program's hook puts its key in place of ours (AutoHotkey q::z):\n");
	Reset();
	Type("ab ");
	Type("cqd");
	fake::remapFrom = 'Q';
	fake::remapTo = 'Z';
	AnswerAll();
	Check("  its key goes in place of ours, without waiting", typed == "ab czd", Show(typed));
	Idle("  nothing is held after that");
	Type("e");
	Check("  the next key goes straight through", typed == "ab czde", Show(typed));

	std::printf("Another program's slow hook, a real key comes in during our sending:\n");
	Reset();
	Type("ab ");
	Type("cdef");
	fake::interleave = 'X';
	fake::slow = 1500;
	AnswerAll();
	Check("  our keys still being sent are still waited for", fake::replayingThen == 8, std::format("{}", fake::replayingThen));
	Check("  the real key goes after them", typed == "ab cdefx", Show(typed));
	Idle("  nothing is held after that");

	std::printf("A Unicode character from another program (KeePass) typed during the check:\n");
	Reset();
	Type("ab ");
	Hook(VK_PACKET, false, false, true, '#');
	Pump();
	Hook(VK_PACKET, true, false, true, '#');
	Pump();
	AnswerAll();
	Check("  comes out as the same character", typed == "ab #", Show(typed));
	Idle("  nothing is held after that");

	// AutoHotkey (Claude Enter Swap: Ctrl+Enter - Enter) knows its own keys by its mark (dwExtraInfo). Sent again with
	// ours, its Enter looked typed by a person, its "Enter - Shift+Enter" fired, and a message went on the third
	// Ctrl+Enter (Dmitry, 09.10.2026). Now a program's key goes out again with its own mark and is known as ours by
	// the order.
	std::printf("An AutoHotkey Enter typed during the check:\n");
	for (const bool nested : { true, false }) {
		Reset();
		fake::nested = nested;
		KeyHold::syncSendInput = nested;
		const ULONG_PTR ahk = 0xFFC3D44F;
		Type("ab ");
		Hook(VK_RETURN, false, false, true, 0, ahk);
		Pump();
		Hook(VK_RETURN, true, false, true, 0, ahk);
		Pump();
		fake::marks.clear();
		AnswerAll();
		Check(nested ? "  goes out with its own mark" : "  goes out with its own mark (back later)",
			std::count(fake::marks.begin(), fake::marks.end(), ahk) == 2 && std::count(fake::marks.begin(), fake::marks.end(), KeyHold::c_Replayed) + 2 == (std::ptrdiff_t)fake::marks.size(),
			std::format("{} keys, the space up - ours", fake::marks.size()));
		Check("  comes back as ours: typed once, nothing held or waited for",
			typed == "ab \n" && KeyHold::foreignOut.empty(), Show(typed));
		Idle("  nothing is held after that");
	}

	std::printf("Three failures in a row: short pause 15 s -> 60 s backoff, reset on success:\n");
	Reset();
	for (int i = 0; i < 3; i++) {
		Type("ab ");
		Later(3100);
		asks.clear();
	}
	Type("cd ");
	Check("  a word end holds nothing during 15 s pause", holds == 3 && !KeyHold::Busy(), std::format("{} holds", holds));
	fake::clock += 15 * 1000;
	Type("ef ");
	Check("  after 15 s it holds again", holds == 4, std::format("{} holds", holds));
	AnswerAll();
	Idle("  nothing is held after that");
	// Next 3 failures -> pause doubles/quadruples up to 60 s (already reset to 15 s above because ef succeeded;
	// test repeated failure without success).
	for (int i = 0; i < 3; i++) {
		Type("ab ");
		Later(3100);
		asks.clear();
	}
	fake::clock += 15 * 1000;
	for (int i = 0; i < 3; i++) {
		Type("ab ");
		Later(3100);
		asks.clear();
	}
	fake::clock += 20 * 1000;
	const int holdsBefore = holds;
	Type("gh ");
	Check("  second consecutive pause lasts 60 s (still paused at 20 s)", holds == holdsBefore, std::format("{} holds", holds));
	fake::clock += 40 * 1000;
	Type("ij ");
	Check("  after 60 s it holds again", holds == holdsBefore + 1, std::format("{} holds", holds));
	AnswerAll();
	Idle("  nothing is held after that");

	std::printf("Two failures, then a success: the count starts again:\n");
	Reset();
	for (int i = 0; i < 2; i++) {
		Type("ab ");
		Later(3100);
		asks.clear();
	}
	Type("cd ");
	Type("x");
	AnswerAll();
	for (int i = 0; i < 2; i++) {
		Type("ab ");
		Later(3100);
		asks.clear();
	}
	Type("ef ");
	Check("  still holding", holds == 6, std::format("{} holds", holds));
	AnswerAll();
	Idle("  nothing is held after that");

	// "так мю1ю2ю3" typed fast (Dmitry, 1.5.5-test1: "так v..2.3" - the 1 was lost): the dot key after "мю" starts a hold
	// of its own (the check at a sign), maybe while the keys are coming back from the hold after "так".
	for (bool nested : { true, false }) {
		std::printf("A number typed fast, holds at the dot key (the hook runs %s):\n", nested ? "inside SendInput" : "after it");
		auto number = [] {
			for (WORD vk : { (WORD)'V', (WORD)VK_OEM_PERIOD, (WORD)'1', (WORD)VK_OEM_PERIOD, (WORD)'2', (WORD)VK_OEM_PERIOD,
				(WORD)'3', (WORD)VK_SPACE })
				Press(vk);
		};
		Reset();
		fake::nested = nested;
		KeyHold::syncSendInput = nested;
		signHolds = true;
		wordKeys = 0;
		number();
		AnswerAll();
		Check("  typed with no check pending: all keys, in order", typed == "v.1.2.3 ", Show(typed));
		Idle("  nothing is held after that");
		Reset();
		fake::nested = nested;
		KeyHold::syncSendInput = nested;
		signHolds = true;
		wordKeys = 0;
		Type("nfr ");
		number();
		Check("  typed during the check of the word before: held", typed == "nfr ", Show(typed));
		for (int guard = 0; !asks.empty() && guard < 20; guard++) AnswerOne();
		Check("  then all keys, in order", typed == "nfr v.1.2.3 ", Show(typed));
		Idle("  nothing is held after that");
		Reset();
		fake::nested = nested;
		KeyHold::syncSendInput = nested;
		signHolds = true;
		wordKeys = 0;
		Press('V');
		Press(VK_OEM_PERIOD);
		Press('1'); // during the check at the dot
		Check("  the 1 right after the dot waits", typed == "v.", Show(typed));
		AnswerAll();
		Check("  and comes after it", typed == "v.1", Show(typed));
		Idle("  nothing is held after that");
		signHolds = false;
	}

	// The hook's word (KeyHold::Track, EndWord): the review of 06.10.2026 - a held key's auto-repeat (W in a game) must
	// not make a word, and the end of a word tells its last letter's key (fast typing: it is still down at the space).
	std::printf("The hook's word:\n");
	KeyHold::ResetWord();
	for (WORD vk : { 'G', 'H', 'B' }) KeyHold::Track(vk, false, false, false);
	auto end = KeyHold::EndWord();
	Check("  three letters: a word, its last key B", end.letters && end.size == 3 && end.lastLetter == 'B',
		std::format("letters {} size {} last {}", end.letters, end.size, end.lastLetter));
	KeyHold::Track('W', false, false, false);
	KeyHold::Track('W', false, false, false, true); // auto-repeat
	KeyHold::Track('W', false, false, false, true);
	end = KeyHold::EndWord();
	Check("  W held down (auto-repeat): not a word", !end.letters, std::format("letters {} size {}", end.letters, end.size));
	KeyHold::Track(VK_BACK, false, false, false, true); // a held Backspace still erases
	KeyHold::Track('A', false, false, false);
	KeyHold::Track('B', false, false, false);
	KeyHold::Track(VK_BACK, false, false, false, true);
	end = KeyHold::EndWord();
	Check("  a held Backspace erases letters, the word stays a word", end.letters && end.size == 1,
		std::format("letters {} size {}", end.letters, end.size));
	// TWo CApitals (08.10.2026): "ЧТо," - the Russian comma is Shift with the key "/ ?", the hook sees it as a capital; the
	// word still may be TWo CApitals. And the shape before a sign key, without it.
	for (auto [vk, shift] : { std::pair<WORD, bool>{ 'X', true }, { 'N', true }, { 'J', false }, { VK_OEM_2, true } })
		KeyHold::Track(vk, shift, false, false);
	Check("  ЧТо, (the comma with Shift) - may be TWo CApitals", KeyHold::TwoCapsShape(KeyHold::word.size() - 1) &&
		KeyHold::EndWord().twoCaps);
	for (auto [vk, shift] : { std::pair<WORD, bool>{ 'O', true }, { 'L', true }, { 'D', false }, { VK_OEM_PERIOD, false } })
		KeyHold::Track(vk, shift, false, false);
	Check("  OLd. - TWo CApitals before the dot", KeyHold::TwoCapsShape(KeyHold::word.size() - 1));
	KeyHold::ResetWord();
	for (auto [vk, shift] : { std::pair<WORD, bool>{ 'O', true }, { 'L', false }, { 'D', false } })
		KeyHold::Track(vk, shift, false, false);
	Check("  Old - not", !KeyHold::TwoCapsShape(KeyHold::word.size()));
	KeyHold::ResetWord();
	// Volume and player keys leave the word as it is (08.10.2026); i, i'm begin with I (fix_lone_i).
	KeyHold::Track('G', false, false, false);
	KeyHold::Track(VK_VOLUME_DOWN, false, false, false);
	KeyHold::Track('H', false, false, false);
	end = KeyHold::EndWord();
	Check("  gh with Volume down between: a word of 2", end.letters && end.size == 2, std::format("size {}", end.size));
	for (WORD vk : std::initializer_list<WORD>{ 'I', VK_OEM_7, 'M' }) KeyHold::Track(vk, false, false, false);
	Check("  i'm - may be i alone", KeyHold::EndWord().loneI);
	for (WORD vk : { 'I', 'N' }) KeyHold::Track(vk, false, false, false);
	Check("  in - not held (rc6): a letter after i, a word", !KeyHold::EndWord().loneI);
	for (WORD vk : { 'D', 'A' }) KeyHold::Track(vk, false, false, false);
	Check("  da - not i", !KeyHold::EndWord().loneI);
	KeyHold::Track('I', false, false, false);
	Check("  i - may be i alone", KeyHold::EndWord().loneI);
	KeyHold::Track('I', true, false, false);
	Check("  I (already a capital) - not held", !KeyHold::EndWord().loneI);
	for (WORD vk : std::initializer_list<WORD>{ VK_OEM_7, 'I' }) KeyHold::Track(vk, false, false, false);
	Check("  'i - may be i alone", KeyHold::EndWord().loneI);
	// Digits with letters (1.5.15, 1.6.0; Dmitry: "4звф" - 4pda, "мшвущюьз4" - video.mp4, "ЬЗ3" - MP3, "И2И" - B2B):
	// a word for the engine at its end (AutoSwitch::Skip skips ordinary codes/passwords, Address/KnownShort/Forced catch
	// known ones), never in the middle; digits alone - not a word.
	for (WORD vk : { '4', 'P', 'D', 'A', 'S' }) KeyHold::Track(vk, false, false, false);
	Check("  4pdas (digits in front): not checked in the middle", !KeyHold::EarlyPoint());
	Check("  4pdas: a word at its end", KeyHold::EndWord().letters);
	for (WORD vk : { 'M', 'P', '3', 'A' }) KeyHold::Track(vk, false, false, false);
	Check("  mp3a (a digit after letters): not checked in the middle", !KeyHold::EarlyPoint());
	Check("  mp3a (a digit after letters): checked at its end", KeyHold::EndWord().letters);
	for (WORD vk : { '2', '0', '2', '4' }) KeyHold::Track(vk, false, false, false);
	Check("  2024: not a word", !KeyHold::EndWord().letters);
	for (WORD vk : { 'P', 'D', 'A', 'S' }) KeyHold::Track(vk, false, false, false);
	Check("  pdas after them: checked in the middle as before", KeyHold::EarlyPoint());
	KeyHold::ResetWord();
	// After a backslash (1.5.16; Dmitry, 22.10.2026: "\htrd", an abbreviation of FluentClipper, became "\рекв" at its last
	// letter): an abbreviation, a path, a command - no key of it is held, in the middle or at its end.
	// The keys of "\\" in the US and Russian layouts: VK_OEM_5, and VK_OEM_102 (the ISO key next to the left Shift).
	KeyHold::SetBackslash({ (HKL)(UINT_PTR)0x04090409, (HKL)(UINT_PTR)0x04190419 });
	Check("  \\ keys: VK_OEM_5 and VK_OEM_102", std::ranges::find(KeyHold::backslashKeys, (UINT)VK_OEM_5) != KeyHold::backslashKeys.end() &&
		std::ranges::find(KeyHold::backslashKeys, (UINT)VK_OEM_102) != KeyHold::backslashKeys.end(), std::format("{} keys", KeyHold::backslashKeys.size()));
	for (WORD vk : std::initializer_list<WORD>{ VK_OEM_5, 'H', 'T', 'R', 'D' }) KeyHold::Track(vk, false, false, false);
	Check("  \\htrd: not checked in the middle", !KeyHold::EarlyPoint());
	Check("  \\htrd: not a word at its end", !KeyHold::EndWord().letters);
	for (WORD vk : std::initializer_list<WORD>{ VK_OEM_102, 'H', 'T', 'R', 'D' }) KeyHold::Track(vk, false, false, false);
	Check("  \\htrd with the ISO key: not checked in the middle", !KeyHold::EarlyPoint());
	Check("  \\htrd with the ISO key: not a word at its end", !KeyHold::EndWord().letters);
	// A stray "\\" erased (the review, 25.10.2026): the word is as it was - "ЧТ", "\\", Backspace, "о" is TWo CApitals.
	KeyHold::Track('X', true, false, false);
	KeyHold::Track('N', true, false, false);
	KeyHold::Track(VK_OEM_5, false, false, false);
	KeyHold::Track(VK_BACK, false, false, false);
	KeyHold::Track('J', false, false, false);
	Check("  ЧТ, \\, Backspace, о: TWo CApitals at its end", KeyHold::EndWord().twoCaps);
	for (WORD vk : { 'H', 'T', 'R', 'D' }) KeyHold::Track(vk, false, false, false);
	Check("  htrd after a space: checked in the middle as before", KeyHold::EarlyPoint());
	KeyHold::ResetWord();
	KeyHold::Track(VK_OEM_5, true, false, false); // Shift: | or /
	for (WORD vk : { 'H', 'T', 'R', 'D' }) KeyHold::Track(vk, false, false, false);
	Check("  |htrd (with Shift): as before", KeyHold::EarlyPoint());
	KeyHold::ResetWord();
	// Words of "Переключать всегда" typed whole (1.5.15; Dmitry, 19.10.2026: "why do they wait for a space?"): the engine is
	// asked at once, whatever their length, by their keys in the layout they are typed in.
	KeyHold::SetForced({ L"vpn", L"4pda", L"грок" }, { (HKL)(UINT_PTR)0x04090409, (HKL)(UINT_PTR)0x04190419 });
	for (WORD vk : { 'V', 'P' }) KeyHold::Track(vk, false, false, false);
	Check("  vp: not yet", !KeyHold::ForcedPoint());
	KeyHold::Track('N', true, false, false);
	Check("  vpN (мзТ): a whole word of Always switch", KeyHold::ForcedPoint());
	KeyHold::Track('S', false, false, false);
	Check("  vpns: not", !KeyHold::ForcedPoint());
	KeyHold::ResetWord();
	for (WORD vk : { '4', 'P', 'D', 'A' }) KeyHold::Track(vk, false, false, false);
	Check("  4pda (4звф): too", KeyHold::ForcedPoint());
	KeyHold::ResetWord();
	for (WORD vk : { 'U', 'H', 'J', 'R' }) KeyHold::Track(vk, false, false, false);
	Check("  uhjr (грок by the Russian keys): too", KeyHold::ForcedPoint());
	KeyHold::ResetWord();
	for (WORD vk : std::initializer_list<WORD>{ 'V', 'P', VK_BACK, 'P', 'N' }) KeyHold::Track(vk, false, false, false);
	Check("  vp, Backspace, pn: vpn", KeyHold::ForcedPoint());
	KeyHold::SetForced({}, {});
	Check("  an empty list: never", !KeyHold::ForcedPoint());
	KeyHold::ResetWord();
	// Three-letter abbreviations and file extensions of the built-in list (1.5.21-beta2; Dmitry, 31.10.2026: "иьз" - bmp),
	// plus two-letter ones with a hyphen and Russian ones with punctuation keys (audit 10.11.2026: "ШЗ-" - IP-, "C<G" - СБП):
	// checked at the third key, other three-letter prefixes - not; a hyphen resets earlyDone for the part before it.
	KeyHold::SetShortKeys({ L"bmp", L"webp", L"ip", L"сбп" }, { (HKL)(UINT_PTR)0x04090409, (HKL)(UINT_PTR)0x04190419 });
	for (WORD vk : { 'B', 'M', 'P' }) KeyHold::Track(vk, false, false, false);
	Check("  bmp (иьз): checked at the third letter", KeyHold::EarlyPoint());
	KeyHold::ResetWord();
	for (WORD vk : std::initializer_list<WORD>{ 'I', 'P', VK_OEM_MINUS }) KeyHold::Track(vk, false, false, false);
	Check("  ip- (ШЗ-): two-letter abbreviation + hyphen checked at the third key", KeyHold::EarlyPoint());
	KeyHold::ResetWord();
	for (WORD vk : std::initializer_list<WORD>{ 'C', VK_OEM_COMMA, 'G' }) KeyHold::Track(vk, true, false, false);
	Check("  C<G (СБП): Russian abbreviation with punctuation key checked at the third key", KeyHold::EarlyPoint());
	KeyHold::ResetWord();
	for (WORD vk : { 'G', 'I', 'T', 'H', 'U', 'B' }) KeyHold::Track(vk, false, false, false);
	KeyHold::earlyDone = true;
	KeyHold::Track(VK_OEM_MINUS, false, false, false);
	Check("  a hyphen after a word resets earlyDone to check the part before it", KeyHold::EarlyPoint());
	KeyHold::ResetWord();
	for (WORD vk : { 'G', 'H', 'B' }) KeyHold::Track(vk, false, false, false);
	Check("  ghb: not checked at the third letter", !KeyHold::EarlyPoint());
	KeyHold::SetShortKeys({}, {});
	KeyHold::ResetWord();
	// NumLock and ScrollLock leave the word as it is, as in the engine (AnalyzeTyped: no clear).
	KeyHold::Track('G', false, false, false);
	KeyHold::Track(VK_NUMLOCK, false, false, false);
	KeyHold::Track('H', false, false, false);
	KeyHold::Track(VK_SCROLL, false, false, false);
	end = KeyHold::EndWord();
	Check("  gh with NumLock and ScrollLock: a word of 2", end.letters && end.size == 2, std::format("size {}", end.size));
	// A typo erased in the word (1.5.9; Dmitry, 13.10.2026: "афсс", Backspace, "удшаею" - "facelift." never switched): the
	// engine's "not in this word" was about "facc", the middle of the word is checked again.
	for (WORD vk : { 'F', 'A', 'C', 'C' }) KeyHold::Track(vk, false, false, false);
	KeyHold::earlyDone = true; // the engine: "facc" - nothing in this word
	Check("  facc, the engine said no: no more checks in the middle", !KeyHold::EarlyPoint());
	KeyHold::Track(VK_BACK, false, false, false);
	KeyHold::Track('E', false, false, false);
	Check("  Backspace, face: checked in the middle again", KeyHold::EarlyPoint() && KeyHold::word.size() == 4,
		std::format("size {}", KeyHold::word.size()));
	KeyHold::ResetWord();
	// CapsLock (1.5.6; forum, gutasiho: "ЗИМА ВОЗМЕЗДИЯ"): the word is a word for the automatic switch, not for TWo CApitals
	// or i; in the middle of it too (1.5.11; Maz: "PFVJHJPRF" in a search field - the engine decides from the fifth letter).
	for (WORD vk : { 'D', 'J', 'P', 'V', 'T' }) KeyHold::Track(vk, false, true, false);
	Check("  DJPVT with CapsLock: checked in the middle of the word", KeyHold::EarlyPoint());
	KeyHold::earlyDone = true; // the engine: nothing in this word
	KeyHold::Track(VK_BACK, false, false, false);
	Check("  ... and after a Backspace in it again", KeyHold::EarlyPoint());
	KeyHold::Track('T', false, true, false);
	end = KeyHold::EndWord();
	Check("  DJPVT with CapsLock: a word, not TWo CApitals", end.letters && !end.twoCaps && end.size == 5,
		std::format("letters {} twoCaps {} size {}", end.letters, end.twoCaps, end.size));
	KeyHold::Track('I', false, true, false);
	Check("  I with CapsLock - not held as i", !KeyHold::EndWord().loneI);
	for (WORD vk : { 'G', 'H', 'B', 'D' }) KeyHold::Track(vk, false, false, false);
	Check("  ghbd without CapsLock after it: checked in the middle again", KeyHold::EarlyPoint());
	KeyHold::ResetWord();
	// A combination or Shift+Insert (a paste) - the word after it is a new word, checked as usual (1.5.7; Dmitry 12.10.2026: a
	// file pasted with Shift+Insert, then "Здуфыу" was not checked at all). A letter typed with AltGr (Ctrl and Alt) still
	// spoils its word.
	auto after = [](auto&& before) {
		KeyHold::ResetWord();
		before();
		for (WORD vk : { 'G', 'H', 'B', 'D' }) KeyHold::Track(vk, false, false, false);
		const bool early = KeyHold::EarlyPoint();
		for (WORD vk : { 'T', 'N' }) KeyHold::Track(vk, false, false, false);
		const auto end = KeyHold::EndWord();
		return std::pair{ early, end.letters && end.size == 6 };
	};
	auto [earlyV, wordV] = after([] { KeyHold::Track('V', false, false, true); });
	Check("  Ctrl+V, then ghbdtn: checked in the middle and at its end", earlyV && wordV);
	auto [earlyI, wordI] = after([] { KeyHold::Track(VK_INSERT, true, false, false); });
	Check("  Shift+Insert, then ghbdtn: checked in the middle and at its end", earlyI && wordI);
	auto [earlyZ, wordZ] = after([] {
		for (WORD vk : { 'J', 'K' }) KeyHold::Track(vk, false, false, false);
		KeyHold::Track('Z', false, false, true);
	});
	Check("  jk, Ctrl+Z, then ghbdtn: a new word after the combination", earlyZ && wordZ);
	auto [earlyIns, wordIns] = after([] { KeyHold::Track(VK_INSERT, false, false, false); });
	Check("  Insert alone (overwrite mode), then ghbdtn: a word", earlyIns && wordIns);
	KeyHold::ResetWord();
	for (WORD vk : { 'N', 'A' }) KeyHold::Track(vk, false, false, false);
	KeyHold::Track('A', false, false, true, false, true); // ą with AltGr
	for (WORD vk : { 'S', 'T', 'E', 'P' }) KeyHold::Track(vk, false, false, false);
	Check("  na, ą with AltGr, stęp: not our word", !KeyHold::EarlyPoint() && !KeyHold::EndWord().letters);
	KeyHold::ResetWord();

	// A number with . and , on the keys that are letters in the Russian layout, letters before it (1.5.5): the hook sends
	// it to the engine (KeyHold::number; EndWord also asks the field's layout, so the state is checked before it).
	auto number = [](std::initializer_list<std::pair<WORD, bool>> keys) {
		KeyHold::ResetWord();
		for (auto [vk, shift] : keys) KeyHold::Track(vk, shift, false, false);
		const bool is = KeyHold::numberSign && KeyHold::number > 0;
		KeyHold::ResetWord();
		return is;
	};
	const WORD P = VK_OEM_PERIOD, C = VK_OEM_COMMA;
	Check("  1ю5ю3 - a number", number({ { '1', false }, { P, false }, { '5', false }, { P, false }, { '3', false } }));
	Check("  м1ю5ю4 - a number", number({ { 'V', false }, { '1', false }, { P, false }, { '5', false }, { P, false }, { '4', false } }));
	Check("  Мю2ю0 - a number", number({ { 'V', true }, { P, false }, { '2', false }, { P, false }, { '0', false } }));
	Check("  таблю2ю1 - a number (б is a letter there)",
		number({ { 'N', false }, { 'F', false }, { C, false }, { 'K', false }, { P, false }, { '2', false }, { P, false }, { '1', false } }));
	// A hyphen between numbers and a minus before one (Maz, 14.10.2026).
	const WORD M = VK_OEM_MINUS;
	Check("  1ю5ю8ю-1ю5ю9ю - a number", number({ { '1', false }, { P, false }, { '5', false }, { P, false }, { '8', false },
		{ P, false }, { M, false }, { '1', false }, { P, false }, { '5', false }, { P, false }, { '9', false }, { P, false } }));
	Check("  -1ю5ю9ю - a number", number({ { M, false }, { '1', false }, { P, false }, { '5', false }, { P, false },
		{ '9', false }, { P, false } }));
	Check("  1ю5ю_2 - not (Shift with the hyphen key)", !number({ { '1', false }, { P, false }, { '5', false }, { M, true },
		{ '2', false } }));
	Check("  тюую - not (no digits)", !number({ { 'N', false }, { P, false }, { 'T', false }, { P, false } }));
	Check("  м1 - not (no sign)", !number({ { 'V', false }, { '1', false } }));
	Check("  1ь5 - not (a letter after digits)", !number({ { '1', false }, { 'M', false }, { '5', false } }));
	Check("  привет1ю2 - not (more than four letters)",
		number({ { 'G', false }, { 'H', false }, { 'B', false }, { 'D', false }, { 'T', false }, { 'N', false }, { '1', false }, { P, false }, { '2', false } }) == false);

	// Foreground change right after one clean letter (Listary quick search in Explorer, GitHub #3): keep that first
	// letter so auto-switch and Shift+Shift still see it, while delayed switches, Win/modifier shortcuts, and
	// multi-letter words reset as before.
	KeyHold::ResetWord();
	KeyHold::Track('G', false, false, false);
	fake::clock += 8;
	KeyHold::ForegroundIn();
	for (WORD vk : { 'H', 'B', 'D' }) KeyHold::Track(vk, false, false, false);
	Check("  foreground popup 8 ms after 1 letter (Listary): keeps word", KeyHold::EarlyPoint() && KeyHold::word.size() == 4);

	KeyHold::ResetWord();
	KeyHold::Track('G', false, false, false);
	fake::clock += 200;
	KeyHold::ForegroundIn();
	Check("  foreground change 200 ms after 1 letter: resets", KeyHold::word.empty());

	KeyHold::ResetWord();
	KeyHold::Track('G', false, false, false);
	KeyHold::Track(VK_LWIN, false, false, false);
	fake::clock += 8;
	KeyHold::ForegroundIn();
	Check("  foreground change after Win key: resets", KeyHold::word.empty());

	KeyHold::ResetWord();
	KeyHold::Track('G', false, false, false);
	KeyHold::Track('H', false, false, false);
	fake::clock += 8;
	KeyHold::ForegroundIn();
	Check("  foreground change after 2 letters: resets", KeyHold::word.empty());
	KeyHold::ResetWord();

	// 1.6.7: injected keys at human pace (RustDesk, AnyDesk, screen keyboard) stay a word; machine bursts
	// (AutoHotkey #Hotstring R, PhraseExpress) still break the word.
	KeyHold::injectedAt = 0;
	KeyHold::injectedFast = 0;
	KeyHold::injectedBack = false;
	for (WORD vk : { 'G', 'H', 'B', 'D' }) {
		fake::clock += 120;
		KeyHold::Track(vk, false, false, false, false, false, true, 0x64); // RustDesk extra=0x64
	}
	Check("  RustDesk human-paced injected word: early + word", KeyHold::EarlyPoint() && KeyHold::EndWord().letters);

	// 2 letters coalesced by TCP jitter (2 ms apart), then normal pace: still a word.
	KeyHold::ResetWord();
	fake::clock += 150; KeyHold::Track('G', false, false, false, false, false, true, 0x64);
	fake::clock += 2;   KeyHold::Track('H', false, false, false, false, false, true, 0x64);
	fake::clock += 120; KeyHold::Track('B', false, false, false, false, false, true, 0x64);
	fake::clock += 120; KeyHold::Track('D', false, false, false, false, false, true, 0x64);
	Check("  RustDesk 2-key TCP jitter: keeps word", KeyHold::EarlyPoint() && KeyHold::EndWord().letters);

	// AutoHotkey #Hotstring R marker (0xFFC3D44F): always broken even at slow pace.
	KeyHold::ResetWord();
	for (WORD vk : { 'G', 'H', 'B', 'D' }) {
		fake::clock += 100;
		KeyHold::Track(vk, false, false, false, false, false, true, 0xFFC3D44Fu);
	}
	Check("  AutoHotkey marker (0xFFC3D44F): broken", !KeyHold::EarlyPoint() && !KeyHold::EndWord().letters);

	// PhraseExpress / generic SendInput burst (3+ letters 1 ms apart, extra=0): broken.
	KeyHold::ResetWord();
	fake::clock += 200;
	for (WORD vk : { 'G', 'H', 'B', 'D' }) {
		fake::clock += 1;
		KeyHold::Track(vk, false, false, false, false, false, true, 0);
	}
	Check("  PhraseExpress SendInput burst (1 ms): broken", !KeyHold::EarlyPoint() && !KeyHold::EndWord().letters);

	// Backspace + immediate injected letter (expander replacing trigger): broken.
	KeyHold::ResetWord();
	fake::clock += 200;
	KeyHold::Track(VK_BACK, false, false, false, false, false, true, 0);
	fake::clock += 2;
	KeyHold::Track('G', false, false, false, false, false, true, 0);
	fake::clock += 100;
	KeyHold::Track('H', false, false, false, false, false, true, 0);
	Check("  injected Backspace + immediate letter: broken", !KeyHold::EndWord().letters);
	KeyHold::ResetWord();

	std::printf(failed ? "%d FAILED\n" : "all passed\n", failed);
	return failed ? 1 : 0;
}
