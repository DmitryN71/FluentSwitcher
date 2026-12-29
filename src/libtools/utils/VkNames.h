#pragma once

#include "../../shared/VkNames.h"

using TKeyCode = WORD;

enum {
#ifdef _WIN32
	VKE_1 = 0x31,
	VKE_2 = 0x32,
	VKE_3 = 0x33,
	VKE_V = 0x56,
	VKE_C = 67,
	VKE_BREAK = VK_PAUSE,
	VKE_ALT = VK_MENU,
	VKE_CapsLock = VK_CAPITAL,
	VKE_F24 = VK_F24,
#endif

	VKE_MAX = 2048,
	VKE_WIN = SharedVk::kWin,
};

namespace _internal {
	class HotKeyNames {
		UStr vkMap[VKE_MAX] = { 0 };

		std::map < const char*, TKeyCode, decltype([](const char* a, const char* b) {
			return _stricmp(a, b) < 0;
			}) > mapCode;

		void Set(TKeyCode k, UStr s) {
			if (k >= std::ssize(vkMap)) {
				LOG_WARN(L"can't set code");
				return;
			}
			vkMap[k] = s;
			mapCode[s] = k;
		}
	public:
		HotKeyNames() {
			for (unsigned vk = 0; vk < VKE_MAX; ++vk) {
				if (const char* name = SharedVk::KnownName(vk)) {
					// Keep VK_PRINT -> "PrintScreen" as canonical reverse mapping (VK_SNAPSHOT shares the name).
					if (vk == VK_SNAPSHOT) {
						vkMap[vk] = name;
					}
					else {
						Set((TKeyCode)vk, name);
					}
				}
			}
		}

		static HotKeyNames& Global() {
			static HotKeyNames hkNames;
			return hkNames;
		}

	public: UStr GetName(TKeyCode k) {
		if (k >= std::ssize(vkMap))	return nullptr;
		return vkMap[k];
	}
	TKeyCode GetCode(UStr s) { // need lower
		if (!s)	return 0;

		auto it = mapCode.find(s);
		if (it != mapCode.end())
			return it->second;

		return 0;
	}

	};
}
