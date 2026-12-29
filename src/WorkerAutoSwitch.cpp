#include "WorkerInternal.h"
#include "AutoSwitch.h"
#include "AutoSwitchEngine.h"
#include "WordStart.h"

#include <fstream>

using namespace WorkerDetail;

namespace {
// Текст клавиш набранного [begin, end) в раскладке lay; клавиша - не один знак - пусто.
std::wstring TailText(const CycleRevertList& list, size_t begin, size_t end, HKL lay) {
    std::wstring text;
    for (size_t i = begin; i < end; i++) {
        const auto& k = list.KeyAt(i);
        auto c = InputSender::KeyText(k, lay, k.is_caps);
        if (c.size() != 1) return {};
        text += c;
    }
    return text;
}

// Контекст слова tail[0] (AutoSwitch::ContextOf) - по слову перед ним; lay - раскладка, в которой набрано слово.
AutoSwitch::Context ContextBefore(const CycleRevertList& list, const std::vector<CycleRevertList::TailWord>& tail,
                                  bool fixedBefore, const CycleRevertList::TailWord& fixedWord, HKL lay) {
    using AutoSwitch::Context;
    auto fromWord = [&](const CycleRevertList::TailWord& prev, bool fixed) -> Context {
        if (prev.begin >= prev.end) return fixed ? Context::Same : Context::Start;
        if ((fixed ? list.LayAt(prev.end - 1) : prev.lay) != lay) return Context::Start; // сменили раскладку руками
        const std::wstring text = TailText(list, prev.begin, prev.end, lay);
        if (text.empty()) return fixed ? Context::Same : Context::Unknown;
        if (AutoSwitch::EndsSentence(text)) return Context::Start;
        if (prev.lay != lay) return Context::Same; // смешанная раскладка (переведён хвост после дефиса)
        const std::wstring lang = Utils::GetNameForHKL_simple(lay);
        return AutoSwitch::ContextOf(
            text, lang, [&](const std::wstring& w) { return WordStart::CheckWord(w, lang); }, true);
    };
    if (tail.size() < 2) return fixedBefore ? fromWord(fixedWord, true) : Context::Start;
    return fromWord(tail[1], false);
}

// Клавиша - "\" во всех включённых раскладках (буфер считает её границей слова): после неё - сокращение шаблона
// ("\рекв" в FluentClipper), путь, команда - не наше слово (AfterBackslash, RetroBegin; KeyHold.h - то же в хуке).
bool IsBackslashKey(const TKeyBaseInfo& key) {
    bool any = false;
    for (HKL l : conf_get_unsafe()->layouts_info.EnabledLayouts()) {
        if (InputSender::KeyText(key, l, false) != L"\\") return false;
        any = true;
    }
    return any;
}

std::vector<AutoSwitch::RetroWord> BuildRetroWords(const CycleRevertList& list,
                                                   const std::vector<CycleRevertList::TailWord>& tail, bool fixedBefore,
                                                   const CycleRevertList::TailWord& fixedWord, HKL lay, HKL other) {
    std::vector<AutoSwitch::RetroWord> words;
    if (tail.empty()) return words;
    bool currentCaps = false;
    for (size_t k = tail[0].begin; k < tail[0].end; k++) currentCaps = currentCaps || list.KeyAt(k).is_caps;
    for (size_t i = 1; i < tail.size(); i++) {
        const auto& word = tail[i];
        AutoSwitch::RetroWord w{ TailText(list, word.begin, word.end, lay), TailText(list, word.begin, word.end, other) };
        bool caps = false;
        for (size_t k = word.begin; k < word.end; k++) caps = caps || list.KeyAt(k).is_caps;
        w.sameLayout = word.lay == lay && (!caps || currentCaps) && !w.typed.empty() && !w.there.empty();
        w.capsLock = caps && currentCaps;
        w.fixedAfter = fixedBefore && i + 1 == tail.size();
        if (w.fixedAfter && fixedWord.begin < fixedWord.end && list.LayAt(fixedWord.end - 1) == lay)
            w.sentenceBefore = AutoSwitch::BreaksDesignation(TailText(list, fixedWord.begin, fixedWord.end, lay));
        if (word.begin > 0 && IsBackslashKey(list.KeyAt(word.begin - 1))) w.sameLayout = false;
        words.push_back(w);
        if (!w.sameLayout) break;
    }
    return words;
}

// Слово tail[0] переключается из lay в other: с какой клавиши переводить вместе с короткими словами перед ним
// (AutoSwitch::Retro, до трёх слов, подряд); tail[0].begin - только само слово. Слово сразу после "\" - не наше: на
// нём (и дальше назад) - стоп ("\ns ghbdtn" - не "\ты привет"; ревью 25.10.2026).
size_t RetroBegin(const CycleRevertList& list, const std::vector<CycleRevertList::TailWord>& tail, bool fixedBefore,
                  const CycleRevertList::TailWord& fixedWord, HKL lay, HKL other,
                  const std::vector<std::wstring>& exceptions, size_t selfLetters = 4, bool log = true) {
    if (tail.empty()) return list.Size();
    const std::wstring lang = Utils::GetNameForHKL_simple(lay), otherLang = Utils::GetNameForHKL_simple(other);
    const auto words = BuildRetroWords(list, tail, fixedBefore, fixedWord, lay, other);
    const size_t count = AutoSwitch::RetroCount(
        words, lang, otherLang, exceptions, [&](const std::wstring& w) { return WordStart::CheckWord(w, lang); },
        selfLetters);
    if (count && log) LOG_ANY(L"autoswitch: and {} words before it", count);
    return count ? tail[count].begin : tail[0].begin;
}
}

// [begin, middle) - обратно в first, как набрано (Shift - набранный: "I will" после i - I возвращается "ш will", а не
// "Ш will"; ревью 25.10.2026), остальное - в rest, как на экране.
void WorkerImplement::RetypeTail(size_t begin, size_t middle, HKL first, HKL rest) {
    TKeyRevert a, b;
    for (size_t i = begin; i < middle && i < m_cycleList.Size(); i++) a.push_back(m_cycleList.TypedAt(i));
    for (size_t i = middle; i < m_cycleList.Size(); i++) b.push_back(m_cycleList.KeyAt(i));
    if (a.empty() && b.empty()) return;
    const int delay = RetypeDelay();
    m_twoCaps = {}; // слово перепечатано заново - отменять прежнее исправление уже нечего
    TextFixed();
    SettleBeforeErase();
    LiftHeldMods();
    const auto stop = CaretStop();
    InputSender::SendVkKeyPaced(VK_BACK, (int)(a.size() + b.size()), delay, stop);
    PauseAfterErase(); // новый Блокнот теряет первую букву, если она приходит сразу за стиранием
    InputSender::SendKeysAsText(a, first, m_is_last_caps, delay, stop, true);
    InputSender::SendKeysAsText(b, rest, m_is_last_caps, delay, stop, true);
    if (stop()) LOG_ANY("retype stopped: the caret moved");
    m_cycleList.SetShiftFrom(begin, a);
    m_cycleList.SetLayFrom(begin, first);
    m_cycleList.SetLayFrom(middle, rest);
    m_cycleList.SetSeparateLast();
}

// Дмитрий, 22.10.2026: сокращения его шаблонов в FluentClipper начинаются с "\", и "\htrd" на последней букве становилось
// "\рекв" ("рекв" - начало "реквизит"): черта одинакова в раскладках, буфер считает её границей слова, а слово после неё -
// обычным. Последнюю букву FluentClipper не получал (её держал хук, вместо неё напечатано своё) - шаблон не раскрывался.
bool WorkerImplement::AfterBackslash(size_t wordBegin) const {
    return wordBegin > 0 && wordBegin <= m_cycleList.Size() && IsBackslashKey(m_cycleList.KeyAt(wordBegin - 1));
}

bool WorkerImplement::ByHandAfterOurs(const std::wstring& typed, bool partial) const {
    if (!m_autoWord.lay || topWndInfo2.lay == m_autoWord.lay || !m_lastAutoSwitch ||
        GetTickCount64() - m_lastAutoSwitch >= 30000 || m_lastSwitchedTyped.empty())
        return false;
    const std::wstring now = AutoSwitch::Lower(AutoSwitch::Letters(typed).core);
    if (now.empty()) return false;
    if (now == m_lastSwitchedTyped) return true;
    // Переключённое посреди слова - его начало: набирают дальше; посреди слова сейчас - набрано начало того.
    return (m_lastSwitchedEarly && now.starts_with(m_lastSwitchedTyped)) ||
        (partial && m_lastSwitchedTyped.starts_with(now));
}

