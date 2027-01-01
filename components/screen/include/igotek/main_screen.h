// The drive, and the disks on the card. Needs only LVGL.
#pragma once

#include <array>
#include <functional>
#include <string>

#include "igotek/view.h"
#include "lvgl.h"

namespace igotek {

struct MainCalls {
    // With a game: only its versions, or all its files
    std::function<void(const std::string &path, const std::string &game, bool all_files)> open_folder;
    std::function<void(const std::string &path)> insert;
    std::function<void(int by)> step;  // to another disk of the set
    std::function<void()> eject;
    std::function<void()> insert_test_disk;   // offered while there is no card
    std::function<void(LibraryView::List)> open_list;
    // Other pages, filled in by the screen
    std::function<void()> settings, disk_page, search_page;
};

class MainScreen {
public:
    MainScreen(lv_obj_t *parent, MainCalls calls);
    ~MainScreen();
    void update(const View &view);

private:
    static constexpr int kRows = 8;    // one more than can be in sight
    struct Row {
        MainScreen *screen;
        lv_obj_t *box, *name, *from, *info;
        int index = -1;
        FolderRow entry = {};
    };

    void build_drive(lv_obj_t *parent);
    void build_list(lv_obj_t *parent);
    void show_folder(const Folder *previous);
    void place_rows(bool refresh);
    void fill_row(Row &row);
    void build_letters(lv_obj_t *parent);
    void slide(lv_event_t *e);
    int letter_in_sight() const;
    void tap(const Row &row);

    static void draw_disk(lv_event_t *e);
    static void draw_bar(lv_event_t *e);
    static void draw_icon(lv_event_t *e);
    static void draw_letters(lv_event_t *e);

    MainCalls calls_;
    View view_;
    lv_image_dsc_t cover_ = {};
    lv_obj_t *floppy_, *title_, *note_, *activity_, *bar_, *set_box_, *set_text_, *button_, *button_text_, *more_;
    lv_obj_t *back_, *folder_, *glass_, *list_, *end_, *message_;
    lv_obj_t *strip_, *big_, *big_text_;   // the letters beside the list
    int list_width_ = 0, list_height_ = 0;
    std::vector<LibraryView::List> lists_;   // rows above the folder
    std::array<Row, kRows> rows_;
    std::vector<uint32_t> letters_;    // see Folder
    int letter_ = -1;                  // in sight
    uint32_t last_scroll_ = 0;
    bool stopped_list_ = false;        // this touch only stopped the moving list
    int track_ = 0;
    bool writing_ = false;
};

}  // namespace igotek
