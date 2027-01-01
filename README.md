# iGotek

iGotek replaces the USB stick in a Gotek floppy emulator running
[FlashFloppy](https://github.com/keirf/flashfloppy). Pick a disk on a touch
screen or in the browser, and the Gotek has it a moment later. It is made with
the Amiga in mind.

The board with the touch screen inserts disks from its SD card (FAT32 or exFAT). The
other one has a single disk that you send to it.

<p>
<img src="images/display.png" width="49%" alt="The touch screen: disk 2 of a game in the drive, and the disks on the SD card">
<img src="images/web.png" width="49%" alt="The same in the browser">
<img src="images/display-gotek.png" width="49%" alt="The settings of the Gotek on the touch screen">
<img src="images/web-gotek.png" width="49%" alt="The settings of the Gotek in the browser">
</p>

The touch screen is on the left, the browser on the right.

## Hardware

| | Guition JC3248W535C | ESP32-S3 Super Mini |
|---|---|---|
| Control | 3.5" touch screen and browser | browser |
| Disks | library on SD card | one disk at a time |

Either board plugs into the Gotek's USB port in place of the stick.

## Installing

Open <https://reinauer.github.io/iGotek/> in Chrome or Edge, connect the board
by USB and click Install.

## Wi-Fi

At the first start iGotek opens its own network, `iGotek-` and four characters.
Join it with a phone or computer, and a page opens where you choose your own
Wi-Fi. If it does not open, go to <http://192.168.4.1>.

- With a touch screen: scan the code on the screen, or type the password shown.
- Super Mini: the password is `amiga-gotek`.

After that, iGotek is at `http://igotek-xxxx.local`, with the same four
characters. There you can insert disks, add new ones to the SD card, install
updates and read the messages. Under Gotek are the settings of the Gotek itself,
such as the type of its display.

Everybody in your Wi-Fi can do so, unless you set a password under Device. Then the
browser asks for it, and the user name is `igotek`. The touch
screen does not need it. If you forget it, hold the button BOOT on the board for five
seconds while iGotek is running, or put an empty file called `remove-password` on the
SD card. This is for the people in your own Wi-Fi: the connection is not encrypted, so
do not make iGotek reachable from the internet.

If you have more than one, give them names under Device on the page. One called
"Amiga 4000" is then at `http://amiga-4000.local`.

To choose another Wi-Fi, use Settings on the touch screen or Device on the page. If
your network has several access points, iGotek changes to a better one when the signal
is weak.

Both can look like AmigaOS, or as if they were made of gel. This is called Style, in
the same two places.

<p>
<img src="images/display-gel.png" width="49%" alt="The touch screen in the Gel style">
<img src="images/web-gel.png" width="49%" alt="The web page in the Gel style">
</p>

## Disks

iGotek shows the folders of the SD card as they are. One tap inserts a disk. All
disks of a game are in the drive together if their names say so: `Lemmings (Disk 1
of 2).adf` or `Lemmings (01).adf`. The arrows change between them.

- **ZIP files** with a disk in them, as in the TOSEC collection, are inserted like
  disks. iGotek unpacks them to `iGotek/Unpacked`, which takes about two seconds,
  and removes the disk from there when another one goes in. If the Amiga has written
  to it, it stays. The ZIP file never changes. Only the first disk in it is used.
- **Large folders**, such as all games of the TOSEC collection, have one row for
  each game. If there are several versions, a tap shows them, and "All files" at
  the end shows every single disk. Slide along the letters beside the list to get to
  another part of it. iGotek remembers what is in a large folder, so only the first
  time takes a while, and it notices by itself when you have added something.
- **Search** finds disks and folders all over the card. Every word must be in the
  name or in the names of the folders around it.
- **Favorites** and **recent disks** are on top of the card's folders. They are
  text files on the card, `iGotek/Favorites.txt` and `iGotek/Recent.txt`.
- **Restore original:** before the Amiga writes to a disk for the first time,
  iGotek keeps a copy in `iGotek/Originals`. This brings it back.
- **[AutoSwap](https://github.com/keirf/flashfloppy-autoswap) games** change their
  disks by themselves, without anything to set up. Use the names they come with.

The Super Mini has no card, but keeps **one disk**, also without power. Add another
on the web page, and it takes the place of the old one. There is room for 880 KB
disks, but not for HD. ZIP files work here, too. iGotek saves what the Amiga writes a few seconds later, and a
new disk in about ten seconds. Until then the page says to leave the power on.
Download gets the disk back, with all changes. The board needs PSRAM for this, which
some have not.

On the touch screen, `...` beside Eject leads to favorites and Restore. Settings has
a button that turns the picture, for a screen that stands upright.

## Updates

iGotek looks on GitHub once a day for new versions of itself and of FlashFloppy.
Nothing is installed until you say so, under Device on the web page or in Settings
on the touch screen. The Gotek gets its update over USB, without pressing buttons
on it. This needs [our FlashFloppy](https://github.com/reinauer/flashfloppy/tree/igotek)
on the Gotek already, and a disk in the drive.

A Gotek with standard FlashFloppy can get ours from iGotek, too:
with "Put our FlashFloppy on the Gotek" under Device. Then hold both of its buttons,
or its knob, while you switch it on. Its bootloader stays the old one, so later
updates need the buttons as well.

For a Gotek without FlashFloppy or without buttons, or to replace the bootloader, each
[release](https://github.com/reinauer/iGotek/releases) has `.hex` files with both the
bootloader and FlashFloppy: `at415-st105` for the chips AT32F415 and STM32F105, and
`at435` for AT32F435. They need a programmer, such as an ST-Link, or the tool of the
chip's maker and a USB cable. FlashFloppy
[explains how](https://github.com/keirf/flashfloppy/wiki/Firmware-Programming).

Ours also repairs an error that is in standard FlashFloppy up to at least 3.44: when
the Amiga writes a lot at once, a few blocks on the disk can end up wrong. We have
[sent the repair](https://github.com/keirf/flashfloppy/pull/1141) to FlashFloppy.

If a new version of iGotek does not start properly, the old one comes back by
itself. The web page can also install a file, such as your own `igotek.bin`. With
"Experimental builds" it offers the last build from `main`, if that is newer than the
release. The page for installing has the same choice.

## Box pictures

With a touch screen, iGotek shows the box of the game in the drive. It goes by the
name of the disk, fetches the picture from the
[libretro collection](https://github.com/libretro-thumbnails/Commodore_-_Amiga),
and keeps it on the SD card in `iGotek/Covers`. To use your own, put
it beside the disk under the same name: `Lemmings.png` or `Lemmings.jpg`.

## Building

With [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v5.5.7/esp32s3/get-started/)
5.5:

    . ~/esp/esp-idf/export.sh
    ./build.sh super-mini              # or jc3248
    ./build.sh super-mini flash

To install your own build from the browser, on the same page as above:

    installer/make.py --serve

iGotek takes over the USB port. To install again, tap Enter beside Install mode
in the settings on the touch screen. Or hold BOOT, press and release
RESET, then let go of BOOT. Messages appear on the serial pins (TX, 115200 baud)
and on the web page.

To work on the web pages without a board, run `test/web/fake_igotek.py`,
or `test/web/fake_igotek.py 8033 super-mini` for the one without a card.

The parts that do not need a board are tested on a PC:

    cmake -S test/host -B build-host && cmake --build build-host
    ctest --test-dir build-host

The pages of the touch screen are tested there, too, and drawn as pictures:

    cmake -S test/screen -B build-screen && cmake --build build-screen
    build-screen/screens <folder for the pictures>

## License

iGotek is under the [MIT License](LICENSE). The software by others inside it, and
inside the update for the Gotek, is listed in
[THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt). After updating a library, run
`installer/make_notices.py`.

The busterlabs name and logo are not under the MIT License. They are on the start
screen (`components/screen/art/splash.svg`, `components/screen/src/splash_image.c`)
and on the web pages. Please leave them out of versions that you change and pass on.
