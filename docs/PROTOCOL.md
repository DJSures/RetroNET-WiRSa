# PC RetroNET client protocol

The protocol between the home server and the native clients. It is made for computers with little
memory and a Winsock 1.1 stack, and it can be tried by hand with Telnet.

- TCP, port 1993. The client sends one command per line and waits for the reply before sending the next.
- Text is Windows-1252. The client ends lines with CR LF. The server accepts a bare LF.
- Fields in replies are separated by a tab.
- The server closes a connection after 30 minutes without a command.
- Use a second connection for downloads, so that browsing stays possible during a transfer.

## Replies

| First characters | Meaning |
| --- | --- |
| `200 text` | Done. `text` is the answer. |
| `202 text` | Answer to `FOLD`: not finished. Send the same command again. |
| `210 text` | A list follows, one entry per line. A line with a single `.` ends it. A line that starts with a dot is sent with an extra dot in front. |
| `250 length` | Exactly `length` raw bytes follow, without a line end after them. |
| `251 length` | Answer to `SAVE`: `length` bytes are now in the file. Nothing follows. |
| `401 text` | An access code is needed. Send `PASS`. |
| `403 text` | Answer to `SAVE`: this server shares no disk with the client. |
| `500 text` | It did not work. `text` can be shown to the user. |
| `502 text` | Unknown command. |

## Commands

| Command | Reply |
| --- | --- |
| `HELLO info` | `200` and the server's name. `info` is free text: version, system and screen size. Send it first. |
| `PASS code` | `200` when the access code is right. |
| `NOOP` | `200`. Keeps a quiet connection open. |
| `MOTD` | A list with the welcome text. For a client that named an older version than the server's in `HELLO`, it begins by saying so. |
| `STATS` | `200`, then the number of titles and places in the software reference, and of repositories in use. |
| `WARP [platform]` | Random titles from anywhere in the reference, in the form that `FIND` uses. |
| `CATS [node]` | A list of sections: `node`, `1` if it has sections of its own, name, `1` if `FOLD` works for it. Without a node, the top level. |
| `FOLD node` | `200`, then an id, the number of files, their size in bytes, and a name. See below. |
| `LIST page node` | A list of titles in a section from A to Z, in the form that `FIND` uses. Pages start at 1. The page may carry an order, see below. |
| `FIND page text` | A list: titles that begin with the text first, then the others, each from A to Z. The first line is `1` if there are more pages, then notices. Every other line is id, title, year, platform, source. The page may carry an order, see below. |
| `INFO id` | A list: `Name: value` lines, an empty line, then the description wrapped at 72 columns. |
| `SRCS id` | A list of files: index, `1` if the server can fetch it, size in bytes, name. |
| `IMG id n width height colours` | `250` and an uncompressed Windows BMP, no larger than asked for. `n` counts from 0. `colours` is 2, 16 or 256. |
| `PREP id file` | `200` and a job number. The server starts to fetch, scan and unpack that file. |
| `STAT job` | `200` and `READY`, `FAILED` or `BUSY`, a percentage, and a message. |
| `FILES job` | A list: number, size, DOS path. Number 0 is the original file. The others are its unpacked contents. |
| `LOOK job page [place]` | A list of what is in a file, a folder, an archive or a disk image, without a transfer. See below. |
| `READ job page place` | A list with a file as text, wrapped at 80 columns, or as a hexadecimal view if it is not text. See below. |
| `GET job number offset` | `250` and the file from `offset` to its end. |
| `SAVE path GET ...`, `SAVE path IMG ...` | `251`. Puts what `GET` or `IMG` would send into a file on the shared disk, see below. |
| `QUIT` | `200`, then the server closes the connection. |

The page of `LIST` and `FIND` may be followed by a slash and an order: `LIST 2/oldest *:games`. The orders are
`title`, `oldest`, `newest`, `platform`, `maker`, `source` and `random`. Within each, titles run from A to Z.
What is not known comes last. Lists by maker have a sixth field with the maker.

`random` picks other titles from the section every time. Ask for page 1 again to get more. It is also the only
order in which `LIST` accepts a node that ends in `:`, and then it picks from the whole source.

A platform may follow the order: `FIND 1/best/MS-DOS keen`. Titles that are known to need something else are left out.
Those that name no platform stay in the answer of `FIND`.
`LIST` does this for games, applications, utilities, drivers and programming only. Discs, magazines and the folders of
one repository are shown as they are.

A letter may follow the platform, which may be empty: `LIST 1/title//m *:games`. The list then runs from A to Z and
begins with the first title from that letter on. Its pages count from there.

## Whole folders

`FOLD` counts what is in a folder of a disc and in all folders below it. Nothing is downloaded, so the client can show
the figures and ask first. `PREP` with the id and file 0 then fetches everything as one download, unpacked like any other.

- `202` means that the server is still counting. Two fields follow: files and bytes so far. Send `FOLD` again, about once a
  second, until the answer is another one. To give up, stop sending it.
