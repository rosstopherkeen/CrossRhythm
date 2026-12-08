---
title: Website Sync
nav_order: 7.6
---

# Website Sync

**File Transfer > Sync to Website** sends the books you have finished, and the
book you are reading now, to websites you choose. It works with any site: the
firmware has no code for a particular one. It sends one documented JSON
message to the URL and token you set, and each site writes its own receiver
for it. This page is that contract.

Sync happens only when you open **Sync to Website**. The device joins Wi-Fi
the same way **Join Network** does, sends to every enabled site, shows one
result per site, and turns Wi-Fi off when you leave.

The entry is hidden when reading stats are off (Settings > System > Reading
Stats), because the finished-book list comes from them.

## Set up a site

Add sites in **Settings > System > Website Sync** or on the web portal's
Settings page (**File Transfer > Join Network**, then open the address shown).
The portal is easier for long tokens: paste them from your computer.

Each site has:

| Setting | Meaning |
| --- | --- |
| Site Name | Shown in lists and results. |
| Site URL | Where the device sends. `https://` is required, except `http://` to a home network address (10.x, 172.16-31.x, 192.168.x, or a `.local` name) for receivers you run at home. |
| Token | Sent as `Authorization: Bearer <token>`. Stored scrambled on the SD card, never shown again by the device or the portal. |
| Enabled | Off skips the site without deleting it. |
| Send Author, Send Start Date, Send Reading Time | Off leaves that field out of every book. |
| Send Covers | Off never uploads covers, even when the site asks. |

There is no limit on the number of sites.

### Token advice

Use a token made only for this receiver, one that can do nothing but accept
these messages. Never use a GitHub personal access token or any other key with
wide access: the device stores it on the SD card, and anyone who can read the
card and has the device can recover it.

### Privacy

The device sends book titles (always), and authors, start dates and reading
time unless you turn them off, plus your current reading streak, your reader
type (the time of day you read most), and the firmware version and board name.
Nothing else: no files, no reading positions, no Wi-Fi or account details.

## What the device sends

### 1. Books

```
POST <site url>
Authorization: Bearer <token>
Content-Type: application/json
User-Agent: CrossRhythm/<version> (<board>)
```

```json
{
  "schema": "crossrhythm.books/1",
  "device": { "firmware": "1.0.1", "board": "x4-pro" },
  "sentAt": "2026-11-30",
  "books": [
    {
      "key": "9f3c2a1b7e4d5f60",
      "title": "Dune",
      "author": "Frank Herbert",
      "started": "2026-10-02",
      "finished": "2026-11-14",
      "readingSeconds": 41230
    }
  ],
  "reading": {
    "key": "0123456789abcdef",
    "title": "Children of Dune",
    "author": "Frank Herbert",
    "started": "2026-11-20",
    "progress": 42,
    "readingSeconds": 5400
  },
  "stats": {
    "streakDays": 63,
    "readerType": "night",
    "readerLabel": "Nocturne Reader"
  }
}
```

- `books` holds **every** finished EPUB and XTC book on the device, newest
  finish first. TXT and Markdown books are never sent.
- `reading` is the most recently opened EPUB or XTC book that is not marked
  finished, with `progress` as a whole percent (0-100). It is left out when
  there is none.
- `stats` is the reading streak and reader type the home screen shows: every
  device's stats when synced stats from other devices are on the card,
  otherwise this device's. `streakDays` is the current streak in days (0 when
  there is none). `readerType` is the time of day with the most reading:
  `morning`, `afternoon`, `evening`, `night`, or `new` before any reading is
  recorded. `readerLabel` is the device's name for it (Dawn Reader, Day
  Reader, Dusk Reader, Nocturne Reader, New Reader); use `readerType` if you
  want your own wording.
- `key` is 16 lowercase hex digits.
- Dates are local calendar dates (`YYYY-MM-DD`) with no time or timezone.
- These fields can be missing: `sentAt` (the device clock has no date),
  `author`, `started` and `readingSeconds` (switched off, or not known),
  `finished` (no date recorded), `progress` (not known), `stats.streakDays`
  (the device clock has no date).

### 2. Covers (only the ones the site asks for)

After the books message, the device uploads the covers listed in the reply's
`needCovers`, one request per book, to the same URL:

```
POST <site url>
Authorization: Bearer <token>
Content-Type: image/jpeg | image/png | image/bmp
X-Book-Key: <key>
User-Agent: CrossRhythm/<version> (<board>)

<the image file>
```

The image is the book's original cover (JPEG or PNG) for EPUB books, or the
device's generated BMP for XTC books. A book whose cache has been cleared has
no cover on the device and is skipped. Tell the two request kinds apart by
`Content-Type`.

The first sync of a long list uploads many covers. If it is cut short, the
next sync simply uploads the ones the site still lists.

## What the site replies

To the books message:

| Reply | Device shows |
| --- | --- |
| `2xx` with `{ "accepted": <n>, "needCovers": ["<key>", ...] }` | "Synced n books", then uploads the listed covers |
| `2xx` without JSON or without `accepted` | "Synced n books" with n = books sent |
| `401` / `403` | "Token rejected" |
| other `4xx` / `5xx` with `{ "error": "<short text>" }` | that text, cut to fit |
| other `4xx` / `5xx` without JSON | `HTTP <code>` |

Leave out `needCovers`, or send `[]`, when you want no covers. To a cover
upload, reply with any `2xx`.

## Rules for receivers

- **Sending twice is harmless.** The same `key` means update that book, never
  add a copy.
- **Keys are not permanent.** A key is a hash of the book's cache folder on the
  device, so it changes if the book is downloaded again, moved, or read on
  another device. Also match books by title + author.
- **Keep your own history.** A book unmarked as finished on the device stops
  appearing; whether the site removes it is the site's choice.
- **Unknown `schema` major version:** reply `400` with an `error`; never guess.
- **Redirects:** the device follows at most one, and only to `https://` on the
  same host. Point the URL straight at the receiver.
- **Time limit:** each request times out after 15 seconds.

## Example receivers

In [`website-sync/examples/`](website-sync/examples/):

- `echo-receiver.py`: a test server for your computer. It prints every request
  and replies like a real site, so you can check your setup over home Wi-Fi
  (`http://<your computer's IP>:8787/`).
- `cloudflare-worker.js`: a Cloudflare Worker storing books and covers in KV.
- `netlify-function.mjs`: a Netlify Function storing them in Netlify Blobs.
- `github-relay-worker.js` + `github-books-workflow.yml`: GitHub's
  `repository_dispatch` needs its own request body, so a small Worker relays
  the message and a GitHub Action commits `books.json`.
