// What can be done with the disk in the drive, and the search. Need only LVGL.
#pragma once

#include <functional>
#include <string>

#include "igotek/view.h"
#include "lvgl.h"

namespace igotek {

struct DiskCalls {
    std::function<void(const std::string &path, bool on)> set_favorite;
    std::function<void()> restore;
    std::function<void()> back;        // filled in by the screen
};

class DiskScreen {
public:
    DiskScreen(lv_obj_t *page, DiskCalls calls);
    void update(const View &view);

private:
    DiskCalls calls_;
    std::string path_;
    bool favorite_ = false;
    uint32_t asked_ = 0;               // when "Restore" was tapped once
    lv_obj_t *title_, *folder_, *favorite_text_, *changed_, *restore_, *restore_text_;
};

class SearchScreen {
public:
    SearchScreen(lv_obj_t *page, std::function<void(const std::string &words)> search, std::function<void()> back);

private:
    // Draws all keys itself: 40 buttons would take too much memory
    int key_at(const lv_point_t &p) const;
    lv_area_t area_of_key(int key) const;
    void press(int key);
    static void draw_keys(lv_event_t *e);

    std::function<void(const std::string &)> search_;
    std::function<void()> back_;
    std::string words_;
    int down_ = -1;
    lv_obj_t *text_, *keys_;
};

}  // namespace igotek