// Слова перепечатываемого с двумя заглавными в начале ("ЕРу еуые" - "THe test", "ЕРуку" - "THere": Shift отпустили
// поздно) - по правилу "ДВух ЗАглавных": вторая буква строчная (так же FixText при "Исправить последнее слово";
// автопереключение переводит слово раньше, чем его увидело бы правило). Латинское слово из трёх букв, которого нет в
// частых (TwoCaps::Matches), - ещё и по словарю: исправляем, если словарь знает его так ("Oxo"), а с двумя заглавными
// нет (PCs, IDs, IPs словарь знает так и есть). Встроенные исключения - и здесь.
// Буфер слов потом - как на экране (ProcessRevert, bufferBegin): иначе правило на конце слова исправило бы его ещё раз.
void WorkerImplement::TwoCapsInKeys(TKeyRevert& keys, HKL to) {
    if (!conf_get_unsafe()->two_caps) return;
    const auto exceptions = TwoCapsExceptions();
    const std::wstring lang = Utils::GetNameForHKL_simple(to);
    std::optional<bool> codeEditor; // латинские имена там не трогаем (как в FixTwoCaps)
    for (size_t i = 0; i < keys.size();) {
        const size_t b = i;
        std::wstring w;
        for (; i < keys.size(); i++) {
            const auto c = InputSender::KeyText(keys[i], to, keys[i].is_caps);
            if (c.size() != 1 || !TwoCaps::IsLetter(c[0])) break;
            w += c;
        }
        if (i == b) {
            i++;
            continue;
        }
        if (TwoCaps::ScriptOf(w[0]) == TwoCaps::Script::Latin) {
            if (!codeEditor) codeEditor = IsCodeEditor();
            if (*codeEditor) continue;
        }
        bool fix = TwoCaps::Matches(w, exceptions);
        if (!fix && w.size() == 3 && TwoCaps::IsUpper(w[0]) && TwoCaps::IsUpper(w[1]) && TwoCaps::IsLower(w[2]) &&
            !TwoCaps::Excepted(w, exceptions)) {
            std::wstring one = w;
            one[1] = TwoCaps::ToLower(one[1]);
            fix = SpellCheck::Check(w, lang, true) == SpellCheck::Result::NotWord &&
                SpellCheck::Check(one, lang, true) == SpellCheck::Result::Word;
        }
        if (fix) {
            LOG_ANY(L"autoswitch: two capitals in {}", w);
            keys[b + 1].is_shift = false;
        }
    }
}

bool WorkerImplement::SwitchTail(size_t begin, HKL to, bool wordEnded) {
    TKeyRevert list = m_cycleList.KeysFrom(begin);
    if (list.empty()) return false;
    TwoCapsInKeys(list, to);
    m_twoCaps = {}; // слово перепечатано заново - отменять прежнее исправление уже нечего
    TextFixed();
    IFS_LOG(ProcessRevert({ .keylist = std::move(list), .lay = to,
                            .flags = SW_CLIENT_PUTTEXT | SW_CLIENT_SetLang | SW_CLIENT_BACKSPACE, .bufferBegin = begin }));
    // Щелчок или другое окно посреди перепечатки: её бросили (ProcessRevert) - не записывать как переключение.
    if (CaretStop()()) {
        LOG_ANY("autoswitch: the retyping was stopped, not counted");
        return false;
    }
    m_cycleList.SetLayFrom(begin, to);
    if (wordEnded) m_cycleList.SetSeparateLast();
    AutoLayoutIsOurs();
    return true;
}

// Число с точками и запятыми, набранными клавишами-буквами ("1ю5ю3", AutoSwitch::NumberFix): напечатать знаками
// раскладки as, раскладку не трогать - пишут на своём языке, промахнулись только точкой (форум, Maz, 11.10.2026).
bool WorkerImplement::FixNumberSigns(size_t begin, HKL as) {
    TKeyRevert list = m_cycleList.KeysFrom(begin);
    if (list.empty()) return false;
    TextFixed();
    IFS_LOG(ProcessRevert({ .keylist = std::move(list), .lay = as, .flags = SW_CLIENT_PUTTEXT | SW_CLIENT_BACKSPACE,
                            .bufferBegin = begin }));
    if (CaretStop()()) {
        LOG_ANY("autoswitch: the retyping was stopped");
        return false;
    }
    m_cycleList.SetLayFrom(begin, as); // на экране - знаки той раскладки: исправлять вручную - от них
    m_cycleList.SetSeparateLast();
    return true;
}

