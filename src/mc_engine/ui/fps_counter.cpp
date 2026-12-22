#include "fps_counter.h"
#include "imgui_theme.h"

#if defined(LARECOMP_HAS_GPU)
#include "../../gpu/gpu.h"
#endif

#include <rex/cvar.h>
#include <rex/ui/imgui_dialog.h>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>

REXCVAR_DEFINE_BOOL(show_fps, false, "MCLA/Performance",
    "Show an FPS counter in a corner of the screen: frames shown per second (averaged over half a "
    "second; teal at 55 and up, yellow from 30, red below) and the average frame time. Counts the "
    "frames that reach the screen, frame generation's included.")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_STRING(show_fps_position, "top_left", "MCLA/Performance",
    "Corner of the FPS counter: top_left, top_right, bottom_left or bottom_right. The race "
    "position and the rear view mirror sit top right, the map and speedometer at the bottom.")
    .allowed({"top_left", "top_right", "bottom_left", "bottom_right"})
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

namespace mcla::ui {

namespace {

using Clock = std::chrono::steady_clock;

constexpr float kWindowSeconds = 0.5f;  // the average's span
constexpr double kGoodFps = 55.0;
constexpr double kWarnFps = 30.0;

// A small badge from the panels' chrome (imgui_theme.cpp BeginPanel), scaled down.
constexpr float kNumberSize = kBodySize;
constexpr float kLabelSize = 16.0f;
constexpr float kMargin = 12.0f;  // from the screen's edge: outside the game's title-safe HUD
constexpr float kBezel = 3.0f;
constexpr float kPadX = 10.0f;
constexpr float kPadY = 7.0f;
constexpr float kOuterRounding = 9.0f;
constexpr float kBodyRounding = 6.0f;

ImU32 g_text_color = 0;  // for DrawKerned's color callback

// The caps' top and bottom below the line's top: the face's caps sit low on
// their line, so rows of two sizes are lined up on these, not on the line box.
void CapSpan(ImFont* font, float px, float* top, float* bottom) {
  ImFontBaked* baked = font->GetFontBaked(px);
  const ImFontGlyph* cap = baked->FindGlyph('H');
  const float k = px / baked->Size;
  *top = cap ? cap->Y0 * k : 0.0f;
  *bottom = cap ? cap->Y1 * k : px;
}

float TextWidth(ImFont* font, float px, const char* text) {
  float width = 0.0f;
  KernedOrigins(font, px, text, &width, px * kBodyTracking);
  return width;
}

// `text` with its caps standing on `baseline`; `bold` draws it twice a pixel
// apart, as the game's heavier lettering.
void DrawCapsText(ImDrawList* draw, ImFont* font, float px, float x, float baseline,
              const char* text, ImU32 color, bool bold = false) {
  float top = 0.0f;
  float bottom = 0.0f;
  CapSpan(font, px, &top, &bottom);
  g_text_color = color;
  auto callback = [](size_t) { return g_text_color; };
  const ImVec2 at(x, baseline - bottom);
  DrawKerned(draw, font, px, at, text, callback, px * kBodyTracking);
  if (bold) {
    DrawKerned(draw, font, px, ImVec2(at.x + 1.0f, at.y), text, callback, px * kBodyTracking);
  }
}

class FpsCounterDialog final : public rex::ui::ImGuiDialog {
 public:
  explicit FpsCounterDialog(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {}

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (!REXCVAR_GET(show_fps)) {
      // Off: nothing measured, nothing drawn; the next time it is on starts over.
      primed_ = false;
      return;
    }
    Sample();
    Draw(io);
  }

 private:
  // Frames shown so far: the renderer's presents with the Plume renderer, else
  // this dialog's passes (the SDK draws its UI once per presented frame).
  uint64_t Frames() {
#if defined(LARECOMP_HAS_GPU)
    if (mcla::gpu::Enabled()) {
      return mcla::gpu::DisplayedFrames();
    }
#endif
    return ++passes_;
  }

  void Sample() {
    const Clock::time_point now = Clock::now();
    const uint64_t frames = Frames();
    if (!primed_) {
      primed_ = true;
      measured_ = false;
      since_ = now;
      since_frames_ = frames;
      return;
    }
    const double seconds = std::chrono::duration<double>(now - since_).count();
    if (seconds < kWindowSeconds) {
      return;
    }
    const uint64_t shown = frames - since_frames_;
    fps_ = double(shown) / seconds;
    frame_ms_ = shown ? seconds * 1000.0 / double(shown) : 0.0;
    measured_ = true;
    since_ = now;
    since_frames_ = frames;
  }

