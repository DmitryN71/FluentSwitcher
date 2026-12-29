
#include "Hooker.h"
#include "WorkerImplement.h"
#include "InputSender.h"
#include "AutoSwitch.h"

LRESULT CALLBACK Hooker::HookerKeyboard::LowLevelKeyboardProc(
	_In_  int nCode,
	_In_  WPARAM wParam,
	_In_  LPARAM lParam
) {

	if (nCode != HC_ACTION) {
		return CallNextHookEx(0, nCode, wParam, lParam);
	}

	Message_Hotkey msg_hotkey;
	bool need_disable_event = false;
	bool held_event = false; // придержано (KeyHold.h): в программу не идёт
	bool skip_our_key = false; // c_MyInjectedId: не будить CaretFlagPoke / WM_CapsLockNotif

	auto process = [&]() {

		GETCONF;

		KBDLLHOOKSTRUCT* k = (KBDLLHOOKSTRUCT*)lParam;

		TKeyCode vkCode = CHotKey::UnifyBreak((TKeyCode)k->vkCode); // Ctrl+Break приходит как VK_CANCEL
		auto curKeyState = GetKeyState(wParam);
		bool isInjected = TestFlag(k->flags, LLKHF_INJECTED);
		bool is_low_inject = TestFlag(k->flags, LLKHF_LOWER_IL_INJECTED);
		bool isAltDown = TestFlag(k->flags, LLKHF_ALTDOWN);
		bool isSysKey = wParam == WM_SYSKEYDOWN || wParam == WM_SYSKEYUP;
		bool isExtended = TestFlag(k->flags, LLKHF_EXTENDED);
		bool is_pressed = !TestFlag(k->flags, LLKHF_UP);
		auto scan_code = k->scanCode;
		int iscaps = -1;
		bool isDown = curKeyState == KEY_STATE_DOWN;
		if (isDown) iscaps = Utils::IsCapslockEnabled() ? 1 : 0;

		// Безопасный журнал (Logger.h): клавиша текста - без имени, кода и кода сканирования (по ним видна буква); чья
		// она - метка программы, приславшей её (dwExtraInfo: AutoHotkey, наши) - видна.
		if (LogSafe() && !IsControlKey(vkCode)) {
			LOG_ANY("KEY_MSG: {} {},inject={},low_inject={},altdown={},extended={},extra=0x{:x}", LogKey(vkCode),
			        (curKeyState == KEY_STATE_UP ? "UP" : "DOWN"), isInjected, is_low_inject, isAltDown, isExtended,
			        (ULONGLONG)k->dwExtraInfo);
		}
		else LOG_ANY(
			"KEY_MSG: {}({:x}) {},scan=0x{:x},inject={},low_inject={},altdown={},syskey={},extended={},is_pressed={},flags=0x{:b},caps={},extra=0x{:x}",
			LogKey(vkCode),
			vkCode,
			(curKeyState == KEY_STATE_UP ? "UP" : "DOWN"),
			scan_code,
			isInjected,
			is_low_inject,
			isAltDown,
			isSysKey,
			isExtended,
			is_pressed,
			k->flags,
			iscaps,
			(ULONGLONG)k->dwExtraInfo
		);

		if (k->dwExtraInfo == c_MyInjectedId) {
			LOG_ANY(L"skip our keys");
			skip_our_key = true;
			return;
		}

		// Впереди окно удалённого рабочего стола: его клиент во весь экран повторяет от себя Shift, Ctrl, Alt и шлёт VK_FF
		// (RemoteDesktop.h) - не человек и не мы: мимо, без разбора (иначе второе нажатие Shift для "Shift дважды" было
		// повтором первого - "double Shift canceled", Дмитрий 09.10.2026, rc8). Свои повторённые - дальше.
		if (isInjected && RemoteDesktop::inFront && k->dwExtraInfo != KeyHold::c_Replayed) {
			LOG_ANY(L"skip keys the remote desktop client sends itself");
			return;
		}

		if (k->vkCode > 255) {
			LOG_ANY(L"k->vkCode > 255: {}", k->vkCode);
		}

		if (k->vkCode == 0) {
			LOG_ANY(L"skip vk 0");
			return;
		}

		if (scan_code == 541) {
			LOG_ANY(L"skip bugged lctrl");
			return;
		}

		// "ДВе ЗАглавные": пока движок исправляет слово, нажатия придерживаются и уходят потом (KeyHold.h).
		const bool replayed = k->dwExtraInfo == KeyHold::c_Replayed || KeyHold::ForeignReplay(*k);
		if (replayed) {
			KeyHold::OnReplayed();
		}
		else if (KeyHold::Busy() && !KeyHold::InPlace(*k)) {
			KeyHold::Hold(*k);
			held_event = true;
			return;
		}
		else
			KeyHold::PassedLive(*k);

		// Не клавиатура: геймпад. 0x07 (в Windows "зарезервирован") - его кнопка Xbox / Home, кнопки VK_GAMEPAD_* и
		// VK_NAVIGATION_*. Геймпад выключили, держа эту кнопку, - её отпускания не будет (8BitDo Ultimate 2, notAlx на форуме,
		// 26.10.2026: пришло 0x07 без отпускания), она считалась нажатой, и ни одно сочетание больше не срабатывало до
		// перезапуска. Такие нажатия - мимо нас, в программы и Windows (Xbox Game Bar) - как шли.
		// Но нажатие между отменяет одиночное "на отпускание" и "дважды", как любое другое: 0x07 шлёт и AutoHotkey
		// (#MenuMaskKey) между Win или Alt и их отпусканием - Win с его сочетанием уже не одиночный.
		if (vkCode == 0x07 || (vkCode >= 0x88 && vkCode <= 0x8F) || (vkCode >= 0xC3 && vkCode <= 0xDA)) {
			LOG_ANY(L"skip a gamepad key 0x{:x}", vkCode);
			if (isDown) {
				possible_hk_up.Clear();
				curKeys.BreakDouble();
				if (pending_double_vk != 0) {
					LOG_ANY("double {} canceled by {}", LogHotKey(pending_double), LogKey(vkCode));
					pending_double_vk = 0;
				}
			}
			return;
		}

		// SkipLowLevelInjectKeys (нажатия от программ с правами ниже наших - мимо) больше не действует: он был для
		// полноэкранного RDP, а повторы его клиента теперь пропускаются выше (RemoteDesktop::inFront). С ним
		// FluentSwitcher от администратора не видел того, что посылает AutoHotkey без прав, - Enter, отправляющий
		// сообщение, уходил мимо проверки слова (Дмитрий 06.10: Ctrl+Enter его скрипта в Claude Desktop).
		if (is_low_inject) LOG_ANY(L"low_inject");

		CHotKey possible_hk_up_current;
		std::swap(possible_hk_up_current, possible_hk_up); // сразу очищаем

		//if (curKeys.Size() == 0) { disable_up = 0; } // все отпущено, ничего запрещать не надо.

		curKeys.BreakDoubleIfClicked(last_mouse_click_time);
		curKeys.Update(vkCode, isDown, isInjected); // сразу обновляем
		const auto& curk = curKeys.GetHk();

		auto request_disable = [&]() {

			if (isDown) {
				if (curk.ValueKey() != vkCode) {
					LOG_ANY("CRITICAL: urk.ValueKey() != vkCode");
				}

				// https://github.com/Aegel5/SimpleSwitcher/issues/97
				// пока исправление не добаляем.
				// 
				//if (Utils::is_in(vkCode, VK_SHIFT, VK_LSHIFT, VK_RSHIFT, VK_CONTROL, VK_LCONTROL, VK_RCONTROL)) {
				//	LOG_ANY(L"Skip disable key={} for shift or ctrl", CHotKey::ToString(vkCode));
				//	return;
				//}


				// Попробуем пока вообще без запрета UP во избежания ошибок.
				// https://github.com/Aegel5/SimpleSwitcher/issues/97
				// disable_up = vkCode; // up тоже будет в будущем запрещать.
			}
			else {
				//disable_up = 0;
			}

			need_disable_event = true;
			LOG_ANY("Key {} was disabled({})", LogKey(vkCode), isDown ? "down": "up");
		};

		curKeys.DebugPrint();

		// Ждём отпускания второго нажатия "дважды" (pending_double в Hooker.h).
		if (pending_double_vk != 0) {
			if (isDown) {
				// другая клавиша или автоповтор этой (удерживают) - уже не "дважды"
				LOG_ANY("double {} canceled by {}", LogHotKey(pending_double), LogKey(vkCode));
				pending_double_vk = 0;
			} else if (vkCode == pending_double_vk) {
				pending_double_vk = 0;
				if (last_mouse_click_time > pending_double_time) {
					LOG_ANY("double {} canceled by mouse click", LogHotKey(pending_double));
				} else {
					msg_hotkey.hotkey = pending_double;
					msg_hotkey.hk = pending_double_hk;
				}
			}
		}

		int check_disabled_status = -1;

		auto check_is_our_key = [&check_disabled_status, cfg](const CHotKey& k1, const CHotKey& k2) {
			if (k1.Compare(k2, CHotKey::COMPARE_IGNORE_KEYUP | CHotKey::COMPARE_IGNORE_DOUBLE)) {
				if (check_disabled_status == -1) {
					check_disabled_status = cfg->IsSkipProgramTop() ? 1 : 0;
				}
				return check_disabled_status == 0;
			}
			return false;
			};

		bool key_up_exists = false;
		bool double_exists = false;

		if (curKeyState == KeyState::KEY_STATE_DOWN) {

			// на любое новое нажатие сбрасываем ожидание запрета на UP во избежание ошибок.
			//disable_up = 0;

			if (curk.IsEmpty())
				return;

			/* Новая система работы double (экспериментальное):

			Два режима работы: существует #double хот-кей и не существует.

			1) Не существует: полностью игнорируем всю систему мульти-нажатий.

			2) Существует:
			1 нажатие - запускаем не_double хот-кей если есть с задержкой,
			2/4/6/8... нажатий - запускаем double и отменяем не_double
			3/5/7/9... нажатий - ничего не делаем.

			*/

			// Для простоты сделаем за 2 прохода (в случае если hk найден)

			bool found_hk = false;

			for (const auto& [hk, key] : cfg->All_hot_keys()) {
				if (!check_is_our_key(key, curk)) continue;
				found_hk = true;
				if (key.IsDouble()) double_exists = true;
				if (key.GetKeyup()) key_up_exists = true;
			}

			if (found_hk) {

				for (const auto& [hk, key] : cfg->All_hot_keys()) {
					if (!check_is_our_key(key, curk)) continue;

					if (!key.GetKeyup()) {

						if (!double_exists) {
							// Режим 1: просто запускаем первый попавшийся hk
							msg_hotkey.hotkey = key;
							msg_hotkey.hk = hk;
							break;
						}
						else {
							// Режим 2.
							if (curKeys.IsMultiple()) {
								if ((curKeys.MultipleCnt() & 1) == 0 && key.IsDouble()) {
									// нашли double
									if (key.OnlyMods()) {
										// сработает на отпускание, если до него не будет других клавиш
										pending_double = key;
										pending_double_hk = hk;
										pending_double_vk = vkCode;
										pending_double_time.SetToNow();
										LOG_ANY("double {} waits for the release", LogHotKey(key));
										Worker()->PostMsg([](auto w) { w->DoublePending(); });
										break;
									}
									msg_hotkey.hotkey = key;
									msg_hotkey.hk = hk;
									break;
								}
							}
							else {
								if (!key.IsDouble()) {
									// нашли не_double
									msg_hotkey.hotkey = key;
									msg_hotkey.hk = hk;
									break;
								}
							}
						}

					}
					else {
						possible_hk_up = key;
						possible_hktype_up = hk;
					}
				}
			}

			// Alt или Win одни - наше сочетание (раскладки на левый и правый Alt): по их отпусканию Windows открыла бы меню
			// программы (первый набранный потом знак пропадал, со звуком) или «Пуск». Как в AutoHotkey: сразу после нажатия -
			// «пустая» клавиша vkE8 (ничему не назначена), и отпускание уже не одинокое (форум, 09.10.2026). Отправляет
			// рабочий поток - после того, как само нажатие ушло в программу.
			if (found_hk && curk.Size() == 1 && Utils::is_in(vkCode, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN) && !curKeys.IsHold()) {
				LOG_ANY("mask the lone {} with vkE8", LogKey(vkCode));
				Worker()->PostMsg([](auto) { InputSender::SendVkKey(0xE8); });
			}

			if (msg_hotkey.IsEmpty()) {

				// ctrl + alt

				if (curk.Size() == 3
					&& curk.HasKey(VK_LMENU, true)
					&& curk.HasKey(VK_CONTROL, false)
					&& !curk.IsKnownMods(vkCode)
					&& vkCode == curk.ValueKey()
					&& cfg->fixRAlt
					&& cfg->fixRAlt_lay_ != 0
					) {
					LOG_ANY(L"fix ctrl+alt");
					msg_hotkey.hk = hk_Fix_RAlt;
					msg_hotkey.hotkey = curk;
				}
			}

			if (!msg_hotkey.IsEmpty()) {
				possible_hk_up.Clear();  // не поддерживаем одновременно хоткей на up and down (down в приоритете).
				request_disable();
			}

		}

		if (curKeyState == KeyState::KEY_STATE_UP) {
			//if (disable_up == vkCode) {
			//	request_disable();
			//}
			//else {
				// ищем наш хот-кей.
				// даже если нашли, up никогда не запрещаем.
				// Отпускание второго нажатия "дважды" (msg_hotkey уже есть) важнее: не затираем его.
				if (!possible_hk_up_current.IsEmpty() && msg_hotkey.IsEmpty()) {
					msg_hotkey.hotkey = possible_hk_up_current;
					msg_hotkey.hk = possible_hktype_up;
					// Есть "дважды" той же клавишей ("Следующая раскладка" - Shift, "Исправить последнее слово" - Shift
					// дважды): одиночное ждёт, не будет ли второго нажатия, как одиночное на нажатие (ниже, delay). Иначе
					// раскладка переключалась уже на первом нажатии двойного, а потом слово исправлялось - и у кого-то
					// исправление сталкивалось с переключением: слово не стиралось, а дописывалось (форум, init0, 13.10.2026).
					for (const auto& [hk, key] : cfg->All_hot_keys())
						if (key.IsDouble() && check_is_our_key(key, possible_hk_up_current)) double_exists = true;
				}
			//}

		}

		if (!msg_hotkey.IsEmpty()) {

			if (curKeys.IsHold()) {
				LOG_ANY("Skip hk because hold");
			}
			else if (msg_hotkey.hotkey.GetKeyup() && last_mouse_click_time > curKeys.StartOfLastHotKey()) {
				// Possible Ctrl+Click in IDE
				LOG_ANY("HotKey {} was canceled by mouse click", LogHotKey(msg_hotkey.hotkey));
			}
			else {
				int delay = 0;
				if (!msg_hotkey.hotkey.IsDouble() && double_exists) {
					delay = cfg->quick_press_ms; // придется подождать.
					msg_hotkey.delayed_from = GetTickCount64();
				}

				LOG_ANY("post {} {}. has_double {}", LogHotKey(msg_hotkey.hotkey), (int)msg_hotkey.hk, double_exists);
				// Нажато среди придержанных (последней в порции): клавиши после него ждут, пока движок его не сделает,
				// иначе "Исправить последнее слово" стёрло бы уже набранные за ним буквы. Кроме отложенного одиночного
				// (ждёт, не будет ли второго нажатия): второе нажатие не должно ждать за ним.
				if (replayed && delay == 0 && KeyHold::CanStart()) {
					LOG_ANY("hold: keys wait for the hotkey");
					msg_hotkey.holdId = KeyHold::Start();
				}
				msg_hotkey.cur_keys_down = curKeys.AllKeys(); // todo curKey_no_disabled?
				if (need_disable_event)
					Utils::RemoveFirst(msg_hotkey.cur_keys_down, vkCode); // удалим то что запретили, так как поднимать их не нужно.
				Worker()->PostMsg(std::move(msg_hotkey), delay);
			}
		}

		else if (
			curKeyState == KeyState::KEY_STATE_DOWN && !curk.IsEmpty()

			// Пропускаем отсылку, если есть UP хот-кей https://github.com/Aegel5/SimpleSwitcher/issues/70
			// (Если есть просто key или key #double, мы и так сюда не попадем)
			&& !key_up_exists

			) {
			// Конец слова, которое может быть "ДВух" или набрано не в той раскладке (автопереключение): следующие
			// нажатия придерживаются, пока движок решает. Так же - буква посреди слова (автопереключение, не
			// дожидаясь конца слова: early). Отправленное заново после придержки - тоже, если оно последнее из
			// отправленных (придержка уже кончилась).
			bool hold = false, early = false, sign = false;
			unsigned holdId = 0;
			// Придерживать можно: не окно от администратора, не удалённый рабочий стол, не консоль (KeyHold::CanHold) и не
			// программа из исключений - там движок всё равно ничего не исправит, а игра, которая не принимает
			// отправленных нажатий, потеряла бы придержанное. Последним: это поход за именем программы.
			auto canHold = [&] { return KeyHold::CanHold(&cfg->autoswitch_console) && !cfg->IsSkipProgramTop(true); };
			// Программа из "Без автопереключения" (autoswitch_off): там не держим - движок всё равно откажет, а нажатия
			// ушли бы заново, отправленными (их не принимают некоторые игры и программы). Кроме ДВух ЗАглавных не
			// латиницей: латинские (ILogger) и i там - имена, движок их не трогает (IsCodeEditor), а русские исправляет.
			auto autoswitchHere = [&] { return !cfg->IsAutoSwitchOffTop(); };
			// "+" после слова (Shift и "=", "+" цифрового блока) - тоже конец слова: им пишут сочетания клавиш ("Секд+А" -
			// Ctrl+F; Дмитрий, 15.10.2026). Слово проверяется, как перед Enter: "+" ждёт и уходит потом - уже в другой
			// раскладке, и буква за ним набирается в ней. Знак "+" в обеих раскладках тот же - он и движку граница слова.
			const bool plus = vkCode == VK_ADD || (vkCode == VK_OEM_PLUS && curk.HasMod(VK_SHIFT));
			if (vkCode == VK_SPACE || vkCode == VK_RETURN || vkCode == VK_TAB || plus) {
				const auto end = KeyHold::EndWord();
				// Модификатор вместе с ней - сочетание, не конец слова; кроме Shift+Enter (новая строка в мессенджерах) и
				// Ctrl+Enter (отправить): модификатор движок на время исправления отпускает и нажимает снова
				// (WorkerImplement::LiftHeldMods). Ещё нажатая последняя буква слова от двух букв - быстрый набор, пальцы
				// ещё на ней: слово кончилось (раньше и это было "сочетанием" - слово не проверялось). Другая нажатая
				// клавиша (W в игре и пробел) - не конец слова.
				int mods = 0;
				bool otherKey = false;
				for (TKeyCode key : curk)
				{
					if (CHotKey::IsKnownMods(key)) mods++;
					else if (key != vkCode && (key != end.lastLetter || end.size < 2)) otherKey = true;
				}
				const bool modEnter = vkCode == VK_RETURN && mods == 1 && (curk.HasMod(VK_SHIFT) || curk.HasMod(VK_CONTROL));
				// Пробел с ещё нажатым Shift - слово ПРОПИСНЫМИ набирали с Shift и отпустили его чуть позже пробела (Дмитрий,
				// 11.10.2026, "ЗИМА DJPVTPLBZ": само переключилось один раз из многих - когда Shift отпустил раньше). Shift
				// движок не отпускает: Shift+Backspace стирает как Backspace, а слово печатается готовыми символами.
				const bool shiftSpace = (vkCode == VK_SPACE || plus) && mods == 1 && curk.HasMod(VK_SHIFT);
				// Слово до четырёх клавиш с I в начале, в английской раскладке, - может быть i, i'm, i've (fix_lone_i): решает
				// движок. В других раскладках и другие короткие слова не держим: движок i там не исправляет, а держать
				// после каждого короткого слова - лишние отправленные заново нажатия.
				const bool twoCaps = end.twoCaps && cfg->two_caps;
				const bool loneI = end.loneI && cfg->fix_lone_i && KeyHold::EnglishLayout();
				// Чужие синтетические Tab и "+" (PhraseExpress и др. текстовые экспандеры) и мгновенные пачки автозамены
				// не придерживаем, чтобы вставка фразы не перемешивала клавиши (форум, ramanuki, 08.12.2026). Одиночный
				// Enter оставляем (AutoHotkey Ctrl+Enter -> Enter), а человеческий темп RustDesk/AnyDesk работает как обычно.
				const bool foreignBurst = isInjected && !replayed &&
					KeyHold::injectedAt != 0 && KeyHold::now() - KeyHold::injectedAt <= 15 && KeyHold::injectedFast >= 1;
				const bool foreignEnd = (isInjected && !replayed && (vkCode == VK_TAB || plus)) || foreignBurst;
				if (isInjected && !replayed) KeyHold::NoteInjectedBurst(vkCode, k->dwExtraInfo);
				const bool check = !foreignEnd && KeyHold::CanStart() && !otherKey && (mods == 0 || modEnter || shiftSpace) && g_enabled.IsEnabled() &&
					(twoCaps || loneI || ((end.letters || end.number) && cfg->autoswitch)) && canHold() &&
					(autoswitchHere() || (twoCaps && !KeyHold::LatinLayout()));
				if (check && vkCode != VK_SPACE) {
					// Enter или Tab сразу после такого слова: они действуют сразу (сообщение уходит, курсор в другое
					// поле), поэтому ждут сами - сначала исправляется слово, потом клавиша уходит в программу вместе
					// с придержанными. "+" - так же. Откатить curKeys, иначе повторное проигрывание посчитается IsHold().
					LOG_ANY("hold: Enter / Tab / + waits for the word check");
					curKeys.Update(vkCode, false, isInjected);
					const unsigned id = KeyHold::Start();
					KeyHold::Hold(*k, true);
					held_event = true;
					Worker()->PostMsg(Message_KeyType{ .vkCode = vkCode, .cur_hotKey = curk, .held_end = true, .holdId = id });
					return;
				}
				hold = check;
				if (hold) {
					LOG_ANY("hold: keys wait for the word check");
					holdId = KeyHold::Start();
				}
			}
			else {
				const bool command = curk.HasMod(VK_CONTROL) || curk.HasMod(VK_MENU) || curk.HasMod(VKE_WIN);
				const bool altGr = curk.HasKey(VK_LCONTROL, true) && curk.HasKey(VK_RMENU, true) &&
					!curk.HasKey(VK_RCONTROL, true) && !curk.HasKey(VK_LMENU, true) && !curk.HasMod(VKE_WIN);
				// Закрывающий знак через AltGr (например, "»" в раскладке Бирмана) после слова: проверить слово до ResetWord.
				const bool altGrCloseSign = altGr && !KeyHold::broken && !KeyHold::hasDigits && KeyHold::word.size() >= 2 &&
					g_enabled.IsEnabled() && cfg->autoswitch && KeyHold::CanStart() &&
					KeyHold::AltGrPunct(vkCode, curk.HasMod(VK_SHIFT));
				// Таблицы клавиш (forced, shortKeys, backslashKeys) предрассчитываются на GUI-потоке при загрузке
				// конфига и обновлении правил (KeyHold::RebuildKeyTables) - внутри WH_KEYBOARD_LL только чтение.
				const bool letter = KeyHold::Track(vkCode, curk.HasMod(VK_SHIFT), iscaps == 1, command, curKeys.IsHold(),
					altGr, isInjected && !replayed, k->dwExtraInfo);
				// Слово "Переключать всегда" набрано целиком - и без "Не ждать конца слова", с любой буквы (KeyHold::ForcedPoint).
				early = letter && cfg->autoswitch && g_enabled.IsEnabled() && KeyHold::CanStart() &&
					((cfg->autoswitch_early && KeyHold::EarlyPoint()) || KeyHold::ForcedPoint());
				if (early && !autoswitchHere()) {
					KeyHold::earlyDone = true; // "Без автопереключения": посреди этого слова решать нечего - не спрашивать снова
					early = false;
				}
				early = early && canHold();
				// Клавиша, которая в другой раскладке бывает знаком после слова (б ю ж э - , . ; ', "/ ?" - . ,, Shift с
				// цифрой - ? : ; "): слово проверяется сразу, как в конце, без пробела ("ПшеРгию" - "GitHub.", "b xnj&" -
				// "и что?"; Дмитрий 06.10). Решает движок (AutoSwitchAtSign): знак ли это там и не начало ли слова здесь.
				// И ДВе ЗАглавные: слово до этой клавиши (она могла добавиться буквой) - две заглавные, потом строчная: "OLd." -
				// "Old.", не дожидаясь пробела (Дмитрий 08.10); буква в этой раскладке (ю, б) - не знак, слово продолжается.
				const bool signKey = !command && g_enabled.IsEnabled() && KeyHold::SignKey(vkCode, curk.HasMod(VK_SHIFT)) &&
					!KeyHold::broken && KeyHold::CanStart();
				const bool capsShape = cfg->two_caps && KeyHold::TwoCapsShape(KeyHold::word.size() - (letter ? 1 : 0));
				// Дефис после ДВух ЗАглавных: "ТЕст-" - "Тест-" сразу, не в конце всего слова (Дмитрий, 25.10.2026). Только
				// они: AutoSwitchAtSign "-" знаком после слова не считает (он такой же в другой раскладке) - слово через дефис
				// автопереключение решает целиком, в конце.
				const bool hyphenCaps = capsShape && !command && g_enabled.IsEnabled() && KeyHold::CanStart() &&
					KeyHold::HyphenKey(vkCode, curk.HasMod(VK_SHIFT));
				const bool signCaps = (signKey && capsShape && !KeyHold::LetterHere(vkCode)) || hyphenCaps;
				const bool signAuto = (signKey && !KeyHold::hasDigits && cfg->autoswitch && KeyHold::word.size() >= 2) ||
					altGrCloseSign;
				sign = (signCaps || signAuto) && canHold() && (autoswitchHere() || (signCaps && !KeyHold::LatinLayout()));
				hold = early || sign;
				if (hold) {
					if (sign) {
						LOG_ANY("hold: keys wait for the check at a sign after the word");
					}
					else {
						LOG_ANY("hold: keys wait for the check in the middle of the word");
					}
					holdId = KeyHold::Start();
				}
			}
			Worker()->PostMsg(Message_KeyType{
				.vkCode = vkCode,
				.scan_ext = { (TScanCode)scan_code, isExtended },
				.cur_hotKey = curk, // без учета disabled, но не критично
				.is_caps = iscaps == 1,
				.hold = hold,
				.early = early,
				.sign = sign,
				.holdId = holdId,
				});
		}

	};

	process();
	KeyHold::AfterKey(); // порция отпущенного вернулась, а на её последней клавише придержка не началась - следующую

	if (skip_our_key) {
		return CallNextHookEx(0, nCode, wParam, lParam);
	}

	if (held_event) {
		return 1; // придержано: уйдёт, когда движок исправит слово
	}

	if (need_disable_event && (g_enabled.IsEnabled() || msg_hotkey.hk == hk_ToggleEnabled)){
		// делаем вид, что клавиша не была нажата.
		return 1;
	}

	// CapsLock выключен в настройках (capslock_off): нажатие руками до Windows не доходит, ПРОПИСНЫЕ не включаются; хук
	// его уже учел - сочетания с ним работают. Отправленное программами (наше "Нажать CapsLock", скрипты) - проходит, кроме
	// нажатого руками и придержанного на время проверки слова (KeyHold: возвращается отправленным).
	// Если CapsLock все же включился мимо хука (UAC, экран блокировки, окно от администратора, RDP) или через "Нажать CapsLock",
	// обычное нажатие CapsLock и его парное отпускание пропускаются, чтобы его всегда можно было погасить.
	if (const auto* k = (KBDLLHOOKSTRUCT*)lParam; k->vkCode == VK_CAPITAL &&
		(!TestFlag(k->flags, LLKHF_INJECTED) || k->dwExtraInfo == KeyHold::c_Replayed) && g_enabled.IsEnabled()) {
		auto cfg = conf_get_unsafe();
		if (cfg->capslock_off && !cfg->IsSkipProgramTop()) {
			const bool up = TestFlag(k->flags, LLKHF_UP);
			const auto& curk = curKeys.GetHk();
			const bool hasCmd = curk.HasMod(VK_CONTROL) || curk.HasMod(VK_MENU) || curk.HasMod(VKE_WIN);
			const bool capsOn = !up && Utils::IsCapslockEnabled();
			if (caps_off.Swallow(up, curKeys.IsHold(), capsOn, hasCmd)) return 1;
			if (!up) LOG_ANY("capslock: on while capslock_off, letting physical CapsLock turn it off");
		}
	}

	// Печатные клавиши в режиме "При паузе в наборе" прячут флажок и перезапускают таймер паузы.
	{
		const auto* k = (KBDLLHOOKSTRUCT*)lParam;
		const bool down = !TestFlag(k->flags, LLKHF_UP);
		const UINT vk = k->vkCode;
		const bool typingKey = down && (KeyHold::IsLetterKey(vk) || (vk >= '0' && vk <= '9') ||
			vk == VK_SPACE || vk == VK_BACK || vk == VK_RETURN || vk == VK_TAB || vk == VK_OEM_PLUS || vk == VK_OEM_MINUS);
		CaretFlagPoke(40, typingKey ? CaretFlagDetails::PokeTypingKey : CaretFlagDetails::PokeNormal);
	}

	// Стрелка CapsLock у флага (flag_capslock): только после caps_off.Swallow, чтобы подавленный физический CapsLock
	// не мигал флажком.
	if (const auto* k = (KBDLLHOOKSTRUCT*)lParam; k->vkCode == VK_CAPITAL && TestFlag(k->flags, LLKHF_UP) &&
		conf_get_unsafe()->flag_capslock) {
		CaretFlagPoke(60, CaretFlagDetails::PokeLayoutOrCaps);
		PostGuiMessage(WM_CapsLockNotif, 0, 0);
	}

	return CallNextHookEx(0, nCode, wParam, lParam);

}
