#pragma once

bool hasDsiMenuLauncher();
// Call prepare before touching the boot request. A cancelled launch is handled.
bool launchDsiMenu(bool (*prepare)(bool patched));
