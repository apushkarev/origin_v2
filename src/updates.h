#pragma once

namespace origin {
class Window;
// Only for interactive sessions. Never called for CLI renders or snapshots.
void startUpdates(Window &window);
}
