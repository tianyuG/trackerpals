#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui.h"

namespace tp {

// Makes the tunes when a menu item is chosen; `left_out` counts files that
// were not indexed in time.
using TuneMaker = std::function<std::vector<QueueItem>(int& left_out)>;
// The menus the left stick opens in the file manager and search. `done` runs
// after tunes were added.
void add_to_playlist_menu(App& app, TuneMaker tunes, std::function<void()> done, MenuExtra extra);
void add_to_queue_menu(App& app, TuneMaker tunes, std::function<void()> done, MenuExtra extra);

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
std::unique_ptr<Screen> make_menu(App& app, const std::string& title, std::vector<MenuItem> items, MenuExtra extra = MenuExtra());
// Asks for a name or other text with the keyboard; `done` gets it.
std::unique_ptr<Screen> make_text_entry(App& app, const std::string& title, const std::string& text,
                                        std::function<void(const std::string&)> done);

}  // namespace tp