  void Draw(ImGuiIO& io) {
    MclaFonts& fonts = GetFonts();
    ImFont* font = fonts.body ? fonts.body : ImGui::GetFont();
    if (!font) {
      return;
    }

    char number[8] = "--";
    char ms_text[16] = "-- MS";
    ImU32 number_color = ImGui::GetColorU32(kColorTextDim);
    if (measured_) {
      std::snprintf(number, sizeof(number), "%d",
                    int(std::min(999L, std::lround(fps_))));
      if (frame_ms_ > 0.0) {
        std::snprintf(ms_text, sizeof(ms_text), "%.1f MS", std::min(frame_ms_, 999.9));
      }
      number_color = ImGui::GetColorU32(fps_ >= kGoodFps   ? kColorGood
                                        : fps_ >= kWarnFps ? kColorWarn
                                                           : kColorBad);
    }

    // Fixed slots, so the badge does not twitch as the digits change: the
    // number right-aligned in three digits' room, the time left-aligned.
    const float number_slot = std::max(TextWidth(font, kNumberSize, "000"),
                                       TextWidth(font, kNumberSize, number));
    const float number_width = TextWidth(font, kNumberSize, number);
    const float fps_width = TextWidth(font, kLabelSize, "FPS");
    const float time_slot = std::max(TextWidth(font, kLabelSize, "00.0 MS"),
                                     TextWidth(font, kLabelSize, ms_text));
    constexpr float kLabelGap = 5.0f;
    constexpr float kDividerGap = 9.0f;
    float cap_top = 0.0f;
    float cap_bottom = 0.0f;
    CapSpan(font, kNumberSize, &cap_top, &cap_bottom);
    const float cap_height = cap_bottom - cap_top;

    const float width = 2.0f * (kBezel + kPadX) + number_slot + kLabelGap + fps_width +
                        2.0f * kDividerGap + 1.0f + time_slot;
    const float height = 2.0f * (kBezel + kPadY) + cap_height;

    const std::string corner = REXCVAR_GET(show_fps_position);
    const bool right = corner == "top_right" || corner == "bottom_right";
    const bool bottom = corner == "bottom_left" || corner == "bottom_right";
    const ImVec2 p0(right ? io.DisplaySize.x - kMargin - width : kMargin,
                    bottom ? io.DisplaySize.y - kMargin - height : kMargin);
    const ImVec2 p1(p0.x + width, p0.y + height);

    // Under every ImGui window: a panel opened over the corner covers it.
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    // The frosted bezel and the dark glass, as on the game's panels.
    draw->AddRectFilled(p0, p1, IM_COL32(205, 205, 200, 64), kOuterRounding);
    draw->AddRect(ImVec2(p0.x + 0.5f, p0.y + 0.5f), ImVec2(p1.x - 0.5f, p1.y - 0.5f),
                  IM_COL32(236, 236, 230, 170), kOuterRounding, 0, 1.5f);
    draw->AddRectFilled(ImVec2(p0.x + kBezel, p0.y + kBezel),
                        ImVec2(p1.x - kBezel, p1.y - kBezel), IM_COL32(8, 8, 8, 232),
                        kBodyRounding);

    const float baseline = p0.y + kBezel + kPadY + cap_height;
    float x = p0.x + kBezel + kPadX;
    DrawCapsText(draw, font, kNumberSize, x + number_slot - number_width, baseline, number,
             number_color, true);
    x += number_slot + kLabelGap;
    const ImU32 dim = ImGui::GetColorU32(kColorTextDim);
    DrawCapsText(draw, font, kLabelSize, x, baseline, "FPS", dim);
    x += fps_width + kDividerGap;
    draw->AddLine(ImVec2(x, p0.y + kBezel + kPadY), ImVec2(x, baseline),
                  IM_COL32(236, 236, 230, 90), 1.0f);
    x += 1.0f + kDividerGap;
    DrawCapsText(draw, font, kLabelSize, x, baseline, ms_text,
                 ImGui::GetColorU32(kColorTextWhite));
  }

  bool primed_ = false;    // a sample window is open
  bool measured_ = false;  // one has closed: fps_ and frame_ms_ hold its result
  Clock::time_point since_{};
  uint64_t since_frames_ = 0;
  uint64_t passes_ = 0;
  double fps_ = 0.0;
  double frame_ms_ = 0.0;
};

std::unique_ptr<FpsCounterDialog> g_counter;

}  // namespace

void StartFpsCounter(rex::ui::ImGuiDrawer* drawer) {
  if (!drawer || g_counter) return;
  // For the whole session, idle while show_fps is off (as the controller toasts).
  g_counter = std::make_unique<FpsCounterDialog>(drawer);
}

} // namespace mcla::ui
