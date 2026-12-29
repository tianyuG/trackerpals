#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui.h"

namespace tp {

std::unique_ptr<Screen> make_browser(App& app);
std::unique_ptr<Screen> make_now_playing(App& app);
std::unique_ptr<Screen> make_queue(App& app);
std::unique_ptr<Screen> make_playlists(App& app);
std::unique_ptr<Screen> make_pick_playlist(App& app, std::function<void(long)> on_pick);
std::unique_ptr<Screen> make_settings(App& app);
std::unique_ptr<Screen> make_library(App& app);
std::unique_ptr<Screen> make_menu(App& app, const std::string& title, std::vector<MenuItem> items);

}  // namespace tp
