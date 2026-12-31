// File: Plugins/AntiGatekeep/src/SettingsWidgets.h
//
// The look of the settings page: its colors, and the few widgets ImGui lacks. Everything is
// scoped, so PoeFixer and other plugins keep their own style. Labels are I18n::TrId texts
// ("shown text###id").

#pragma once

#include <imgui.h>

#include <algorithm>
#include <cstring>

namespace Ui {

inline constexpr ImVec4 kGold  { 0.87f, 0.71f, 0.40f, 1.00f };
inline constexpr ImVec4 kMuted { 0.60f, 0.60f, 0.64f, 1.00f };
inline constexpr ImVec4 kGood  { 0.48f, 0.80f, 0.53f, 1.00f };

inline ImU32 Fade(const ImVec4& c, float alpha) {
    return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * alpha));
}

// Holds the page's style from construction to the end of the scope.
class Theme {
public:
    Theme() {
        const auto color = [this](ImGuiCol which, float r, float g, float b, float a = 1.f) {
            ImGui::PushStyleColor(which, ImVec4(r, g, b, a));
            ++m_colors;
        };
        color(ImGuiCol_Text,             0.91f, 0.90f, 0.87f);
        color(ImGuiCol_TextDisabled,     kMuted.x, kMuted.y, kMuted.z);
        color(ImGuiCol_Border,           0.27f, 0.28f, 0.33f, 0.80f);
        color(ImGuiCol_Separator,        0.27f, 0.28f, 0.33f, 0.80f);
        color(ImGuiCol_ChildBg,          0.10f, 0.11f, 0.13f, 0.60f);
        color(ImGuiCol_PopupBg,          0.09f, 0.10f, 0.12f, 0.98f);
        color(ImGuiCol_FrameBg,          0.16f, 0.17f, 0.21f);
        color(ImGuiCol_FrameBgHovered,   0.20f, 0.22f, 0.27f);
        color(ImGuiCol_FrameBgActive,    0.23f, 0.25f, 0.31f);
        color(ImGuiCol_SliderGrab,       kGold.x, kGold.y, kGold.z);
        color(ImGuiCol_SliderGrabActive, 0.98f, 0.84f, 0.54f);
        color(ImGuiCol_CheckMark,        kGold.x, kGold.y, kGold.z);
        color(ImGuiCol_Button,           0.20f, 0.21f, 0.26f);
        color(ImGuiCol_ButtonHovered,    0.33f, 0.29f, 0.21f);
        color(ImGuiCol_ButtonActive,     0.43f, 0.36f, 0.23f);
        color(ImGuiCol_Header,           0.28f, 0.25f, 0.19f);
        color(ImGuiCol_HeaderHovered,    0.33f, 0.29f, 0.21f);
        color(ImGuiCol_HeaderActive,     0.43f, 0.36f, 0.23f);
        color(ImGuiCol_Tab,              0.13f, 0.14f, 0.17f);
        color(ImGuiCol_TabHovered,       0.36f, 0.31f, 0.22f);
        color(ImGuiCol_TabSelected,      0.28f, 0.25f, 0.19f);
        color(ImGuiCol_TabSelectedOverline, kGold.x, kGold.y, kGold.z);
        color(ImGuiCol_TableHeaderBg,    0.15f, 0.16f, 0.20f);
        color(ImGuiCol_TableRowBg,       0.f, 0.f, 0.f, 0.f);
        color(ImGuiCol_TableRowBgAlt,    1.f, 1.f, 1.f, 0.03f);
        const float unit = ImGui::GetFontSize() / 14.f;   // the sizes below fit a 14 px font
        const auto var = [&](ImGuiStyleVar which, auto value) {
            ImGui::PushStyleVar(which, value * unit);
            ++m_vars;
        };
        var(ImGuiStyleVar_FrameRounding, 5.f);
        var(ImGuiStyleVar_GrabRounding,  5.f);
        var(ImGuiStyleVar_ChildRounding, 6.f);
        var(ImGuiStyleVar_PopupRounding, 6.f);
        var(ImGuiStyleVar_TabRounding,   5.f);
        var(ImGuiStyleVar_FrameBorderSize, 0.f);
        var(ImGuiStyleVar_FramePadding,  Size{ 9.f, 4.f });
        var(ImGuiStyleVar_ItemSpacing,   Size{ 9.f, 6.f });
        var(ImGuiStyleVar_CellPadding,   Size{ 7.f, 4.f });
    }
    ~Theme() {
        ImGui::PopStyleVar(m_vars);
        ImGui::PopStyleColor(m_colors);
    }
    Theme(const Theme&) = delete;
    Theme& operator=(const Theme&) = delete;

private:
    struct Size {
        float X, Y;
        ImVec2 operator*(float unit) const { return ImVec2(X * unit, Y * unit); }
    };
    int m_colors = 0;
    int m_vars = 0;
};

inline const char* TextEnd(const char* label) {
    const char* id = std::strstr(label, "##");
    return id ? id : label + std::strlen(label);
}

inline void Section(const char* text) {
    ImGui::Dummy(ImVec2(0.f, 2.f));
    ImGui::PushStyleColor(ImGuiCol_Text, kGold);
    ImGui::SeparatorText(text);
    ImGui::PopStyleColor();
}

