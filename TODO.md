# TODO

Pending actions that are not done yet. Remove an item once it is resolved.

## Website Sync: only 13 of 22 covers uploaded

Raised 2026-12-05 during the X4 Pro device test of Sync to Website. Everything
else in that test passed.

**What happened:** syncing to `docs/website-sync/examples/echo-receiver.py`
with `--want-covers` (it asks for every finished book's cover) uploaded 13 of
the 22 covers asked for. All 13 were JPEGs.

**Likely cause (not confirmed):** the device only uploads a cover it already
has as a file in the book's cache folder `.crosspoint/epub_<hash>/`:
`cover_src.jpg` or `cover_src.png` for EPUB, `cover.bmp` for XTC
(`findCoverFile()` in `src/activities/network/WebsiteSyncActivity.cpp`). A book
without one is skipped with no log line. An EPUB only gets `cover_src.*` once
the device has drawn its cover or thumbnail on firmware that writes that file
(`Epub::ensureCachedCoverImage()` in `lib/Epub/Epub.cpp`). Books also have no
cover file if their cover is not JPEG/PNG, they have no cover, or their cache
was cleared.

**Other possibility:** a cover upload failed and stopped the rest. The serial
log then shows `Cover upload stopped`. The device's result screen shows
"13 of 22" either way.

**To check:**
- Mount the SD card (or use USB Drive mode) and see which of the 9 missing
  books' cache folders have no `cover_src.*`. The missing keys are the `books`
  keys in the receiver's printout with no matching file in its `covers/`
  folder.
- Or take a serial log during a sync:
  `~/.platformio/penv/bin/pio device monitor -e x4-pro`

**Fix options (to decide):**
- Log each skipped cover with its book key and the reason. Small change.
- Make the missing cover file during sync by opening the book and saving its
  cover first. Bigger: costs time and memory for each book.
