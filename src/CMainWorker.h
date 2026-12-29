#pragma once

#include "KeysStruct.h"
#include "Settings.h"
#include "globals.h"

struct Message_KeyType {
	TKeyCode   vkCode = 0;
	TScanCode_Ext scan_ext;
	CHotKey cur_hotKey;
	bool is_caps = false;
	bool hold = false; // пробел, после которого хук придерживает нажатия: решить про ДВе ЗАглавные и отпустить
	bool held_end = false; // Enter / Tab, придержанный хуком до исправления слова: только исправить (сама клавиша придёт потом)
	bool early = false; // буква посреди слова (с hold): решить про автопереключение, не дожидаясь конца слова, и отпустить
	bool sign = false;  // клавиша, которая в другой раскладке может быть знаком после слова ("ю" - точка, "&" - "?"), с hold:
	                    // проверить слово, как в его конце (WorkerImplement::AutoSwitchAtSign)
	unsigned holdId = 0; // номер придержки (hold, held_end): исправлять, только пока она держится (KeyHold::Allowed)
};

struct Message_Hotkey {
	CHotKey hotkey;
	HotKeyType hk = hk_NULL;
	ULONGLONG delayed_from = 0;
	vector<TKeyCode> cur_keys_down; // все текущие нажатые.
	unsigned holdId = 0; // нажато, пока шли придержанные: придержка держится, пока сочетание не сделано (KeyHold.h)
	bool IsEmpty() const { return hk == hk_NULL; }
};

struct Message_ChangeForeg {
	HWND hwnd = 0;
};

struct Message_ClearWorlds {
	bool click = false; // щелчок мышью: курсор мог переехать в середину текста (автопереключение, AutoSwitch.h)
};
struct Message_Quit {};

class WorkerImplement;
using Message_Func = std::move_only_function<void(WorkerImplement*)>; // все захваченное должно быть копией.

using Message_Variant = std::variant< Message_KeyType, Message_Hotkey, Message_ClearWorlds, Message_Func, Message_ChangeForeg, Message_Quit >;

class CMainWorker {

	std::unique_ptr<WorkerImplement> worker_impl;
	MultiThreadQueue<Message_Variant> m_queue;
	std::thread m_thread;

	void WorkerInt();

	void StopAndWait() {
		m_queue.PostMsg(Message_Quit{});
		if (m_thread.joinable())
			m_thread.join();
	}

	//void ReStart() {
	//	StopAndWait();
	//	m_queue.Reinitialize();
	//	m_thread = std::thread(std::bind(&CMainWorker::WorkerInt, this));
	//}

public:
	WorkerImplement* WorkerImpl() { return worker_impl.get(); }

	void Init();

	// Конструктор и деструктор - в CMainWorker.cpp: там WorkerImplement уже полный тип (unique_ptr удаляет его; MSVC
	// 14.52 требует полный тип уже в заголовке, если они здесь).
	CMainWorker();
	~CMainWorker();


	void PostMsg(auto&& msg, int delay = 0) {
		m_queue.PostMsg(std::move(msg), delay);
	}

	static CMainWorker& Inst() {
		static CMainWorker inst;
		return inst;
	}

};

inline CMainWorker* Worker() { return &CMainWorker::Inst(); }
inline WorkerImplement* WorkerImpl() { return Worker()->WorkerImpl(); }
