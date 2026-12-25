// The time left of the Atmospheric Mana support: for a few seconds after reaching Low Mana, spells
// can be cast without enough mana. The game puts a buff on the player for the support, but gives
// it no duration, so the time is counted here from the moment mana falls to the Low Mana line.
// Staying low does not start it again: mana has to rise above the line first.
#pragma once

#include <algorithm>

namespace ManaWindow {

constexpr const char* kBuffName = "support_atmospheric_mana";
constexpr float kLowManaPercent = 35.f;

class Timer {
public:
    // Once per frame; seconds: since the last call.
    void Update(int mana, int maxMana, float seconds, float duration) {
        m_left = (std::max)(0.f, m_left - (std::max)(0.f, seconds));
        if (maxMana <= 0) return;
        const bool low = 100.f * static_cast<float>(mana) <= kLowManaPercent * static_cast<float>(maxMana);
        if (low && m_seenAbove) {
            m_left = duration;
            m_seenAbove = false;
        }
        if (!low) m_seenAbove = true;
    }

    float Left() const { return m_left; }

private:
    float m_left = 0.f;
    bool  m_seenAbove = false;   // no start when the plugin is turned on with low mana
};

}  // namespace ManaWindow
