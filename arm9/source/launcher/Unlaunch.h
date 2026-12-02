#pragma once

#include <string>

// Returns false if the path cannot be encoded. On success, reboots into Unlaunch.
bool bootUnlaunchPath(const std::string& path);
