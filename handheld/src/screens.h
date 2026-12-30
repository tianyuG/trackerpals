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
// Info and artist notes for a file; subsong -1 means the file as a whole.
std::unique_ptr<Screen> make_info(App& app, const std::string& path, int subsong, bool notes);
std::unique_ptr<Screen> make_visualizer(App& app);
std::unique_ptr<Screen> make_search(App& app);
std::unique_ptr<Screen> make_settings(App& app);
std::unique_ptr<Screen> make_library(App& app);
std::unique_ptr<Screen> make_menu(App& app, const std::string& title, std::vector<MenuItem> items);

}  // namespace tp