bool WorkerImplement::AutoSwitchLastWord(bool afterSpace, bool atSign) {
    GETCONF;
    if (!cfg->autoswitch || !KeyHold::Allowed(m_holdId)) return false;
    auto keys = afterSpace ? m_cycleList.LastWordKeys() : m_cycleList.TrailingWordKeys();
    if (keys.empty()) return false;
    // record - запомнить слово и причину для журнала и меню трея (не пароль).
    auto no = [this, &keys](const char* why, bool record = true) {
        LOG_ANY("autoswitch: no, {}", why);
        if (record) {
            std::wstring text;
            for (auto* key : keys) text += InputSender::KeyText(*key, CurLay(), key->is_caps);
            m_autoNo = { text, why };
            if (!text.empty()) PostLastWord(text, {}, why, false);
        }
        return false;
    };
    if (cfg->IsSkipProgramTop(true) || IsPasswordFocus() || ConsoleBlocked() || cfg->IsAutoSwitchOffTop()) {
        m_backtrack.OnWindowOrClick();
        return no("a password, a console or an excluded program", false);
    }
    if (CheckBacktrackCommit(afterSpace)) return false;
    if (m_autoWord.backspace) return no("Backspace past the word or in what was switched in it");
    if (m_autoWord.undone) return no("fixed or switched back by hand in this word");
    CheckCurLay();
    const HKL lay = CurLay();
    if (m_cycleList.WordLay(afterSpace) != lay) return no("the layout was switched in this word");
    const std::wstring lang = Utils::GetNameForHKL_simple(lay);
    // С CapsLock - как на экране, ПРОПИСНЫМИ: такое слово - от четырёх букв (AutoSwitch::CapsWord), короче - аббревиатура.
    std::wstring typed;
    for (auto* key : keys) {
        auto c = InputSender::KeyText(*key, lay, key->is_caps);
        if (c.size() != 1) return no("a key that is not one letter");
        typed += c;
    }
    if (ByHandAfterOurs(typed, false)) return no("typed again after the layout was switched back by hand");
    if (AfterBackslash(m_cycleList.Size() - keys.size() - (afterSpace ? 1 : 0)))
        return no("after a backslash: a template, a path or a command");
    const auto exceptions = AutoSwitchExceptions();
    const auto forced = AutoSwitchForced();
    // Слово перед этим - контекст коротких слов (AutoSwitch.h); слова перед ним - их переводят вместе с этим.
    bool fixedBefore = false;
    CycleRevertList::TailWord fixedWord;
    const auto tail = m_cycleList.TailWords(afterSpace, 6, &fixedBefore, &fixedWord);
    const size_t total = m_cycleList.Size();
    const size_t wordBegin = tail.empty() ? total - keys.size() - (afterSpace ? 1 : 0) : tail[0].begin;
    const size_t wordEnd = wordBegin + keys.size();

    std::vector<HKL> candidateHkls;
    std::vector<AutoSwitch::CandidateLayout> candidates;
    for (HKL other : cfg->layouts_info.EnabledLayouts()) {
        if (other == lay) continue;
        std::wstring there;
        for (auto* key : keys) {
            auto c = InputSender::KeyText(*key, other, key->is_caps);
            if (c.size() != 1) {
                there.clear();
                break;
            }
            there += c;
        }
        if (there.empty()) continue;
        candidateHkls.push_back(other);
        candidates.push_back({ Utils::GetNameForHKL_simple(other), std::move(there), {} });
    }

    AutoSwitch::WordContext ctx;
    ctx.minLetters = 2;
    ctx.movedAfterClick = m_autoWord.moved;
    ctx.atSign = atSign;
    ctx.prevHas2Letters = tail.size() >= 2 &&
        AutoSwitch::Letters(TailText(m_cycleList, tail[1].begin, tail[1].end, lay)).core.size() >= 2;
    if (tail.size() >= 2 && tail[1].lay == lay)
        ctx.prevTypedSameLayout = TailText(m_cycleList, tail[1].begin, tail[1].end, lay);
    else if (tail.size() < 2 && fixedBefore && fixedWord.begin < fixedWord.end &&
             m_cycleList.LayAt(fixedWord.end - 1) == lay)
        ctx.prevTypedSameLayout = TailText(m_cycleList, fixedWord.begin, fixedWord.end, lay);
    ctx.lazyBoundary = [&]() -> int {
        if (m_autoWord.boundary != -1) return m_autoWord.boundary;
        const int b = StartedAfterBoundary(typed);
        LOG_ANY(L"autoswitch: {} after a click or arrows, before it in the field: {}", typed,
                b == 1 ? L"not a letter" : b == 0 ? L"a letter" : L"unknown");
        return b;
    };
    ctx.lazyPrevContext = [&]() { return ContextBefore(m_cycleList, tail, fixedBefore, fixedWord, lay); };
    ctx.lazyRetroWords = [&](size_t idx) {
        return BuildRetroWords(m_cycleList, tail, fixedBefore, fixedWord, lay, candidateHkls[idx]);
    };

    const AutoSwitch::DefaultDictionaryProvider dict;
    const auto decision = AutoSwitch::DecideEndOfWord(typed, lang, candidates, ctx, exceptions, forced, dict);

    if (decision.kind == AutoSwitch::SwitchKind::None) {
        if (decision.reason) {
            LOG_ANY(L"autoswitch: {}: no, {}", typed, LogPlain(std::wstring(decision.reason, decision.reason + strlen(decision.reason))));
            m_autoNo = { typed, decision.reason };
            if (!atSign) PostLastWord(typed, {}, decision.reason, false);
        }
        if (!atSign && !candidates.empty() && keys.size() >= 2 &&
            !(m_autoSwitched.early && m_autoSwitched.ends == m_wordEnds)) {
            std::vector<BacktrackLearner::ConversionCandidate> convs;
            convs.reserve(candidates.size());
            for (size_t i = 0; i < candidates.size(); ++i)
                convs.push_back({ (BacktrackLearner::LayoutId)candidateHkls[i], candidates[i].langTag, candidates[i].converted });
            m_backtrack.OnWordMissed(typed, (BacktrackLearner::LayoutId)lay, lang, std::move(convs), GetTickCount64());
        }
        if (!atSign && !(m_autoSwitched.early && m_autoSwitched.ends == m_wordEnds)) {
            m_lastAutoSwitch = 0;
            m_lastSwitchedTyped.clear();
            m_lastSwitchedEarly = false;
        }
        return false;
    }

    const HKL other = candidateHkls[decision.targetIndex];
    const std::wstring& there = candidates[decision.targetIndex].converted;

    if (decision.kind == AutoSwitch::SwitchKind::NumberFix) {
        if (IsPasswordUia()) return no("a password field", false);
        if (!KeyHold::Claim(m_holdId)) return no("too late: the keys went on", false);
        KeyHold::Claimed claimed{ m_holdId };
        const size_t keep = decision.sliceBegin;
        LOG_ANY(L"autoswitch: {} -> {}: a number, its signs only (keeping {}), the layout stays", typed, there, keep);
        m_autoNo = {};
        if (FixNumberSigns(wordBegin + keep, other)) {
            const std::wstring fixed = typed.substr(0, keep) + there.substr(keep);
            Journal("switched", typed, fixed, "a number: its signs only, the layout stays");
            PostLastWord(typed, fixed, {}, true);
        }
        return true;
    }

    if (decision.kind == AutoSwitch::SwitchKind::HyphenHead) {
        if (IsPasswordUia()) return no("a password field", false);
        if (!KeyHold::Claim(m_holdId)) return no("too late: the keys went on", false);
        KeyHold::Claimed claimed{ m_holdId };
        const size_t headEnd = decision.sliceEnd;
        const std::wstring from = TailText(m_cycleList, wordBegin, wordBegin + headEnd, lay);
        LOG_ANY(L"autoswitch: {} -> the part before the hyphen, {}", typed, there.substr(0, headEnd));
        m_autoNo = {};
        RetypeTail(wordBegin, wordBegin + headEnd, other, lay);
        if (!CaretStop()()) {
            const std::wstring to = TailText(m_cycleList, wordBegin, wordBegin + headEnd, other);
            m_autoSwitched = { .word = AutoSwitch::Lower(AutoSwitch::Letters(from).core), .at = GetTickCount64(),
                               .size = m_cycleList.Size(), .typed = from, .there = to, .wordTyped = from,
                               .wordThere = to, .from = lay, .to = lay, .span = total - wordBegin,
                               .retro = headEnd, .pair = true, .total = m_cycleList.Total(),
                               .changes = m_cycleList.Changes() };
            RememberSwitch(from, to);
            Journal("switched", from, to, "the part before a hyphen");
            PostLastWord(from, to, {}, true);
        }
        return true;
    }

    if (decision.kind == AutoSwitch::SwitchKind::HyphenTail) {
        if (IsPasswordUia()) return no("a password field", false);
        if (!KeyHold::Claim(m_holdId)) return no("too late: the keys went on", false);
        KeyHold::Claimed claimed{ m_holdId };
        const size_t tailAt = decision.sliceBegin;
        const size_t first = wordBegin + tailAt;
        const std::wstring from = TailText(m_cycleList, first, wordEnd, lay);
        LOG_ANY(L"autoswitch: {} -> the part after the hyphen, {}", typed, there.substr(tailAt));
        m_autoNo = {};
        if (!SwitchTail(first, other, true)) return true;
        const std::wstring to = TailText(m_cycleList, first, wordEnd, other);
        m_autoSwitched = { .word = AutoSwitch::Lower(AutoSwitch::Letters(from).core), .at = GetTickCount64(),
                           .size = m_cycleList.Size(), .typed = from, .there = to, .wordTyped = from, .wordThere = to,
                           .from = lay, .to = other, .span = total - first, .total = m_cycleList.Total(),
                           .changes = m_cycleList.Changes() };
        m_lastAutoSwitch = GetTickCount64();
        m_lastSwitchedTyped = AutoSwitch::Lower(AutoSwitch::Letters(from).core);
        m_lastSwitchedEarly = false;
        RememberSwitch(from, to);
        Journal("switched", from, to, "the part after a hyphen");
        PostLastWord(from, to, {}, true);
        return true;
    }

    // WholeWord
    if (IsPasswordUia()) return no("a password field", false);
    if (!KeyHold::Claim(m_holdId)) return no("too late: the keys went on", false);
    KeyHold::Claimed claimed{ m_holdId };
    if (decision.retroCount) LOG_ANY(L"autoswitch: and {} words before it", decision.retroCount);
    const bool force = decision.isForced || decision.isAddress || decision.isKnownShort;
    LOG_ANY(L"autoswitch: {} -> {}{}", typed, there,
            !force ? (decision.foreignNote ? L" (" + StrUtils::Convert(std::string(decision.foreignNote)) + L")" : std::wstring())
            : decision.isAddress ? L" (an address)" : decision.isKnownShort ? L" (a known abbreviation)" : L" (switch always)");
    m_autoNo = {};
    const size_t begin = (!tail.empty() && decision.retroCount > 0 && decision.retroCount < tail.size())
        ? tail[decision.retroCount].begin : wordBegin;
    const size_t first = begin < wordBegin ? begin : wordBegin;
    auto trimmed = [](std::wstring s) {
        while (!s.empty() && s.back() == L' ') s.pop_back();
        return s;
    };
    const std::wstring from = TailText(m_cycleList, first, wordEnd, lay);
    const std::wstring retroFrom = trimmed(TailText(m_cycleList, first, wordBegin, lay));
    if (!SwitchTail(first, other, true)) return true;
    const std::wstring to = TailText(m_cycleList, first, wordEnd, other);
    const std::wstring retroTo = trimmed(TailText(m_cycleList, first, wordBegin, other));
    m_autoSwitched = { .word = AutoSwitch::Lower(AutoSwitch::Letters(typed).core), .at = GetTickCount64(),
                       .size = m_cycleList.Size(), .typed = from, .there = to, .wordTyped = typed,
                       .wordThere = TailText(m_cycleList, wordBegin, wordEnd, other), .retroTyped = retroFrom,
                       .retroThere = retroTo, .from = lay, .to = other, .span = total - first,
                       .retro = wordBegin - first, .pair = decision.isPair,
                       .total = m_cycleList.Total(), .changes = m_cycleList.Changes() };
    m_lastAutoSwitch = GetTickCount64();
    m_lastSwitchedTyped = AutoSwitch::Lower(AutoSwitch::Letters(typed).core);
    m_lastSwitchedEarly = false;
    RememberSwitch(typed, there);
    const bool forcedLock = decision.isForced ||
        !AutoSwitch::ForcedCoveredBy(typed, there, AutoSwitch::Lower(AutoSwitch::Letters(typed).core), forced).empty();
    m_backtrack.OnAutoSwitch(typed, TailText(m_cycleList, wordBegin, wordEnd, other),
                             (BacktrackLearner::LayoutId)lay, (BacktrackLearner::LayoutId)other,
                             lang, candidates[decision.targetIndex].langTag, false, forcedLock, GetTickCount64());
    Journal("switched", from, to, decision.foreignNote ? decision.foreignNote : "");
    PostLastWord(from, to, {}, true);
    return true;
}

bool WorkerImplement::AutoSwitchAtSign() {
    GETCONF;
    if (!cfg->autoswitch || !KeyHold::Allowed(m_holdId)) return false;
    // Знак, одинаковый во всех раскладках и не буква ни в одной (Shift+1 - "!", Shift+0 - ")"), буфер считает границей
    // слова, как пробел: слово перед ним - в конце, проверить как перед пробелом. Здесь оно искалось бы за знаком, где
    // ничего нет, а пробел после знака кончал уже пустое слово: "Щщзы!" после щелчка (посреди слова - буквой позже) не
    // проверялось вовсе (Дмитрий 07.10, журнал отладки).
    if (m_cycleList.EndsWithBoundary()) {
        LOG_ANY("autoswitch: a sign that ends a word in every layout: checked as at its end");
        return AutoSwitchLastWord(true);
    }
    auto keys = m_cycleList.TrailingWordKeys();
    if (keys.size() < 3) return false;
    CheckCurLay();
    const HKL lay = CurLay();
    if (m_cycleList.WordLay(false) != lay) return false;
    const auto& last = *keys.back();
    const std::wstring here = InputSender::KeyText(last, lay, last.is_caps);
    bool sign = false;
    for (HKL other : cfg->layouts_info.EnabledLayouts()) {
        if (other == lay) continue;
        const std::wstring there = InputSender::KeyText(last, other, last.is_caps);
        sign = sign || (there.size() == 1 && there != here && wcschr(L".,;:?!\"'", there[0]));
    }
    if (!sign) return false;
    std::wstring typed;
    for (auto* key : keys) typed += InputSender::KeyText(*key, lay, key->is_caps);
    // Набранное - слово или начало слова своего языка: оно, скорее, ещё пишется ("шаб" - "шаблон", хотя там "if,").
    // Для ПРОПИСНЫХ - как с заглавной ("РЕЕЗЖ" - "HTTP:": словарь Windows любые прописные считает словом).
    const std::wstring core = AutoSwitch::Letters(typed).core;
    if (core.size() < 2) return false;
    if (WordStart::TypedEvenCaps(core, Utils::GetNameForHKL_simple(lay))) {
        LOG_ANY(L"autoswitch: {} at a sign: a word or the beginning of one as typed", typed);
        return false;
    }
    LOG_ANY(L"autoswitch: {} at a sign that ends a word in the other layout: checked as at its end", typed);
    return AutoSwitchLastWord(false, true);
}

