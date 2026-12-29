#pragma once

#include <thread>
#include "CMainWorker.h"
#include "Hooker.h"

class CoreWorker {

    std::thread core_work;
	std::atomic<HWND> m_hWnd = nullptr;

	void StartMonitor() {

		LOG_ANY(L"StartMonitor...");
		IFW_LOG(SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS));

		m_hWnd = WinUtils::CreateMsgWin(L"SimpleSw_325737FD_Serv");
		IFW_LOG(m_hWnd != NULL);
		KeyHold::window = m_hWnd.load();
		
		IFW_LOG(AddClipboardFormatListener(m_hWnd));
		IFW_LOG(ChangeWindowMessageFilterEx(m_hWnd, WM_ClearWordsBuffer, MSGFLT_ALLOW, 0));

		auto session_notif_reg = WTSRegisterSessionNotification(m_hWnd, 0);
		IFW_LOG(session_notif_reg);
		if (!session_notif_reg) {
			auto timer_session_register = SetTimer(m_hWnd, 5, 20000, NULL);
		}

		Hooker hooker;
		IFS_LOG(hooker.StartHook());
		hooker.WatchRawInput(m_hWnd);
		SetTimer(m_hWnd, 6, 2000, NULL); // перехват не отключён Windows? (Hooker::Watch)

		MSG msg;
		while (GetMessage(&msg, NULL, 0, 0) > 0) {
			if (msg.message == WM_CLIPBOARDUPDATE) {
				Worker()->PostMsg([](auto w) {w->CliboardChanged(); });
			}
			else if (msg.message == WM_WTSSESSION_CHANGE) {
				LOG_ANY("WM_WTSSESSION_CHANGE {}", (int)msg.wParam);
				if (msg.wParam == WTS_SESSION_LOCK) {
					KeyHold::AbortAll();
					KeyHold::InvalidateCanHoldCache();
					hooker.ClearAllKeys();
				}
				else if (msg.wParam == WTS_SESSION_UNLOCK) {
					KeyHold::InvalidateCanHoldCache();
					hooker.ClearAllKeys();
				}
				if (msg.wParam == WTS_SESSION_UNLOCK || msg.wParam == WTS_CONSOLE_CONNECT || msg.wParam == WTS_REMOTE_CONNECT) {
					PostGuiMessage(WM_CapsLockNotif, 1, 0);
				}
			}
			else if (msg.message == WM_TIMER) {
				auto timerId = msg.wParam;
				if (timerId == 5) {
					IFW_LOG(KillTimer(m_hWnd, timerId));
					if (!session_notif_reg) {
						LOG_ANY("Register by timer");
						session_notif_reg = WTSRegisterSessionNotification(m_hWnd, 0);
						IFW_LOG(session_notif_reg);
					}
				}
				else if (timerId == KeyHold::kTimer) {
					KeyHold::Tick();
				}
				else if (timerId == 6) {
					hooker.Watch();
				}
				else if (timerId == Hooker::kTimerRemote) {
					IFW_LOG(KillTimer(m_hWnd, timerId));
					hooker.RemoteFront();
				}
			}else if (msg.message == WM_INPUT) {
				Hooker::OnRawKey(msg.time);
				DefWindowProcW(msg.hwnd, msg.message, msg.wParam, msg.lParam); // Raw Input убирает за собой
			}else if (msg.message == KeyHold::WM_Release) {
				KeyHold::OnRelease((unsigned)msg.wParam, msg.lParam == 1);
			}else if (msg.message == KeyHold::WM_Next) {
				KeyHold::OnNext();
			}else if(msg.message == WM_ClearWordsBuffer){
				LOG_ANY("get clear request");
				Worker()->PostMsg(Message_ClearWorlds{});
			}
		}

		if (session_notif_reg) {
			IFW_LOG(WTSUnRegisterSessionNotification(m_hWnd));
		}
	}

public:

    CoreWorker() {
        core_work = std::thread(std::bind(&CoreWorker::StartMonitor, this));
    }

    void Stop() {
		if (HWND h = m_hWnd.exchange(nullptr)) {
			PostMessageW(h, WM_QUIT, 0, 0);
		}
		if (core_work.joinable())
			core_work.join();
    }

    ~CoreWorker() {
		Stop();
    }
};
