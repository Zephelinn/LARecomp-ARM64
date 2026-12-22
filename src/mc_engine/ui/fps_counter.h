#pragma once

#include <rex/ui/imgui_drawer.h>

namespace mcla::ui {

// The FPS counter: a small badge in the panels' bezel and glass, frames per
// second (averaged over half a second, colored by health) and the average frame
// time. show_fps turns it on (SETTINGS > PERFORMANCE > FPS COUNTER),
// show_fps_position picks the corner; both live. With the Plume renderer it
// counts the images handed to the window (gpu.h DisplayedFrames, generated
// frames included); otherwise the SDK's UI passes, one per presented frame.
// UI thread, once, after the drawer exists.
void StartFpsCounter(rex::ui::ImGuiDrawer* drawer);

} // namespace mcla::ui