// Shows a hint while the item drawn last is hovered.
inline void Hint(const char* text) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) return;
    if (!ImGui::BeginTooltip()) return;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

// An on/off switch. `label` may be "##id" for a switch without a text.
inline bool Switch(const char* label, bool* value) {
    const float h = ImGui::GetFrameHeight();
    const float knobRoom = h * 0.74f;
    const float track = knobRoom * 1.8f;
    const char* end = TextEnd(label);
    const float gap = end > label ? ImGui::GetStyle().ItemSpacing.x : 0.f;
    const float wrap = (std::max)(40.f, ImGui::GetContentRegionAvail().x - track - gap);
    const ImVec2 text = end > label ? ImGui::CalcTextSize(label, end, false, wrap) : ImVec2(0.f, 0.f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float height = (std::max)(h, text.y + 4.f);

    const bool pressed = ImGui::InvisibleButton(label, ImVec2(track + gap + text.x, height));
    if (pressed) *value = !*value;
    const bool hovered = ImGui::IsItemHovered();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float top = at.y + (h - knobRoom) * 0.5f;
    const float r = knobRoom * 0.5f;
    const ImVec4 off(0.25f, 0.26f, 0.31f, 1.f);
    dl->AddRectFilled(ImVec2(at.x, top), ImVec2(at.x + track, top + knobRoom),
                      *value ? Fade(kGold, hovered ? 1.f : 0.85f) : Fade(off, hovered ? 1.f : 0.85f), r);
    dl->AddCircleFilled(ImVec2(*value ? at.x + track - r : at.x + r, top + r), r - 2.f,
                        *value ? Fade(ImVec4(0.12f, 0.11f, 0.09f, 1.f), 1.f) : Fade(ImVec4(0.68f, 0.68f, 0.72f, 1.f), 1.f));
    if (end > label) {
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                    ImVec2(at.x + track + gap, at.y + (height - text.y) * 0.5f),
                    ImGui::GetColorU32(ImGuiCol_Text), label, end, wrap);
    }
    return pressed;
}

// Puts the text of `label` on the left and the next item on the right, over the rest of the line.
inline void Row(const char* label) {
    const float x = ImGui::GetCursorPosX();
    const float room = ImGui::GetContentRegionAvail().x;
    const float split = (std::min)(room * 0.46f, ImGui::GetFontSize() * 21.f);
    ImGui::AlignTextToFramePadding();
    ImGui::PushTextWrapPos(x + split - 8.f);
    ImGui::TextUnformatted(label, TextEnd(label));
    ImGui::PopTextWrapPos();
    ImGui::SameLine();
    ImGui::SetCursorPosX(x + split);
    ImGui::SetNextItemWidth(-1.f);
}

// Tints the part of the slider drawn last between `from` and its value.
inline void Fill(float value, float from, float lowest, float highest) {
    const float range = highest - lowest;
    if (range <= 0.f) return;
    const auto part = [&](float v) { return std::clamp((v - lowest) / range, 0.f, 1.f); };
    const float a = part((std::min)(value, from)), b = part((std::max)(value, from));
    if (b - a < 0.002f) return;
    const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    const float w = hi.x - lo.x;
    const ImVec4 tint = value < from ? ImVec4(0.86f, 0.36f, 0.33f, 1.f) : kGold;
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(lo.x + w * a, lo.y), ImVec2(lo.x + w * b, hi.y),
                                              Fade(tint, 0.24f), ImGui::GetStyle().FrameRounding);
}

// A slider without a text of its own, filled from zero (or from its lowest value).
inline bool Bar(const char* id, float* value, float lowest, float highest, const char* format) {
    const bool changed = ImGui::SliderFloat(id, value, lowest, highest, format);
    Fill(*value, std::clamp(0.f, lowest, highest), lowest, highest);
    return changed;
}

inline bool Slider(const char* label, float* value, float lowest, float highest, const char* format) {
    ImGui::PushID(label);
    Row(label);
    const bool changed = Bar("##value", value, lowest, highest, format);
    ImGui::PopID();
    return changed;
}

inline bool Slider(const char* label, int* value, int lowest, int highest, const char* format = "%d") {
    ImGui::PushID(label);
    Row(label);
    const bool changed = ImGui::SliderInt("##value", value, lowest, highest, format);
    Fill(static_cast<float>(*value), static_cast<float>(lowest), static_cast<float>(lowest), static_cast<float>(highest));
    ImGui::PopID();
    return changed;
}

// A color square that opens the picker; with its text when `named`.
inline bool Swatch(const char* label, ImVec4* color, bool named = true) {
    ImGui::PushID(label);
    const bool changed = ImGui::ColorEdit4("##color", &color->x,
        ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_AlphaBar |
        ImGuiColorEditFlags_AlphaPreviewHalf);
    ImGui::PopID();
    if (named) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label, TextEnd(label));
    }
    return changed;
}

// Starts a grid whose cells hold one widget each: two columns, or one where the page is narrow.
inline bool BeginGrid(const char* id) {
    const int columns = ImGui::GetContentRegionAvail().x > ImGui::GetFontSize() * 34.f ? 2 : 1;
    return ImGui::BeginTable(id, columns, ImGuiTableFlags_SizingStretchSame);
}

} // namespace Ui
