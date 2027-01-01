// Finds the picture of the box that the disk in the drive came in. Without the
// user doing anything:
//   1. a picture beside the disk, "Lemmings.jpg" for "Lemmings (Disk 1).adf"
//   2. a copy of an earlier download, in /iGotek/Covers on the card
//   3. the collection of box pictures of libretro, over the internet
#pragma once

#include "igotek/view.h"

namespace igotek {

struct CoverCalls {
    std::function<View()> view;
    // Does something in the task that owns the card, and waits for it
    std::function<void(const std::function<void()> &)> run;
    Card &card;
};

void start_covers(CoverCalls calls);
// Of the disk in the drive, null if there is none (yet)
std::shared_ptr<const Cover> find_cover_of(const DriveState &drive, const LibraryView &library);

}  // namespace igotek