void WorkerImplement::AutoSwitchEarly() {
    GETCONF;
    // Посреди этого слова больше не решать: хук до конца слова пропускает буквы без задержки.
    auto never = [this](const char* why) {
        if (KeyHold::Allowed(m_holdId)) KeyHold::earlyDone = true; // запоздалый ответ - уже не об этом слове
        LOG_ANY("autoswitch early: not in this word, {}", why);
    };
    // Без "Не ждать конца слова" сюда приходит только слово "Переключать всегда", набранное целиком (KeyHold::ForcedPoint).
    if (!cfg->autoswitch || !KeyHold::Allowed(m_holdId)) return never("off or too late");
    if (cfg->IsSkipProgramTop(true) || IsPasswordFocus() || ConsoleBlocked() || cfg->IsAutoSwitchOffTop())
        return never("a password, a console or an excluded program");
    if (m_autoWord.backspace) return never("Backspace past the word or in what was switched in it");
    if (m_autoWord.undone) return never("fixed or switched back by hand in this word");
    CheckCurLay();
    const HKL lay = CurLay();
    if (m_cycleList.WordLay(false) != lay) return never("the layout was switched in this word");
    auto keys = m_cycleList.TrailingWordKeys();
    if (keys.empty()) return;
    std::wstring typed;
    for (auto* key : keys) {
        // С CapsLock - как на экране, ПРОПИСНЫМИ: такое слово - с пятой буквы (AutoSwitch::kCapsEarlyMin).
        auto c = InputSender::KeyText(*key, lay, key->is_caps);
        if (c.size() != 1) return never("a key that is not one letter");
        typed += c;
    }
    if (ByHandAfterOurs(typed, true)) return never("typed again after the layout was switched back by hand");
    if (AfterBackslash(m_cycleList.Size() - keys.size()))
        return never("after a backslash: a template, a path or a command");
    const auto exceptions = AutoSwitchExceptions();
    const auto forced = AutoSwitchForced();
    bool fixedBefore = false;
    CycleRevertList::TailWord fixedWord;
    const auto tail = m_cycleList.TailWords(false, 6, &fixedBefore, &fixedWord);
    // После щелчка или стрелок в том же окне могли дописывать середину слова: на букву позже - если только поле не
    // говорит, что перед словом пробел, начало строки или знак (Дмитрий 07.10: вернулся в окно, щёлкнул в пустое поле,
    // "Щщзы" - четыре буквы - не стало "Oops"). Поле спрашиваем, пока оно не ответит, ответ - на всё слово (и что оно не
    // скажет совсем).
    size_t minLetters = AutoSwitch::kEarlyMin;
    if (m_autoWord.moved) {
        if (m_autoWord.boundary == -1 && keys.size() <= AutoSwitch::kEarlyMin) {
            m_autoWord.boundary = StartedAfterBoundary(typed);
            LOG_ANY(L"autoswitch early: {} after a click or arrows, before it in the field: {}", typed, m_autoWord.boundary);
        }
        if (m_autoWord.boundary != 1) minLetters++;
    }
    const std::wstring lang = Utils::GetNameForHKL_simple(lay);
    std::vector<HKL> candidateHkls;
    std::vector<AutoSwitch::CandidateLayout> candidates;
    for (HKL other : cfg->layouts_info.EnabledLayouts()) {
        if (other == lay) continue;
        std::wstring there;
        for (auto* key : keys) {
            auto c = InputSender::KeyText(*key, other, key->is_caps);
            if (c.size() != 1) {
                there.clear();
                break;
            }
            there += c;
        }
        if (there.empty()) continue;
        candidateHkls.push_back(other);
        candidates.push_back({ Utils::GetNameForHKL_simple(other), std::move(there), {} });
    }

    AutoSwitch::WordContext ctx;
    ctx.earlyMinLetters = minLetters;
    ctx.earlyEnabled = cfg->autoswitch_early;
    if (tail.size() >= 2 && tail[1].lay == lay)
        ctx.prevTypedSameLayout = TailText(m_cycleList, tail[1].begin, tail[1].end, lay);
    else if (tail.size() < 2 && fixedBefore && fixedWord.begin < fixedWord.end &&
             m_cycleList.LayAt(fixedWord.end - 1) == lay)
        ctx.prevTypedSameLayout = TailText(m_cycleList, fixedWord.begin, fixedWord.end, lay);
    ctx.lazyRetroWords = [&](size_t idx) {
        return tail.empty() ? std::vector<AutoSwitch::RetroWord>{}
                            : BuildRetroWords(m_cycleList, tail, fixedBefore, fixedWord, lay, candidateHkls[idx]);
    };

    const AutoSwitch::DefaultDictionaryProvider dict;
    const auto decision = AutoSwitch::DecideMidWord(typed, lang, candidates, ctx, exceptions, forced, dict);
    if (decision.verdict != AutoSwitch::Early::Switch) {
        if (decision.verdict == AutoSwitch::Early::Never) never(decision.reason ? decision.reason : "nothing to switch to");
        return;
    }

    if (IsPasswordUia()) return never("a password field");
    if (!KeyHold::Claim(m_holdId)) return; // пока решали, придержку отпустили (3 с): пальцы печатают дальше
    KeyHold::Claimed claimed{ m_holdId };
    const HKL other = candidateHkls[decision.targetIndex];
    const std::wstring& there = candidates[decision.targetIndex].converted;
    LOG_ANY(L"autoswitch early: {} -> {}", typed, there);
    KeyHold::earlyDone = true;
    const size_t total = m_cycleList.Size(), wordBegin = tail.empty() ? total - keys.size() : tail[0].begin;
    const size_t begin = (!tail.empty() && decision.retroCount > 0 && decision.retroCount < tail.size())
        ? tail[decision.retroCount].begin : wordBegin;
    if (decision.retroCount) LOG_ANY(L"autoswitch: and {} words before it", decision.retroCount);
    const std::wstring more(1, kUnfinished);
    const std::wstring from = TailText(m_cycleList, begin, total, lay) + more;
    std::wstring retroFrom = TailText(m_cycleList, begin, wordBegin, lay);
    while (!retroFrom.empty() && retroFrom.back() == L' ') retroFrom.pop_back();
    if (!SwitchTail(begin, other, false)) return;
    const std::wstring to = TailText(m_cycleList, begin, total, other) + more;
    std::wstring retroTo = TailText(m_cycleList, begin, wordBegin, other);
    while (!retroTo.empty() && retroTo.back() == L' ') retroTo.pop_back();
    m_autoSwitched = { .word = AutoSwitch::Lower(AutoSwitch::Letters(typed).core), .at = GetTickCount64(),
                       .size = m_cycleList.Size(), .typed = from, .there = to, .wordTyped = typed + more,
                       .wordThere = TailText(m_cycleList, wordBegin, total, other) + more, .retroTyped = retroFrom,
                       .retroThere = retroTo, .early = true,
                       .ends = m_wordEnds, .from = lay, .to = other, .span = total - begin, .retro = wordBegin - begin,
                       .total = m_cycleList.Total(), .changes = m_cycleList.Changes() };
    m_lastAutoSwitch = GetTickCount64();
    m_lastSwitchedTyped = AutoSwitch::Lower(AutoSwitch::Letters(typed).core);
    m_lastSwitchedEarly = true;
    RememberSwitch(typed, there);
    const bool forcedLock = decision.isForced ||
        !AutoSwitch::ForcedCoveredBy(typed, there, AutoSwitch::Lower(AutoSwitch::Letters(typed).core), forced).empty();
    m_backtrack.OnAutoSwitch(typed, TailText(m_cycleList, wordBegin, total, other),
                             (BacktrackLearner::LayoutId)lay, (BacktrackLearner::LayoutId)other,
                             lang, candidates[decision.targetIndex].langTag, true, forcedLock, GetTickCount64());
    Journal("switched", from, to);
    PostLastWord(from, to, {}, true);
}

void WorkerImplement::WarmUpEarly() {
    GETCONF;
    if (!cfg->autoswitch) return;
    Uia();
    // Словари Windows и сочетания букв (AutoSwitch::Implausible) - заранее при старте, а не на первом слове под
    // придержкой клавиш (форум, gutasiho, 29-30.10.2026: первое "GJUJLF" после загрузки системы не успевало за 200 мс).
    for (HKL l : cfg->layouts_info.EnabledLayouts()) {
        const std::wstring lang = Utils::GetNameForHKL_simple(l);
        SpellCheck::Check(L"a", lang);
        WordStart::Combos(lang);
    }
    // Начала слов нужны и словам "Переключать всегда", набранным целиком (AutoSwitchEarly: "реез" - начало "реестр").
    if (!cfg->autoswitch_early && cfg->autoswitch_force.empty()) return;
    for (HKL l : cfg->layouts_info.EnabledLayouts()) WordStart::Available(Utils::GetNameForHKL_simple(l));
}

std::vector<std::wstring> WorkerImplement::AutoSwitchExceptions() {
    std::vector<std::wstring> words;
    for (const auto& e : conf_get_unsafe()->autoswitch_exceptions) words.push_back(StrUtils::Convert(e));
    return words;
}

std::vector<std::wstring> WorkerImplement::AutoSwitchForced() {
    std::vector<std::wstring> words;
    for (const auto& e : conf_get_unsafe()->autoswitch_force) words.push_back(StrUtils::Convert(e));
    return words;
}

void WorkerImplement::PostLastWord(const std::wstring& typed, const std::wstring& there, const std::string& reason, bool switched) {
    if (typed.empty()) return;
    auto* st = new LastWordStatus{ typed, there, reason, switched };
    if (!PostGuiMessage(WM_LastWordStatus, 0, (LPARAM)st)) delete st;
}

