// An invisible window of our own over the part of a HUD window that takes the mouse. PoeFixer's
// overlay lets clicks through to the game; asking it for the mouse brings it to the front at a click,
// and it may hide all it draws. This window takes the clicks instead: it is never activated, so the
// game stays in front, and what it catches is handed to ImGui.
#pragma once

#include <windows.h>

#include <imgui.h>

#include <atomic>
#include <future>
#include <mutex>
#include <thread>
#include <vector>

class MouseCatcher {
public:
    MouseCatcher() = default;
    MouseCatcher(const MouseCatcher&) = delete;
    MouseCatcher& operator=(const MouseCatcher&) = delete;
    ~MouseCatcher() { Stop(); }

    // Takes the mouse in this part of the screen; call it each frame. False if there is no window for it.
    bool Show(const RECT& area) {
        if (!Start()) return false;
        m_shownAt.store(GetTickCount64());
        if (m_shown && EqualRect(&area, &m_area)) return true;
        m_shown = true;
        m_area = area;
        SetWindowPos(m_window, HWND_TOPMOST, area.left, area.top, area.right - area.left, area.bottom - area.top,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_ASYNCWINDOWPOS);
        return true;
    }

    void Hide() {
        if (!m_shown) return;
        m_shown = false;
        ShowWindowAsync(m_window, SW_HIDE);
    }

    // Hands what was caught to the current ImGui context.
    void Deliver() {
        std::vector<Event> events;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            events.swap(m_events);
        }
        for (const Event& e : events) {
            if (e.Button >= 0) ImGui::GetIO().AddMouseButtonEvent(e.Button, e.Down);
            else ImGui::GetIO().AddMouseWheelEvent(0.f, e.Wheel);
        }
    }

    void Stop() {
        if (!m_thread.joinable()) return;
        if (m_window) PostMessageW(m_window, WM_CLOSE, 0, 0);
        m_thread.join();
        m_window = nullptr;
        m_shown = false;
    }

private:
    struct Event { int Button; bool Down; float Wheel; };

    static constexpr const wchar_t* kClass = L"AntiGatekeepMouse";
    static constexpr ULONGLONG kLeftAfterMs = 400;   // hides itself when nobody asks for it any more

    // The window has a thread of its own, so that it never waits for the overlay's or the other way.
    bool Start() {
        if (m_thread.joinable()) return m_window != nullptr;
        std::promise<HWND> made;
        auto window = made.get_future();
        m_thread = std::thread([this, &made] { Run(made); });
        m_window = window.get();
        return m_window != nullptr;
    }

    void Run(std::promise<HWND>& made) {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&MouseCatcher::Handle), &self);
        WNDCLASSEXW type{ sizeof(type) };
        type.lpfnWndProc = &MouseCatcher::Handle;
        type.hInstance = self;
        type.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
        type.lpszClassName = kClass;
        RegisterClassExW(&type);
        const HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_LAYERED, kClass, L"",
                                            WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, self, this);
        if (window) {
            SetLayeredWindowAttributes(window, 0, 1, LWA_ALPHA);   // at 0 it would let the mouse through
            SetTimer(window, 1, 100, nullptr);
        }
        made.set_value(window);   // `made` is gone after this
        MSG message;
        while (window && GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
        UnregisterClassW(kClass, self);
    }

    void Caught(const Event& event) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_events.size() < 256) m_events.push_back(event);
    }

    void Button(HWND window, int button, bool down) {
        Caught({ button, down, 0.f });
        m_held = down ? m_held | 1 << button : m_held & ~(1 << button);
        // A window dragged by its title may lag behind the mouse.
        if (m_held && GetCapture() != window) SetCapture(window);
        else if (!m_held && GetCapture() == window) ReleaseCapture();
    }

    static LRESULT CALLBACK Handle(HWND window, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
        }
        auto* self = reinterpret_cast<MouseCatcher*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self) return DefWindowProcW(window, message, w, l);
        switch (message) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_LBUTTONDOWN: self->Button(window, 0, true); return 0;
        case WM_LBUTTONUP: self->Button(window, 0, false); return 0;
        case WM_RBUTTONDOWN: self->Button(window, 1, true); return 0;
        case WM_RBUTTONUP: self->Button(window, 1, false); return 0;
        case WM_MOUSEWHEEL:
            self->Caught({ -1, false, static_cast<float>(GET_WHEEL_DELTA_WPARAM(w)) / static_cast<float>(WHEEL_DELTA) });
            return 0;
        case WM_CAPTURECHANGED:   // taken away: no button may stay down
            for (int button = 0; button < 2; ++button) {
                if (self->m_held & 1 << button) self->Caught({ button, false, 0.f });
            }
            self->m_held = 0;
            return 0;
        case WM_TIMER:
            if (IsWindowVisible(window) && GetTickCount64() - self->m_shownAt.load() > kLeftAfterMs) ShowWindow(window, SW_HIDE);
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: return DefWindowProcW(window, message, w, l);
        }
    }

    std::thread            m_thread;
    HWND                   m_window = nullptr;
    bool                   m_shown = false;
    RECT                   m_area{};
    std::atomic<ULONGLONG> m_shownAt{ 0 };
    std::mutex             m_mutex;
    std::vector<Event>     m_events;
    int                    m_held = 0;   // buttons that are down, only for the window's thread
};
