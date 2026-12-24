// The homebrew on the SD card (.wuhb and .rpx under wiiu/apps), for the Games section.
#pragma once

#include <string>
#include <vector>

#include "screens/game_library.hpp"

namespace homebrew {

// `sd` is the SD card's folder; `icons` is where icons taken out of .wuhb files are kept; `skip` is a file to leave out (this app).
std::vector<game_library::Game> scan(const std::string& sd, const std::string& icons, const std::string& skip);

}