void WorkerImplement::AddWordToListByHotkey(bool always, const std::wstring& selectedText) {
    GETCONF;
    if (IsPasswordFocus() || IsPasswordUia()) return;
    CheckCurLay();
    std::wstring raw = selectedText;
    if (raw.empty()) {
        auto keys = m_cycleList.LastWordKeys();
        if (keys.empty()) keys = m_cycleList.TrailingWordKeys();
        const HKL lay = CurLay();
        for (auto* k : keys) {
            auto c = InputSender::KeyText(*k, lay, k->is_caps);
            if (c.size() == 1) raw += c;
        }
    }
    // Если выделили фразу – берем первое непустое слово; обрезаем пробелы и внешние кавычки/скобки/знаки.
    StrUtils::trim(raw, L" \t\r\n");
    if (const size_t sep = raw.find_first_of(L" \t\r\n"); sep != std::wstring::npos)
        raw.resize(sep);
    StrUtils::trim(raw, L" \t\r\n,;!?()[]{}«»\"'<>");
    const bool hasLetter = std::ranges::any_of(raw, [](wchar_t c) { return TwoCaps::IsLetter(c); });
    if (raw.empty() || raw.size() > 32 || !hasLetter) {
        LOG_ANY(L"add word hotkey: invalid or empty word, skip");
        return;
    }

    // Собираем формы слова во всех включённых раскладках (как wordlist.cpp::FormsOf).
    std::vector<HKL> layouts{ std::from_range, cfg->layouts_info.EnabledLayouts() };
    struct Form { std::wstring text, lang; };
    std::vector<Form> forms{ { raw, {} } };
    for (HKL from : layouts) {
        std::vector<std::pair<UINT, bool>> scKeys;
        for (wchar_t c : raw) {
            const SHORT vk = VkKeyScanExW(c, from);
            const UINT sc = vk == -1 ? 0 : MapVirtualKeyExW(LOBYTE(vk), MAPVK_VK_TO_VSC, from);
            if (vk == -1 || (HIBYTE(vk) & 6) || !sc) { scKeys.clear(); break; }
            scKeys.push_back({ sc, (HIBYTE(vk) & 1) != 0 });
        }
        if (scKeys.empty()) continue;
        if (forms[0].lang.empty()) forms[0].lang = Utils::GetNameForHKL_simple(from);
        for (HKL to : layouts) {
            if (to == from) continue;
            std::wstring text;
            for (const auto& [sc, shift] : scKeys) {
                BYTE st[256] = {};
                if (shift) st[VK_SHIFT] = 0x80;
                wchar_t out[4] = {};
                const UINT vk = MapVirtualKeyExW(sc, MAPVK_VSC_TO_VK, to);
                if (!vk || ToUnicodeEx(vk, sc, st, out, 4, 4, to) != 1) { text.clear(); break; }
                text += out[0];
            }
            if (text.empty()) continue;
            const std::wstring lt = AutoSwitch::Lower(text);
            const bool dup = std::ranges::any_of(forms, [&](const Form& f) { return AutoSwitch::Lower(f.text) == lt; });
            if (!dup) forms.push_back({ std::move(text), Utils::GetNameForHKL_simple(to) });
        }
    }

    // Для "Переключать всегда" выбираем целевую форму (как wordlist.cpp::TargetOf): известное слово > только буквы > латиница.
    std::wstring chosen = raw;
    if (always && forms.size() >= 2) {
        auto isLatin = [](const std::wstring& s) {
            for (wchar_t c : s) if (TwoCaps::IsLetter(c)) return TwoCaps::ScriptOf(c) == TwoCaps::Script::Latin;
            return false;
        };
        auto lettersOnly = [](const std::wstring& s) {
            const auto p = AutoSwitch::Letters(s);
            return !p.core.empty() && (!p.inner || AutoSwitch::OnlyHyphens(p.core));
        };
        std::vector<const Form*> known, letters;
        for (const auto& f : forms) {
            if (!f.lang.empty() && WordStart::Known(f.text, f.lang) == WordStart::Result::Yes) known.push_back(&f);
            if (lettersOnly(f.text)) letters.push_back(&f);
        }
        if (known.size() == 1) chosen = known[0]->text;
        else if (letters.size() == 1) chosen = letters[0]->text;
        else if (!isLatin(raw)) {
            for (const auto& f : forms) if (isLatin(f.text)) { chosen = f.text; break; }
        }
    }

    std::wstring payload = chosen;
    const std::wstring chosenLow = AutoSwitch::Lower(chosen);
    for (const auto& f : forms) {
        if (AutoSwitch::Lower(f.text) != chosenLow) {
            payload += L'\t';
            payload += f.text;
        }
    }
    LOG_ANY(L"add word hotkey: {} -> {}", chosen, always ? L"Always switch" : L"Never switch");
    PostWord(always ? WM_AddToAlwaysSwitch : WM_AddToNeverSwitch, payload);
}

void WorkerImplement::Journal(const char* what, const std::wstring& from, const std::wstring& to,
                              const std::string& note) {
    GETCONF;
    if (!cfg->autoswitch || !cfg->autoswitch_journal) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const std::wstring label = StrUtils::Convert(std::string(LOC(what)));
    const std::wstring after = note.empty() ? L"" : L"  [" + StrUtils::Convert(note) + L"]";
    const std::wstring line = std::format(L"{:02}.{:02}.{:04} {:02}:{:02}:{:02}  {:<10} {} \u2192 {}  ({}){}\r\n", st.wDay,
                                          st.wMonth, st.wYear, st.wHour, st.wMinute, st.wSecond, label, from, to,
                                          ForegroundProgram(), after);
    // Пишет файл поток окна (gui2/main.cpp, WriteJournalLine): здесь, пока хук держит нажатия, диск (и антивирус на нём)
    // не ждём. Строка - с временем и программой этой минуты.
    auto* utf8 = new std::string(StrUtils::Convert(line));
    if (!PostGuiMessage(WM_JournalLine, 0, (LPARAM)utf8)) delete utf8;
}

void WriteJournalLine(const std::string& utf8) {
    namespace fs = std::filesystem;
    auto tryDir = [&](const fs::path& dir) {
        std::error_code ec;
        fs::create_directories(dir, ec);
        const fs::path file = dir / L"autoswitch.log";
        if (fs::exists(file, ec) && fs::file_size(file, ec) > 1024 * 1024) // больше мегабайта - в старый, начать заново
            fs::rename(file, dir / L"autoswitch.old.log", ec);
        std::ofstream out(file, std::ios::binary | std::ios::app);
        if (!out) return false;
        out.write(utf8.data(), (std::streamsize)utf8.size());
        return (bool)out;
    };
    if (tryDir(PathUtils::GetPath_folder_noLower2() / L"log")) return;
    wchar_t local[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) > 0)
        tryDir(fs::path(local) / L"FluentSwitcher" / L"log");
}

void WorkerImplement::RememberSwitch(const std::wstring& typed, const std::wstring& there) {
    m_recentSwitches.emplace_back(AutoSwitch::Lower(AutoSwitch::Letters(typed).core),
                                  AutoSwitch::Lower(AutoSwitch::Letters(there).core));
    if (m_recentSwitches.size() > 64) m_recentSwitches.pop_front();
}

bool WorkerImplement::HyphenTailOnly() {
    GETCONF;
    auto keys = m_cycleList.LastWordKeys();
    if (keys.empty()) keys = m_cycleList.TrailingWordKeys();
    const HKL lay = CurLay(), next = cfg->layouts_info.NextEnabledLayout(lay);
    if (keys.empty() || !lay || !next) return false;
    std::wstring typed, there;
    for (auto* key : keys) {
        const auto a = InputSender::KeyText(*key, lay, key->is_caps), b = InputSender::KeyText(*key, next, key->is_caps);
        if (a.size() != 1 || b.size() != 1) return false;
        typed += a;
        there += b;
    }
    const std::wstring lang = Utils::GetNameForHKL_simple(lay), nextLang = Utils::GetNameForHKL_simple(next);
    // Часть после дефиса - не слово своего языка, а там - слово (или частое короткое: "PHP-yt" - "PHP-не").
    auto tailSwitches = [&](const std::wstring& ty, const std::wstring& th) {
        const auto t = AutoSwitch::Letters(ty), a = AutoSwitch::Letters(th);
        if (t.core.empty() || a.core.empty()) return false;
        return (SpellCheck::CheckAnyCase(t.core, lang) == SpellCheck::Result::NotWord &&
                SpellCheck::CheckAnyCase(a.core, nextLang) == SpellCheck::Result::Word) ||
            AutoSwitch::ShortTail(ty, th, lang, nextLang);
    };
    const size_t at = AutoSwitch::HyphenTail(typed, there, lang,
        [&lang](const std::wstring& w) { return SpellCheck::CheckAnyCaseEvenCaps(w, lang); }, tailSwitches, nextLang);
    if (at) LOG_ANY(L"fix the last word: only the part after the hyphen, {}", typed.substr(at));
    return at > 0;
}

