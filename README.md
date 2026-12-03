# SpeedyFTP

An FTP server for the Nintendo 3DS that keeps big transfers moving. SpeedyFTP
is a fork of [mtheall/ftpd](https://github.com/mtheall/ftpd) (v3.2.2), built
for multi-gigabyte files like disk images, where stock ftpd's speed tends to
swing from 1 MB/s down to 0 B/s and back.

SpeedyFTP is 3DS only. ftpd's NDS code is still in the tree, but SpeedyFTP
doesn't build, test or release for the NDS. The Switch version has been removed.

## Download

Get these from [Releases](https://github.com/Octoblimp/SpeedyFTP/releases):

| File              | How to run it                                   |
|-------------------|-------------------------------------------------|
| `SpeedyFTP.cia`   | Install with FBI; it shows up on the HOME Menu  |
| `SpeedyFTP.3dsx`  | Put it in `/3ds/` and start it from the Homebrew Launcher |

The CIA has its own title ID, so it installs alongside stock ftpd, and FBI
shows its version. Settings are shared with ftpd (`/config/ftpd/ftpd.cfg`),
and the port is still 5000.

## What's different from ftpd

**Disk I/O has its own thread.** In ftpd, the thread that services the sockets
also writes to the SD card. One slow SD write (they can take hundreds of
milliseconds) means nothing reads the socket for that long. The TCP window
fills, your PC stops sending and backs off, and the speed graph drops to 0 B/s.
SpeedyFTP passes binary uploads and downloads through a 2 MiB ring of 256 KiB
chunks, and a worker thread moves those chunks to and from the card. The network
side only copies memory, so it never waits on the disk.

**The network thread comes before the UI.** ftpd ran its server thread at a lower
priority than the UI thread on the same core, so every UI frame was time nobody
serviced the sockets. SpeedyFTP's server thread runs ahead of the UI. It spends
most of its time blocked on the network, so the UI still runs smoothly. On a
New 3DS, the disk worker gets the third CPU core to itself.

**Socket buffers sized for the 3DS.** Measured on hardware: 32 KiB data socket
buffers upload at about 2.5 MB/s, while 64 KiB and up make uploads crawl at
13-70 KiB/s. The 3DS socket pool grows from 1 MiB to 4 MiB.

**"226 OK" means the file is on disk.** ftpd confirmed an upload before
flushing the last of it, so a client checking the size right away could see a
short file. SpeedyFTP replies only after the final flush, and reports a write
error (such as a full card) instead of a false success.

**Canceled transfers stop right away.** When your client cancels or drops the
connection, SpeedyFTP notices at once, keeps every byte it received (so the
client can resume with REST, which most do automatically) and finishes writing
in the background while it serves the next request.

**Parallel transfers that don't take the console down.** The 3DS network
service only has room for a handful of connections: measured on hardware, a
fifth transfer at once fails. SpeedyFTP serves up to 4 connections at once;
any more wait to be let in until one finishes. If a connection still runs
short of socket memory, SpeedyFTP keeps retrying for a few seconds instead of
failing the transfer.

**A hiccup doesn't drop everyone.** In ftpd, one failed `accept()` or `poll()`
(the 3DS runs short of socket memory now and then) tore down every session
and the listener, and a failed re-bind could leave the port refusing all
connections until the app was restarted ([ftpd #223](https://github.com/mtheall/ftpd/issues/223)).
SpeedyFTP retries those instead, as proposed in
[ftpd #221](https://github.com/mtheall/ftpd/pull/221).

**Listings survive bad dates.** Some SD card folders (No-Intro ROM sets are a
known case) have corrupt file dates that came out as years like 65196 and
broke FileZilla and WinSCP ([ftpd #201](https://github.com/mtheall/ftpd/issues/201)).
Those now list as 1970.

**START asks before cutting a transfer short.** If a transfer is running,
START (or Menu, Quit) asks first; press START again to quit anyway
([ftpd #122](https://github.com/mtheall/ftpd/issues/122)).

**Checksums.** `XCRC` and `HASH` (CRC32) let a client check a file without
downloading it ([ftpd #120](https://github.com/mtheall/ftpd/issues/120)). They
run off the network thread, so other transfers keep going meanwhile.

**STOU works.** It stores the upload under a name nothing in the folder has
yet (`name`, `name.1`, `name.2`, ...) and says which in its `150 FILE:` reply.

ASCII-mode and MODE Z transfers, directory listings and everything else behave
as they do in ftpd.

## Tips

- Use **binary** mode for anything that isn't plain text.
- Parallel transfers share the 3DS's Wi-Fi, so they don't add speed. One or
  two at a time is best. FileZilla's default of 2 transfers (plus its browsing
  connection) fits; don't set it above 3 (Settings, Transfers, Maximum
  simultaneous transfers).
- Your SD card sets the upload speed for new files as much as Wi-Fi does. A
  slow card shows up as the speed dropping once the 2 MiB buffer is full.

## Controls

| Button       | Action                                               |
|--------------|------------------------------------------------------|
| L / ZL       | Scroll the log up (stops it following new lines)     |
| R / ZR       | Scroll the log down                                  |
| X            | Follow the newest log lines again                    |
| Y            | Toggle the menu                                      |
| SELECT       | Toggle the backlight                                 |
| START        | Exit (asks first if a transfer is running)           |

While the menu or a window is open, the buttons work as standard
[Dear ImGui](https://github.com/ocornut/imgui) controls: A activates, B
closes, X edits text, the D-Pad moves and the Circle Pad scrolls.

The `/devZero` path is a fake file for testing network speed with no SD card
involved:

```sh
curl ftp://<3ds-ip>:5000/devZero -o /dev/null      # download speed
curl -T /dev/zero ftp://<3ds-ip>:5000/devZero      # upload speed
```

## Supported commands

ABOR, ALLO (no-op), APPE, CDUP, CWD, DELE, FEAT, HASH (CRC32), HELP, LIST,
MDTM, MKD, MLSD, MLST, MODE, NLST, NOOP, OPTS, PASS, PASV, PORT, PWD, QUIT,
REST, RETR, RMD, RNFR, RNTO, SITE, SIZE, STAT, STOR, STOU, STRU (no-op), SYST,
TYPE, USER, XCRC, XCUP, XCWD, XMKD, XPWD, XRMD

### SITE commands

| Command              |                          |
|----------------------|--------------------------|
| SITE HELP            | Show help                |
| SITE USER <NAME>     | Set username             |
| SITE PASS <PASS>     | Set password             |
| SITE PORT <PORT>     | Set port                 |
| SITE HOST <HOSTNAME> | Set mDNS hostname        |
| SITE DEFLATE [0-9]   | Set deflate level        |
| SITE MTIME [0\|1]    | Set getMTime<sup>1</sup> |
| SITE SAVE            | Save config              |

<sup>1</sup>Enabling gives listings real timestamps, at the cost of slower
listings.

## Building

You need [devkitPro](https://devkitpro.org/wiki/Getting_Started) with
`3ds-dev 3ds-curl 3ds-jansson patch` installed. From devkitPro's msys2 shell:

```sh
tools/build-3ds.sh                                # dist/SpeedyFTP.3dsx
MAKEROM=... BANNERTOOL=... tools/build-3ds.sh     # also dist/SpeedyFTP.cia
```

makerom and bannertool aren't in devkitPro's repos; point `MAKEROM` and
`BANNERTOOL` at your copies. The version comes from `SPEEDYFTP_VERSION` in
`CMakeLists.txt` and is stamped into the title bar, the 3dsx and the CIA.

The icon and banner are drawn by `tools/make-art.py` (needs Pillow and a bold
TTF font).

## Credits and license

SpeedyFTP is built on [ftpd](https://github.com/mtheall/ftpd) by Michael
Theall and its contributors, and like ftpd it is licensed under the GNU GPL
v3 (see [LICENSE](LICENSE)).

## AI Disclosure

Claude Opus 5.5 was used to help make this project possible. Specifically, it found why ftpd's transfers stall on the 3DS and rewrote its transfer path, measured speeds and checked fixes on my console through Luma3DS's GDB stub, and made the icon and banner, then I tested every release by myself on real hardware.
