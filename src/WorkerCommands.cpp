#include "WorkerInternal.h"
#include "ParseSnippet.h"

using namespace WorkerDetail;

namespace {
void ProcessSnippet(const string& s) {
    if (s.empty())
        return;
    auto parts = ParseSnippet(s);
    InputSender is;
    for (const auto& it : parts) {
        // VK_CODE
        if (it.inBrackets) {
            for (const auto& hk_string : StrUtils::Split(it.text, ',')) {
                auto hk = CHotKey::FromString(hk_string);
                is.AddPressVk(hk);
            }
            continue;
        }

        // UNICODE
        auto str = StrUtils::Convert(it.text);
        for (auto c : str) {
            is.AddUnicodePress(c);
        }
    }
    is.Send();
}
}  // namespace

TStatus WorkerImplement::RunProcess(HotKeyType hk, bool after_wait) {
    GETCONF;

    int i = hk;
    ResetFlag(i, hk_RunProgram_flag);
    if (i >= cfg->run_programs.size()) {
        return SW_ERR_UNKNOWN;
    }
    const auto& it = cfg->run_programs[i];

    if (!it.enabled) {
        RETURN_SUCCESS;
    }

    if (it.delay > 0 && !after_wait) {
        Worker()->PostMsg([hk](auto p) { p->RunProcess(hk, true); }, it.delay);
        RETURN_SUCCESS;
    }

    if (it.type == CommandType::Snippet) {
        ProcessSnippet(it.cmd);
        RETURN_SUCCESS;
    }

    auto wpath = StrUtils::Convert(it.cmd);
    auto wargs = StrUtils::Convert(it.args);

    PathUtils::NormalizeDelims(wpath);

    LOG_ANY(L"run program {} {}", wpath.c_str(), wargs.c_str());

    procstart::CreateProcessParm parm;
    parm.sExe = wpath.c_str();
    parm.sCmd = wargs.c_str();

    // Всегда с правами пользователя: движок от администратора запускает через Проводник (procstart, SW_ADMIN_OFF), не
    // передавая свои права. Иначе любая программа пользователя вписала бы команду в FluentSwitcher.json и через
    // SimpleSwitcher.RunCommand получила бы запуск от администратора без вопроса Windows (ревью 11.10.2026). Нет
    // Проводника - команда не выполняется, от администратора её не запускаем. Поле elevated окно не показывает.
    parm.admin = TSWAdmin::SW_ADMIN_OFF;

    parm.mode = procstart::SW_CREATEPROC_SHELLEXE;
    CAutoHandle hProc;
    IFS_RET(procstart::SwCreateProcess(parm, hProc));

    RETURN_SUCCESS;
}