std::optional<WorkerImplement::HandFix> WorkerImplement::TakeHandFix(bool tailOnly) {
    GETCONF;
    // Где автопереключение отключено (в том числе для окна или консоли), ручные исправления не учат "Переключать всегда"
    // (форум, Ringil, 23.11.2026: PyCharm в "Без автопереключения" засорял autoswitch_force обычными словами).
    if (!cfg->autoswitch || IsPasswordFocus() || ConsoleBlocked() || cfg->IsAutoSwitchOffTop()) return std::nullopt;
    auto keys = m_cycleList.LastWordKeys();
    if (keys.empty()) keys = m_cycleList.TrailingWordKeys();
    const HKL lay = CurLay(), next = cfg->layouts_info.NextEnabledLayout(lay);
    if (keys.empty() || !lay || !next) return std::nullopt;
    // Исправляют только часть после дефиса - она и в счёт.
    if (tailOnly)
        for (size_t i = keys.size(); i-- > 0;)
            if (InputSender::KeyText(*keys[i], lay, false) == L"-") {
                keys.erase(keys.begin(), keys.begin() + i + 1);
                break;
            }
    if (keys.empty()) return std::nullopt;
    HandFix fix;
    for (auto* key : keys) {
        fix.typed += InputSender::KeyText(*key, lay, key->is_caps);
        fix.fixed += InputSender::KeyText(*key, next, key->is_caps);
    }
    fix.lang = Utils::GetNameForHKL_simple(lay);
    // Только что отменённое автопереключение исправляют снова ("Shift дважды" по привычке сразу после него - отмена, ещё
    // раз - обратно): переключение было верным, отмена не в счёт исключений (иначе на третий раз верное слово ушло бы в
    // "Не переключать").
    const auto undone = std::exchange(m_lastUndo, {});
    if (!undone.word.empty() && GetTickCount64() - undone.at < 10000 &&
        AutoSwitch::Lower(AutoSwitch::Letters(fix.typed).core) == undone.word)
        fix.undoneAgain = undone.word;
    // Почему автопереключение его не тронуло: проверяло это слово - его причина; нет - до проверки не дошло (быстрый
    // набор во время другой проверки, окно от администратора, отключено).
    fix.why = m_autoNo.typed == fix.typed ? m_autoNo.why : "not checked";
    return fix;
}

// Слово, которое автопереключение не тронуло, исправили вручную: в счёт "Переключать всегда" (на третий раз - туда,
// gui2/main.cpp) - в нужном виде, строчными. Не в счёт:
//   - одна буква, знак внутри (кроме дефисов на тех же клавишах: "у-Куышвутсн" - e-Residency) или цифры (адрес, код) -
//     кроме цифр впереди трёх и больше букв: "4звф" - 4pda (Дмитрий, 18.10.2026), в список - с ними;
//   - набранное - слово своего языка (или словаря нет): "Переключать всегда" обходит словарь, и выученное "ты" (из
//     "ns") переключало бы каждое английское ns; набранное ПРОПИСНЫМИ словарь проверяет строчными и с заглавной
//     ("DC{D-DLY{-DDW" - ВСХВ-ВДНХ-ВВЦ, Maz на форуме, 10.10: как набрано, он пропускает любые прописные);
//   - поздняя отмена автопереключения (больше 10 с после него): возвращают то, что оно переключило ("лог" - "kju"),
//     и выученное "kju" ломало бы правильно набранное "лог";
//   - слово из "Не переключать" и слово, которое и так в "Переключать всегда".
std::wstring WorkerImplement::LearnableFix(const HandFix& fix) {
    if (!fix.undoneAgain.empty()) return {};
    const auto part = AutoSwitch::Letters(fix.fixed);
    const std::wstring word = AutoSwitch::Lower(part.core);
    const auto typedPart = AutoSwitch::Letters(fix.typed);
    const std::wstring typedCore = typedPart.core, typed = AutoSwitch::Lower(typedCore);
    const auto digit = [](wchar_t c) { return iswdigit(c) != 0; };
    const std::wstring lead = fix.typed.substr(0, typedPart.begin);
    const bool digitsLead = !lead.empty() && std::ranges::all_of(lead, digit) &&
        !std::ranges::any_of(fix.typed.substr(typedPart.begin), digit) && word.size() >= 3;
    if (word.size() < 2 || (part.inner && !AutoSwitch::HyphensKept(fix.typed, fix.fixed, part)) ||
        (std::ranges::any_of(fix.typed, digit) && !digitsLead))
        return {};
    // Снятие барьера в LearnableFix (План 08): работает и без системных словарей Windows (WordStart fallback),
    // пропускает ns/ult/tot/еру, но защищает частые короткие слова своего языка (the/and/for/дом).
    if (!ShortWords::NotWord(typed, fix.lang)) {
        if (typed.size() <= 3 && !ShortWords::TrustDictionary(fix.lang)) {
            if (ShortWords::Frequent(typed, fix.lang)) return {};
        } else {
            if (WordStart::CheckWordEvenCaps(typedCore, fix.lang) != SpellCheck::Result::NotWord) return {};
        }
    }
    for (const auto& [was, became] : m_recentSwitches)
        if (!became.empty() && typed.starts_with(became) && word.starts_with(was)) return {};
    if (AutoSwitch::Excepted(fix.typed, fix.fixed, AutoSwitchExceptions()) ||
        AutoSwitch::Forced(fix.typed, fix.fixed, AutoSwitchForced()))
        return {};
    return digitsLead ? lead + word : word;
}

void WorkerImplement::HandFixDone(const HandFix& fix) {
    GETCONF;
    if (!fix.undoneAgain.empty()) PostWord(WM_AutoSwitchUnlearn, fix.undoneAgain);
    // Исправили обратно то, что только что исправили вручную (случайное нажатие - и ещё одно, назад): оба - не слова для
    // "Переключать всегда"; ушедшее в счёт - снять.
    const auto prev = std::exchange(m_lastHandFix, {});
    const bool back = !prev.fixed.empty() && GetTickCount64() - prev.at < 10000 &&
        AutoSwitch::Lower(AutoSwitch::Letters(fix.fixed).core) == prev.typed &&
        AutoSwitch::Lower(AutoSwitch::Letters(fix.typed).core) == prev.fixed;
    if (back && prev.counted)
        PostWord(WM_AutoSwitchUnlearnForce, prev.fixed);
    const std::wstring learn = (back || !cfg->autoswitch_learn) ? std::wstring() : LearnableFix(fix);
    // Пароль - ни в счёт, ни в журнал. Спрашиваем поле (UI Automation) только когда есть что записать; исправление уже
    // напечатано - вопрос его не задерживает.
    if (learn.empty() && !cfg->autoswitch_journal) {
        if (!back) m_lastHandFix = { AutoSwitch::Lower(AutoSwitch::Letters(fix.fixed).core),
                                     AutoSwitch::Lower(AutoSwitch::Letters(fix.typed).core), false, GetTickCount64() };
        return;
    }
    if (IsPasswordFocus() || IsPasswordUia()) return;
    if (!learn.empty()) PostWord(WM_AutoSwitchLearnForce, learn);
    if (!back) m_lastHandFix = { AutoSwitch::Lower(AutoSwitch::Letters(fix.fixed).core),
                                 AutoSwitch::Lower(AutoSwitch::Letters(fix.typed).core), !learn.empty(), GetTickCount64() };
    if (!cfg->autoswitch_journal) return;
    Journal("by hand", fix.typed, fix.fixed,
            !fix.undoneAgain.empty() ? "fixed again right after switching back: the switch was right"
            : back                   ? "fixed back right after a fix by hand: not counted"
                                     : fix.why);
}

bool WorkerImplement::CountAutoSwitchUndo(AutoUndo* undo) {
    auto last = std::exchange(m_autoSwitched, {});
    if (last.word.empty() || GetTickCount64() - last.at > 10000) return false;
    if (last.early) {
        // Посреди слова: исправляют то же слово - его ещё набирают или только что кончили пробелом.
        const bool same = m_wordEnds == last.ends ? !m_cycleList.TrailingWordKeys().empty()
                                                  : m_wordEnds == last.ends + 1 && !m_cycleList.LastWordKeys().empty();
        if (!same) return false;
        if (m_wordEnds == last.ends) m_autoWord.undone = true; // слово ещё набирают: в нём больше не переключать
    }
    // После переключения ничего не набирали и не стирали (Changes() - и после 90 клавиш, когда Size() уже не растёт; и
    // стёрли 4 клавиши, набрали 4 другие - отменилось бы уже не то).
    else if (m_cycleList.Size() != last.size || m_cycleList.Changes() != last.changes)
        return false;
    // Переведённое - всё, что с него начинается (набранное после переключения посреди слова - тоже: Total() вырос на
    // столько). Стёрли больше, чем набрали, - уже не то: как обычно, вернётся последнее слово.
    const size_t keys = last.span && m_cycleList.Total() >= last.total ? last.span + (m_cycleList.Total() - last.total) : 0;
    const bool span = keys && keys <= m_cycleList.Size() && last.retro < keys;
    if (span && last.retro && !last.pair) {
        // Слово переключено уверенно, а короткие перед ним - по соседству: сначала вернуть только их (ошибиться могли в
        // них); слово остаётся, и следующее нажатие вернёт его - уже в счёт исключений.
        LOG_ANY(L"autoswitch: {} switched back", last.retroTyped);
        Journal("switched back", last.retroThere, last.retroTyped);
        auto rest = last;
        rest.at = GetTickCount64();
        rest.typed = last.wordTyped;
        rest.there = last.wordThere;
        rest.retroTyped.clear();
        rest.retroThere.clear();
        rest.span = last.span - last.retro;
        rest.retro = 0;
        m_autoSwitched = rest;
        if (undo) *undo = { .tail = keys, .retro = last.retro, .all = false, .from = last.from, .to = last.to };
        return true;
    }
    LOG_ANY(L"autoswitch: {} switched back", last.word);
    Journal("switched back", last.there, last.typed);
    // Переключено по записям "Переключать всегда" - и те, что исключение закроет (AutoSwitch::ForcedCoveredBy): уйдёт слово
    // в "Не переключать" - они уйдут из того списка. "слово\tзапись\tзапись". Посреди слова к тексту приписано "…" - без
    // него (запись со знаками, "4pda", ".NET", сравнивается целиком).
    auto bare = [](std::wstring s) {
        if (!s.empty() && s.back() == kUnfinished) s.pop_back();
        return s;
    };
    const auto forcedCovered = AutoSwitch::ForcedCoveredBy(bare(last.wordTyped), bare(last.wordThere), last.word, AutoSwitchForced());
    const bool learnOn = conf_get_unsafe()->autoswitch_learn;
    // Запрет автопереезда из "Переключать всегда" в "Не переключать" (форум, WinnyS, 28.12.2026):
    // возвращаем текст и защищаем на 30 с (ByHandAfterOurs), но не шлём в autoswitch_undo / exceptions.
    if (!forcedCovered.empty()) {
        LOG_ANY(L"autoswitch: {} is in Always switch - switched back without moving to exceptions", last.word);
        m_lastAutoSwitch = GetTickCount64();
        m_lastSwitchedTyped = last.word;
        m_lastSwitchedEarly = last.early;
    } else if (learnOn) {
        if (last.early && m_wordEnds == last.ends) {
            // Чистая отмена DecideEarly (План 08): дождаться конца слова и выучить полное слово (lshift), а не префикс (lshi).
            m_pendingEarlyUndo = { true, last.word, GetTickCount64(), m_wordEnds, 0 };
        } else {
            PostWord(WM_AutoSwitchLearn, last.word);
            m_lastUndo = { .word = last.word, .at = GetTickCount64(), .len = last.word.size() };
        }
    }
    m_backtrack.OnWindowOrClick();
    if (undo && span) {
        const bool headOnly = last.from == last.to && last.retro > 0;
        *undo = { .tail = keys, .retro = headOnly ? last.retro : 0, .all = !headOnly, .from = last.from, .to = last.to };
    }
    return true;
}