- The size is a sum of rounded figures, so call it "about". It is 0 when the site names no sizes.
- `500` says why a folder cannot be had whole, for example because it is larger than the limit in the settings of the server.
- `Browse: node` in `INFO` always names a section that `FOLD` accepts.

## Looking inside

`LOOK` and `READ` need a job that is `READY`. The server opens everything itself, so the client only shows lines.

- The first line of `LOOK` is `1` if there are more pages, the number of entries, and a title. Every other line is
  a kind, a place, size in bytes and name. The kind is `D` for a folder, `A` for an archive or disk image, `T` for
  text and `B` for anything else.
- A place is a name the server made up. Send it back as it came: to `LOOK` for `D` and `A`, to `READ` for `T` and
  `B`. Archives inside archives work the same way, up to eight deep. `LOOK` without a place starts at the top.
- The first line of `READ` is `1` if there are more pages, `T` or `B`, size in bytes, and the name. The text follows
  in the character set of DOS (code page 437).

The server asks the website for all of these lists. If it does not answer, `LIST`, `FIND` and `WARP` send an empty
list with a notice, and `CATS` with a node answers `500`.

Two lines in `INFO` are meant for the program and not for the user. `Pictures: n` gives the number of
pictures. `Browse: node` names the section to open when the title is a disc with folders.

## The shared disk

In the "try it" package the client runs in DOSBox on the same computer as the server, and the modem of DOSBox is slow.
There the server can write to the folder that is drive C: (`RetroNet:TryDrive`). `SAVE \DOWNLOAD\KEEN\KEEN1.EXE GET 12 1 0`
puts file 1 of job 12 there.

- The path has no drive, and only names that DOS accepts. The client creates the file first, and closes it.
- The server refuses connections from other computers, and paths that lead out of the folder.
- After `403` or `502` the client uses `GET` and `IMG` alone. After `500` it does so for this file.

## Over a serial cable

The WiRSa server (`src/firmware/wirsa`) speaks the same protocol over a serial cable, and the clients call it when the address
of the server is a port, such as `COM1` or `COM2:57600`. The home server for Windows and Linux does not: its serial
ports have the board for terminal programs.

The cable needs three wires: transmit, receive and ground. 8 data bits, no parity, 1 stop bit, no flow control. `cable.c` in
`src/client/win` is the code of both sides. It gives two calls at a time, 0 for browsing and 1 for downloads, each a
stream of bytes like a TCP connection.

Everything travels in frames:

| Bytes | Contents |
| --- | --- |
| `7E` | Begin |
| 1 | Kind in the upper four bits, number of the call (0 or 1) in the lower ones |
| 1 | Id of the call, picked by the caller, so that remains of an earlier call are recognised |
| 1 | Number of this part, counted from 0 and beginning again after 255 |
| 1 | The next part the sender of the frame expects |
| 1 | The limit: the first part the sender of the frame has no room for |
| 0 to 128 | Data |
| 2 | Checksum of everything after the first `7E`: CRC-16/X.25, low byte first |
| `7E` | End |

The bytes `7E`, `7D`, `11` and `13` between begin and end are sent as `7D` and the byte XOR `20`. A frame with a wrong
checksum is dropped.

| Kind | Name | Meaning |
| --- | --- | --- |
| 1 | CALL | The client calls. It repeats this until there is an answer, for 15 seconds. |
| 2 | ACCEPT | The server takes the call. |
| 3 | DATA | A part of the stream |
| 4 | END | The stream ends here. It has a number like a part. |
| 5 | STATE | Only the receipt and the limit, when there is no data to send with them |
| 6 | ASK | Asks for a STATE after five seconds of silence |
| 7 | AGAIN | A part is missing. Everything from the expected one on is to be sent again. |
| 8 | GONE | The call does not exist, or is over at once. |

A sender keeps parts until the other side expects a later one, never goes beyond the limit, and has at most 3 + speed / 2800
parts under way. Without a receipt it repeats them after a while, with growing pauses. A client gives a call up after 30
seconds of silence, the server after 60.

The server finds the speed by itself: when what arrives makes no sense and nobody has called, it tries the next one. ENTER, sent by a
terminal program, brings the menu from which the clients can be downloaded.

## Rules for clients

- Treat a node as opaque text, except that one ending in `:` holds sections and no titles.
- Refuse any path from `FILES` that is absolute, or contains `:` or `..`.
- To resume, send `GET` with the length of the partial file. If the server no longer knows the job, send `PREP` again.
- Never start a downloaded program without being told to by the user.

## Example

```
> HELLO 0.1.0 Win16 640x480
< 200 PC RetroNET
> FIND 1 keen dreams
< 210 List follows
< 0
< 57    Commander Keen: Keen Dreams    1991    MS-DOS    DOS Games Archive
< .
> PREP 57 0
< 200 12
> STAT 12
< 200 READY    100    5 files ready
> GET 12 1 0
< 250 640
```
