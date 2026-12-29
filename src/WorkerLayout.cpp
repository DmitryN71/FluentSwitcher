#include "WorkerInternal.h"

using namespace WorkerDetail;

HKL WorkerImplement::getNextLang() {
    HKL result = (HKL)HKL_NEXT;

    GETCONF;

    // если все enabled - то обычная циклическая смена
    if (cfg->layouts_info.AllLayoutEnabled()) {
        return result;
    }

    auto lay = CurLay();
    if (lay == 0) {
        LOG_WARN(L"___ NOT FOUND CUR LAY");
        return result;
    }

    lay = cfg->layouts_info.NextEnabledLayout(lay);
    if (lay == 0) {
        LOG_WARN(L"___ NOT FOUND NEXT LAY");
    }

    return lay;
};

bool WorkerImplement::SwitchLangByEmulate(HKL lay) {
    GETCONF;

    CHotKey altshift = cfg->win_hotkey_cycle_lang;
    bool switch_until = false;

    if ((size_t)lay != HKL_NEXT) {
        auto info = cfg->layouts_info.GetLayoutInfo(lay);
        if (info != nullptr && !info->win_hotkey.IsEmpty()) {
            altshift = info->win_hotkey;
        } else {
            if (topWndInfo2.lay == lay) {  // на верх пока не выносим проверку, так как нет 100% гарантии в корректности
                                           // определения тек. раскладки, пока тестим.
                return true;
            }
            if (cfg->layouts_info.info.size() != 2)
                switch_until = true;
        }
    }

    if (altshift.IsEmpty()) {
        LOG_WARN(L"hot key not setup. skip switch");
        return false;
    }

    LOG_ANY("Emulate with {}", LogHotKey(altshift));

    const HKL before = GetKeyboardLayout(topWndInfo2.threadid_default);
    InputSender::SendHotKey(altshift);

    // Сменилась ли: Windows переключает не всяким сочетанием (правый Ctrl - нет), тогда SetNewLay ставит обычным способом.
    // Ждём с запасом: сочетание, дошедшее до медленного приложения уже после того способа, увело бы раскладку дальше.
    const ULONGLONG noSwitchMs = 150;
    if (!switch_until) {
        return before == 0 || (size_t)lay == HKL_NEXT || WaitOtherLay(before, 0, noSwitchMs) != 0;
    }
    auto cur = topWndInfo2.lay;
    for (int i = 0; i < std::ssize(cfg->layouts_info.info) - 1; i++) {
        if (i > 0)
            InputSender::SendHotKey(altshift);
        auto next = WaitOtherLay(cur, 0, i == 0 ? noSwitchMs : 40);
        if (next == 0) {
            LOG_WARN(L"cant't wait in emulate");
            return i > 0;  // сочетание переключает, это приложение медлит
        }
        if (next == lay) {
            LOG_ANY("ok. found lay");
            return true;
        }
        LOG_ANY("skip lay={}", (void*)next);
        cur = next;
    }
    LOG_WARN("not found needed lay!");
    return false;
}

TStatus WorkerImplement::AnalizeTopWnd() {
    CheckCurLay();

    IFS_LOG(Utils::GetProcLowerNameByPid(topWndInfo2.pid_top, m_sTopProcPath, m_sTopProcName));

    LOG_ANY(L"AnalizeTopWnd pid_top={}, pid_default={}, lay={:x} prg={}", topWndInfo2.pid_top, topWndInfo2.pid_default,
            (ULONGLONG)topWndInfo2.lay, LogPlain(m_sTopProcName));

    RETURN_SUCCESS;
}

TStatus WorkerImplement::FixCtrlAlt(CHotKey key) {
    IFS_RET(AnalizeTopWnd());

    GETCONF;

    auto lay = cfg->fixRAlt_lay_;
    auto curLay = CurLay();

    HKL temp = 0;
    bool just_send = false;

    if (cfg->layouts_info.GetLayoutInfo(lay) == nullptr) {
        auto str = std::format(L"{:x}", (size_t)lay);
        // const TChar* s = L"00000409";
        LOG_ANY(L"load temp layout {}", LogPlain(str));
        temp = LoadKeyboardLayout(str.c_str(), KLF_ACTIVATE);
        IFW_LOG(temp != NULL);

        if (temp == 0) {
            // не получится...
            just_send = true;
        } else {
            Utils::SetLayPost(topWndInfo2.hwnd_default, temp);
        }

    } else {
        SetNewLay(lay);
    }

    WaitOtherLay(curLay);

    // отправляем
    InputSender::SendHotKey(key);

    if (!just_send) {
        // переключаемся обратно.
        Sleep(200);
        SetNewLay(curLay);
    }

    if (temp != 0) {
        LOG_ANY(L"unload temp layout");
        IFW_LOG(UnloadKeyboardLayout(temp));
    }

    RETURN_SUCCESS;
}