bool WorkerImplement::CheckBacktrackCommit(bool afterSpace) {
    if (!m_backtrack.HasPendingUndo() && !m_backtrack.HasPendingMiss()) return false;
    auto keys = afterSpace ? m_cycleList.LastWordKeys() : m_cycleList.TrailingWordKeys();
    if (keys.empty()) return false;
    CheckCurLay();
    const HKL lay = CurLay();
    std::wstring typed;
    for (auto* key : keys) {
        auto c = InputSender::KeyText(*key, lay, key->is_caps);
        if (c.size() != 1) return false;
        typed += c;
    }
    const auto res = m_backtrack.OnWordCommitted(typed, (BacktrackLearner::LayoutId)lay, GetTickCount64());
    if (res.action == BacktrackLearner::Action::None) return false;
    GETCONF;
    if (res.action == BacktrackLearner::Action::BacktrackUndo) {
        const bool coreProtected = AutoSwitch::IsProtectedCore(res.word, res.switchedCore, res.typedLang, res.targetLang);
        if (!cfg->autoswitch_learn) {
            LOG_ANY(L"autoswitch: backtrack undo {} -> {} (auto-learning off)", res.typed, res.word);
            Journal("backtrack undo", res.typed, res.word, "auto-learning off");
        } else if (res.wasForced) {
            LOG_ANY(L"autoswitch: backtrack undo {} -> {} (protected: Always switch)", res.typed, res.word);
            Journal("backtrack undo", res.typed, res.word, "protected: Always switch");
        } else if (coreProtected) {
            LOG_ANY(L"autoswitch: backtrack undo {} -> {} (protected core word)", res.typed, res.word);
            Journal("backtrack undo", res.typed, res.word, "protected core word");
        } else if (!IsPasswordUia()) {
            LOG_ANY(L"autoswitch: backtrack undo {} -> {} (counted)", res.typed, res.word);
            PostWord(WM_AutoSwitchLearn, res.word);
            Journal("backtrack undo", res.typed, res.word, "counted");
        }
        return true; // не переключать перенабранное слово обратно
    }
    if (res.action == BacktrackLearner::Action::BacktrackFix) {
        if (cfg->autoswitch_learn && !IsPasswordFocus() && !IsPasswordUia() && !ConsoleBlocked() && !cfg->IsAutoSwitchOffTop()) {
            HandFix fix{ res.typed, res.word, res.typedLang, "backtrack", {} };
            const std::wstring learn = LearnableFix(fix);
            if (!learn.empty()) {
                LOG_ANY(L"autoswitch: backtrack fix {} -> {} (counted)", res.typed, learn);
                PostWord(WM_AutoSwitchLearnForce, learn);
                Journal("backtrack fix", res.typed, res.word, "counted");
            }
        }
        return true;
    }
    return false;
}

void WorkerImplement::AutoWordEnd() {
    GETCONF;
    // Завершить отложенную чистую отмену DecideEarly: отправить полное дописанное слово целиком.
    if (m_pendingEarlyUndo.active) {
        const auto pending = std::exchange(m_pendingEarlyUndo, {});
        if (cfg->autoswitch_learn && GetTickCount64() - pending.at <= 15000) {
            auto keys = m_cycleList.LastWordKeys();
            if (keys.empty()) keys = m_cycleList.TrailingWordKeys();
            CheckCurLay();
            const HKL lay = CurLay();
            std::wstring typed;
            for (auto* key : keys) {
                auto c = InputSender::KeyText(*key, lay, key->is_caps);
                if (c.size() != 1) { typed.clear(); break; }
                typed += c;
            }
            const std::wstring full = AutoSwitch::Lower(AutoSwitch::Letters(typed).core);
            const std::wstring learnWord = (!full.empty() && full.starts_with(pending.prefix)) ? full : pending.prefix;
            if (!learnWord.empty()) {
                LOG_ANY(L"autoswitch: early undo learned full word {}", learnWord);
                PostWord(WM_AutoSwitchLearn, learnWord);
                m_lastUndo = { .word = learnWord, .at = GetTickCount64(), .len = learnWord.size() };
            }
        }
    }
    if (cfg->autoswitch && !cfg->IsSkipProgramTop(true) && !IsPasswordFocus() && !ConsoleBlocked() && !cfg->IsAutoSwitchOffTop()) {
        CheckBacktrackCommit(true);
    }
    m_wordEnds++;
    m_autoWord.backspace = m_autoWord.moved = m_autoWord.undone = m_autoWord.twoCapsUndone = false;
    m_autoWord.boundary = -1;
    if (!cfg->autoswitch) return;
    CheckCurLay();
    m_autoWord.lay = CurLay();
}

