#include "recorder.h"
#include "../../src/shared/VkNames.h"

#include <algorithm>
#include <cstdio>

std::string VkName(unsigned vk)
{
    return SharedVk::RecorderName(vk);
}

bool IsModifier(unsigned vk)
{
    return SharedVk::IsModifier(vk);
}

void HotkeyRecorder::Start(bool sides, unsigned long doubleMs)
{
    *this = HotkeyRecorder();
    m_sides = sides;
    m_doubleMs = doubleMs;
}

unsigned HotkeyRecorder::Normalize(unsigned vk) const
{
    if (vk == VK_CANCEL)
        return VK_PAUSE; // Ctrl+Break is the key Break
    if (m_sides)
        return vk;
    switch (vk)
    {
    case VK_LSHIFT: case VK_RSHIFT: return VK_SHIFT;
    case VK_LCONTROL: case VK_RCONTROL: return VK_CONTROL;
    case VK_LMENU: case VK_RMENU: return VK_MENU;
    case VK_LWIN: case VK_RWIN: return kWin;
    }
    return vk;
}

std::string HotkeyRecorder::Name(const std::vector<unsigned>& keys, const char* suffix) const
{
    // Modifiers first, in the order pressed; then the other keys - the last one is the engine's main key.
    std::vector<unsigned> ordered;
    for (unsigned k : keys)
        if (IsModifier(k)) ordered.push_back(k);
    for (unsigned k : keys)
        if (!IsModifier(k)) ordered.push_back(k);
    std::string s;
    for (unsigned k : ordered)
    {
        if (!s.empty()) s += " + ";
        s += VkName(k);
    }
    return s + suffix;
}

void HotkeyRecorder::Finish(const std::string& result)
{
    m_result = result;
    m_done = true;
}

void HotkeyRecorder::Key(unsigned vk, bool down, unsigned long timeMs)
{
    if (m_done)
        return;
    vk = Normalize(vk);
    auto held = std::find(m_down.begin(), m_down.end(), vk);
    if (down)
    {
        if (held != m_down.end())
            return; // auto-repeat
        if (m_down.empty() && !m_waiting)
            m_chord.clear();
        if (m_down.empty() && m_waiting) // a second chord begins within doubleMs
        {
            m_waiting = false;
            m_chord.clear();
        }
        m_down.push_back(vk);
        if (std::find(m_chord.begin(), m_chord.end(), vk) == m_chord.end())
            m_chord.push_back(vk);
        return;
    }
    if (held == m_down.end())
        return; // let go of a key pressed before the recording
    m_down.erase(held);
    if (!m_down.empty() || m_chord.empty())
        return;
    // Everything let go: one chord is complete.
    auto same = [](std::vector<unsigned> a, std::vector<unsigned> b) {
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());
        return a == b;
    };
    if (!m_last.empty() && same(m_last, m_chord))
        return Finish(Name(m_chord, " #double"));
    m_last = m_chord;
    m_waiting = true;
    m_releasedAt = timeMs;
}

void HotkeyRecorder::Tick(unsigned long timeMs)
{
    if (m_done || !m_waiting || (long)(timeMs - m_releasedAt) < (long)m_doubleMs)
        return;
    const bool onlyMods = std::all_of(m_last.begin(), m_last.end(), [](unsigned k) { return IsModifier(k); });
    Finish(Name(m_last, onlyMods ? " #up" : ""));
}
