// Moves the player's mouse on the atlas: to a map, or holding the atlas to move it.
#pragma once

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <thread>

namespace Atlas {

class Mouse {
public:
    Mouse() = default;
    Mouse(const Mouse&) = delete;
    Mouse& operator=(const Mouse&) = delete;
    ~Mouse() { Wait(); }

    bool Busy() const { return m_busy.load(); }
    void Wait() { if (m_thread.joinable()) m_thread.join(); }

    // Presses at `from`, moves to `to` and lets go, in about a third of a second. On a thread of its
    // own, so that the button always comes up again, also when the overlay is no longer drawn.
    void Drag(POINT from, POINT to) {
        if (m_busy.exchange(true)) return;
        Wait();
        m_thread = std::thread([this, from, to] {
            constexpr int kSteps = 14;
            SetCursorPos(from.x, from.y);
            Sleep(35);
            Button(true);
            Sleep(35);
            for (int i = 1; i <= kSteps; ++i) {
                SetCursorPos(from.x + MulDiv(to.x - from.x, i, kSteps), from.y + MulDiv(to.y - from.y, i, kSteps));
                Sleep(12);
            }
            Sleep(60);          // at rest before letting go, so that the atlas does not slide on
            Button(false);
            m_busy.store(false);
        });
    }

private:
    static void Button(bool down) {
        const bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = swapped ? (down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP) : (down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
        SendInput(1, &input, sizeof(INPUT));
    }

    std::atomic<bool> m_busy{ false };
    std::thread       m_thread;
};

} // namespace Atlas