void WorkerImplement::FixTwoCaps(bool afterSpace, bool atSign) {
    GETCONF;
    if ((!cfg->two_caps && !cfg->fix_lone_i) || !KeyHold::Allowed(m_holdId) || cfg->IsSkipProgramTop(true) || IsPasswordFocus() ||
        ProgramConfig::OwnWindowTop())
        return;
    // Это слово исправили на знаке после него, и исправление отменили: так и оставить - иначе пробел или Enter исправили
    // бы его снова.
    if (m_autoWord.twoCapsUndone) return;
    std::wstring space = afterSpace ? L" " : L"";
    auto keys = afterSpace ? m_cycleList.LastWordKeys() : m_cycleList.TrailingWordKeys();
    // Знак, одинаковый во всех раскладках ("!", ")"), - граница слова (AnalyzeTyped): слово - перед ним, а знак стереть и
    // напечатать вместе с ним, как пробел ("НЕт!" - "Нет!").
    const bool boundary = atSign && keys.empty() && m_cycleList.EndsWithBoundary();
    if (boundary) keys = m_cycleList.LastWordKeys();
    if (keys.empty()) return;
    const HKL lay = CurLay();
    if (boundary) {
        space = InputSender::KeyText(m_cycleList.KeyAt(m_cycleList.Size() - 1), lay, false);
        if (space.size() != 1) return;
    }
    std::wstring text;
    for (auto* key : keys) {
        if (key->is_caps) return; // с CapsLock регистр значит другое
        auto c = InputSender::KeyText(*key, lay, false);
        if (c.size() != 1) return; // клавиша = один символ, иначе не сосчитать, что стирать
        text += c;
    }
    // На знаке: эта клавиша в этой раскладке - знак, а не буква (в русской на месте ". , ; '" - ю б ж э): слово ещё пишется.
    if (atSign && !boundary && (TwoCaps::IsLetter(text.back()) || iswdigit(text.back()))) return;
    std::optional<bool> codeEditor;
    auto inCodeEditor = [&] {
        if (!codeEditor) codeEditor = IsCodeEditor();
        return *codeEditor;
    };
    auto fix = cfg->two_caps ? TwoCaps::Analyze(text, TwoCapsExceptions()) : TwoCaps::Fix{};
    // В редакторе кода латинское слово с двумя заглавными - имя (ILogger, IEnumerable, QString, TForm): не трогаем.
    // Русское (комментарий) - исправляем.
    if (!fix.tail.empty() && TwoCaps::ScriptOf(fix.word[0]) == TwoCaps::Script::Latin && inCodeEditor()) {
        LOG_ANY("two caps: a Latin word in a code editor, left as typed");
        fix = {};
    }
    // На знаке, который бывает и внутри слова ("IList.Count", "NUnit.Framework", "VKontakte.ru"): исправляем, только
    // если исправленное знает словарь ("OLd." - "Old.", "ЧТо," - "Что,"); нет - на пробеле, когда видно всё слово.
    if (!fix.tail.empty() && atSign && !boundary && !fix.upper) {
        std::wstring fixedWord = fix.word;
        fixedWord[1] = TwoCaps::ToLower(fixedWord[1]);
        if (SpellCheck::Check(fixedWord, Utils::GetNameForHKL_simple(lay)) != SpellCheck::Result::Word) {
            LOG_ANY(L"two caps: {} at a sign is not a known word, left for the word end", fixedWord);
            fix = {};
        }
    }
    // Английское i отдельным словом - I; только в английской раскладке и не в консоли или редакторе кода (там i -
    // переменная: for i in, int i = 0). Не на знаке: "i." может быть началом "i.e.", "i.txt" - решит пробел ("!" и ")" -
    // граница, слово кончилось).
    if (fix.tail.empty() && (!atSign || boundary) && cfg->fix_lone_i && Utils::GetNameForHKL_simple(lay).starts_with(L"en") &&
        !IsConsole() && !inCodeEditor())
        fix = TwoCaps::LoneI(text, TwoCapsExceptions());
    if (fix.tail.empty()) return;
    // Поле пароля в браузере, программе на Electron, WinUI - не окно Edit, IsPasswordFocus его не видит: "PAssword" ушёл
    // бы "Password". Спрашиваем UI Automation, только когда исправлять уже есть что.
    if (IsPasswordUia()) {
        LOG_ANY("two caps: a password field, left as typed");
        return;
    }
    // Слово, набранное в чужой раскладке ("GJgsnrf" - не английское, "попытка" - русское): правило его не трогает, его
    // исправит перевод раскладки, и сразу с заглавными ("Попытка"). Словари - Windows (WinDictionary.h); нет словаря -
    // как раньше.
    if (!fix.upper && SpellCheck::Check(fix.word, Utils::GetNameForHKL_simple(lay)) == SpellCheck::Result::NotWord) {
        for (HKL other : cfg->layouts_info.EnabledLayouts()) {
            if (other == lay) continue;
            std::wstring there;
            for (auto* key : keys) there += InputSender::KeyText(*key, other, false);
            size_t begin = 0, end = there.size();
            while (begin < end && !TwoCaps::IsLetter(there[begin])) begin++;
            while (end > begin && !TwoCaps::IsLetter(there[end - 1])) end--;
            const std::wstring word = there.substr(begin, end - begin);
            if (!word.empty() && SpellCheck::Check(word, Utils::GetNameForHKL_simple(other)) == SpellCheck::Result::Word) {
                LOG_ANY(L"two caps: {} is {} in the other layout, left for the layout fix", fix.word, word);
                return;
            }
        }
    }
    const std::wstring typed = text.substr(fix.from);
    if (!KeyHold::Claim(m_holdId)) return; // пока решали, придержку отпустили (3 с): пальцы печатают дальше
    KeyHold::Claimed claimed{ m_holdId };
    LOG_ANY(L"two caps: {} -> {}{}", text, text.substr(0, fix.from), fix.tail);
    TextFixed();
    LiftHeldMods();
    const int delay = RetypeDelay();
    const auto stop = CaretStop();
    SettleBeforeErase();
    InputSender::SendVkKeyPaced(VK_BACK, (int)(typed.size() + space.size()), delay, stop); // со второй буквы (и пробел)
    PauseAfterErase(); // новый Блокнот теряет первую букву, если она приходит сразу за стиранием
    InputSender::SendTextPaced(fix.tail + space, delay, stop);
    if (stop()) {
        LOG_ANY("two caps stopped: the caret moved");
        m_twoCaps = {};
        return;
    }
    keys[fix.from]->is_shift = fix.upper; // и в буфере слов: вторая буква теперь строчная (i - заглавная)
    // Отмена - после пробела и знака (и пробела после него: KeepUndoOverSpace): после Enter сообщение уже ушло, после Tab
    // курсор может быть в другом поле.
    if (afterSpace || atSign)
        m_twoCaps = { fix.word, typed, fix.tail, GetTickCount64(), m_cycleList.Size(), keys[fix.from], m_cycleList.Changes(),
                      fix.upper, space };
    else
        m_twoCaps = {};
}

// ДВе ЗАглавные: английское слово из трёх букв ("THe", "WAs") исправляется, если оно частое (TwoCaps::KnownEnglish).
static const bool s_twoCapsEnglish = (TwoCaps::KnownEnglish =
    [](const std::wstring& lower) { return WordStart::IsWord(lower, L"en", true); }, true);

std::vector<std::wstring> WorkerImplement::TwoCapsExceptions() {
    std::vector<std::wstring> words;
    for (const auto& e : conf_get_unsafe()->two_caps_exceptions) words.push_back(StrUtils::Convert(e));
    return words;
}

void WorkerImplement::FixTwoCapsInKeys(TKeyRevert& keys, HKL lay) {
    std::wstring text;
    for (const auto& key : keys) {
        if (key.is_caps) return;
        auto c = InputSender::KeyText(key, lay, false);
        if (c.size() != 1) return; // клавиша = один символ, иначе не сопоставить
        text += c;
    }
    const std::wstring fixed = TwoCaps::FixText(text, TwoCapsExceptions());
    if (fixed == text) return;
    // В редакторе кода латинские слова с двумя заглавными - имена (ILogger, QString): как в FixTwoCaps, не трогаем.
    const bool codeEditor = IsCodeEditor();
    std::wstring result = text;
    for (size_t i = 0; i < text.size(); i++) {
        if (fixed[i] == text[i]) continue;
        size_t b = i;
        while (b > 0 && TwoCaps::IsLetter(text[b - 1])) b--;
        if (codeEditor && TwoCaps::ScriptOf(text[b]) == TwoCaps::Script::Latin) continue;
        keys[i].is_shift = false;
        result[i] = fixed[i];
    }
    if (result != text) LOG_ANY(L"two caps in the layout fix: {} -> {}", text, result);
}

// Английское i отдельным словом в переводимом - I (TwoCaps::LoneIText): короткое слово, переведённое вместе со словом
// после него, - теми же клавишами, без Shift ("ш цшдд" было "i will"; Дмитрий, 22.10.2026). Как в FixTwoCaps: только в
// английскую раскладку, не в консоли и не в редакторе кода; с CapsLock регистр значит другое.
void WorkerImplement::LoneIInKeys(TKeyRevert& keys, HKL lay) {
    if (!conf_get_unsafe()->fix_lone_i || !Utils::GetNameForHKL_simple(lay).starts_with(L"en")) return;
    std::wstring text;
    for (const auto& key : keys) {
        if (key.is_caps) return;
        auto c = InputSender::KeyText(key, lay, false);
        if (c.size() != 1) return; // клавиша = один символ, иначе не сопоставить
        text += c;
    }
    const std::wstring fixed = TwoCaps::LoneIText(text, TwoCapsExceptions());
    if (fixed == text || IsConsole() || IsCodeEditor()) return;
    for (size_t i = 0; i < text.size(); i++)
        if (fixed[i] != text[i]) keys[i].is_shift = true;
    LOG_ANY(L"i alone in the layout fix: {} -> {}", text, fixed);
}

bool WorkerImplement::TwoCapsUndoReady() const {
    return !m_twoCaps.word.empty() && GetTickCount64() - m_twoCaps.at <= 10000 && m_cycleList.Size() == m_twoCaps.size &&
        m_cycleList.Changes() == m_twoCaps.changes;
}

void WorkerImplement::KeepUndoOverSpace() {
    const size_t size = m_cycleList.Size(), changes = m_cycleList.Changes();
    // Этот пробел - единственное, что набрали после исправления (Size() после 90 клавиш не растёт - Changes() растёт).
    auto onlySpace = [&](size_t was, size_t wasChanges) { return changes == wasChanges + 1 && (size == was + 1 || size == was); };
    if (!m_twoCaps.word.empty() && m_twoCaps.space.find(L' ') == std::wstring::npos &&
        onlySpace(m_twoCaps.size, m_twoCaps.changes)) {
        m_twoCaps.size = size;
        m_twoCaps.changes = changes;
        m_twoCaps.space += L" ";
    }
    // То же - переключению на знаке после слова (AutoSwitchAtSign): перед пробелом - не пробел (переключено не на пробеле).
    if (!m_autoSwitched.word.empty() && !m_autoSwitched.early && size >= 2 &&
        m_cycleList.KeyAt(size - 2).type != KEYTYPE_SPACE && onlySpace(m_autoSwitched.size, m_autoSwitched.changes)) {
        m_autoSwitched.size = size;
        m_autoSwitched.changes = changes;
    }
}

bool WorkerImplement::UndoTwoCaps() {
    // И указатель на клавишу (key) годен, только если буфер тот же (TwoCapsUndoReady).
    if (!TwoCapsUndoReady()) {
        m_twoCaps = {};
        return false;
    }
    auto last = std::exchange(m_twoCaps, {});
    LOG_ANY(L"two caps: {} back, it is an exception now", last.word);
    const int delay = RetypeDelay();
    const auto stop = CaretStop();
    InputSender::SendVkKeyPaced(VK_BACK, (int)(last.fixed.size() + last.space.size()), delay, stop);
    PauseAfterErase();
    InputSender::SendTextPaced(last.typed + last.space, delay, stop);
    if (stop()) return true; // курсор переехал: бросили, не в счёт
    last.key->is_shift = !last.upper;
    // Исправляли на знаке, слово ещё не кончилось: пробел или Enter после него не должны исправить его снова.
    if (last.space.empty()) m_autoWord.twoCapsUndone = true;
    PostWord(WM_TwoCapsLearn, last.word);
    return true;
}

