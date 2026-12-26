# PC RetroNET for the WiRSa

**An app store for your 486, at the end of a serial cable.**

This firmware turns a [RetroDisks WiRSa v3](https://github.com/nullvalue0/WiRSa), a small ESP32 board with a serial port, into a
[PC RetroNET](https://retronet.ca) server. Plug it into an old PC, and that PC can search more than 100,000 programs from before the year 2000, read about
them, download them and run them. It needs no network card, no TCP/IP, and no modern computer beside it.

![An old computer on a desk at night. Its screen shows the main menu of PC RetroNET.](docs/images/hero.jpg)

> [!NOTE]
> The firmware is new. It passes its tests in an emulated ESP32, together with the real programs for DOS and Windows 95, but it has **not run on a
> real board yet**. I don't have one of these modeles so I can't test it. If you try it, please open an issue and say how it went.

## Contents

- [What is PC RetroNET?](#what-is-pc-retronet)
- [What it looks like](#what-it-looks-like)
- [What you need](#what-you-need)
- [Step 1: Put the firmware on the board](#step-1-put-the-firmware-on-the-board)
- [Step 2: Connect it to your Wi-Fi](#step-2-connect-it-to-your-wi-fi)
- [Step 3: Get the client onto the old PC](#step-3-get-the-client-onto-the-old-pc)
- [Step 4: Call the board](#step-4-call-the-board)
- [Speed](#speed)
- [Display and buttons](#display-and-buttons)
- [Over the home network](#over-the-home-network)
- [When something does not work](#when-something-does-not-work)
- [Limits](#limits)
- [Going back to the original firmware](#going-back-to-the-original-firmware)
- [How it works](#how-it-works)
- [Building it yourself](#building-it-yourself)
- [Tests](#tests)
- [Credits and licences](#credits-and-licences)

## What is PC RetroNET?

There is a huge amount of old software on the Internet, but old computers cannot reach it any more. Today's websites are encrypted and
far too heavy for them. So the usual way is to search on a modern PC, copy the files to a CompactFlash card, and carry it over.

PC RetroNET removes that step. It has three parts:

| Part | Where it runs | What it does |
| --- | --- | --- |
| **Client** | On the old PC | The program you use. It looks like a 1990s bulletin board, and is made for DOS, Windows 3.1, and Windows 95 and later. |
| **Server** | In your home | Talks to the Internet for the old PC. It fetches what you pick, unpacks it, and shrinks pictures to what an old screen can show. |
| **Website** | [retronet.ca](https://retronet.ca) | Knows what software there is, and which archive has it. |

The server is usually a program on a modern Windows or Linux computer. **This firmware puts the server into the WiRSa instead.** The board talks to the Internet over Wi-Fi, and to the
old PC over the serial cable.

```mermaid
flowchart LR
  pc[Old PC<br>with the client]
  board[WiRSa<br>with this firmware]
  site[retronet.ca<br>lists and searches]
  archives[Software archives<br>files and pictures]
  pc <-->|serial cable| board
  board -->|Wi-Fi| site
  board -->|Wi-Fi| archives
```

The software comes from the Internet Archive, SimTel, the DOS Games Archive, CD.TEXTFILES.COM and the VOGONS Driver Library: games,
applications, drivers, utilities, programming tools, shareware discs and magazines, all released by the end of 1999.

## What it looks like

These are screenshots of the clients, connected to this firmware over a serial cable. This is through the ESP32 emulator because I don't have a WiRSa to try it with.

| | |
| :---: | :---: |
| ![The main menu with its categories and a turning planet](docs/images/menu.png) | ![A list of titles with year, platform and source](docs/images/list.png) |
| **Choose a category**, or press F and search. | **Browse the list.** The right column says which archive has the title. |
| ![The page of a title, with a picture, a description and its files](docs/images/title.png) | ![A download with a progress bar at 51 percent](docs/images/transfer.png) |
| **Read about it.** ENTER downloads it. | **Let it arrive**, already unpacked. You can go on browsing meanwhile. |

## What you need

- A **WiRSa v3** with its display. The kit and assembled boards are linked in the [WiRSa repository](https://github.com/nullvalue0/WiRSa).
- A **micro SD card**, formatted as FAT32. Downloads are kept on it.
- A **2.4 GHz Wi-Fi network** with Internet access.
- An **old PC** with a serial port: a 386 or better, with DOS, Windows 3.1, or Windows 95 or later.
- A **straight serial cable**. The WiRSa is wired like a modem, so a null modem cable does not work.
- Once, for step 1: a **Windows computer** with a USB port.

## Step 1: Put the firmware on the board

This replaces the firmware that is on the board. See [how to go back](#going-back-to-the-original-firmware) if you need to restore the original firmware for wifi bbs modem capability.

1. Install the [Arduino IDE 2](https://www.arduino.cc/en/software). In its Boards Manager, install **esp32** by Espressif Systems. It brings the tool
   that writes to the board.
2. Download this repository (Code, Download ZIP) and unpack it.
3. Connect the board by USB.
4. Open a command prompt in the folder and run `flash.cmd`. It lists the serial ports. One of them is the board.
5. Run it again with that port:

   ```
   flash.cmd COM5
   ```

To update later, do the same with the new version. Your settings stay. `flash.cmd COM5 clean` erases them too.

<details>
<summary>On Linux or macOS</summary>

The finished firmware is in the folder `bin`. Install [esptool](https://github.com/espressif/esptool) 5 with `pip install esptool`, and run this in that folder, with
the port of your board:

```
esptool --chip esp32 --port /dev/ttyUSB0 --baud 460800 write-flash --flash-mode dio --flash-freq 80m --flash-size 4MB 0x1000 bootloader.bin 0x8000 partitions.bin 0xe000 boot_app0.bin 0x10000 retronet.bin
```

</details>

## Step 2: Connect it to your Wi-Fi

1. Put the SD card in and start the board. The display shows the name and the key of a Wi-Fi network that the board has opened.
2. Join that network with a phone or a computer.
3. Open <http://192.168.4.1>. Enter your own Wi-Fi network and its password, and save.
4. The board starts again and joins your network. The display then shows its address.

The same page has the other settings:

| Setting | Meaning |
| --- | --- |
| Name of the server | What callers see |
| Access code | If you set one, the client asks for it. Empty lets everybody in your home network in. |
| Speed of the cable | The speed the board tries first. It finds out others by itself. |
| Largest download in MB | 1 to 1000. It starts with 100. |
| Website with the lists | Only for people who run their own copy of the website |

To open this page again, **hold ENTER on the board for three seconds**.

## Step 3: Get the client onto the old PC

The clients are inside the firmware, so the board can send them over the cable. Any terminal program will do: Telix or Procomm in DOS, Terminal in Windows 3.1,
HyperTerminal in Windows 95.

1. Connect the board to the serial port of the old PC.
2. Start the terminal program. Choose the port, 19200 bits per second, 8 data bits, no parity, 1 stop bit, and **no flow control**.
3. Press ENTER a few times, until this menu appears:

   ```
   PC RetroNET

   This line is made for the PC RetroNET program, which finds software for your
   computer. Take it from here, and then call with it instead of a terminal.

   Which system does your computer have?

     1  Windows 3.1                RETRO16.EXE   129 KB
     2  Windows 95 or later        RETRO32.EXE   106 KB
     3  DOS, on a 386 or better    RETRO.EXE     166 KB
     Q  Quit

   Your choice:
   ```

4. Choose your system, and then how your terminal program receives files. ZMODEM is the best if it has it. Terminal in Windows 3.1 only knows
   XMODEM; choose XModem/CRC in its settings.
5. Start receiving a binary file in the terminal program. At 19200 it takes about one to two minutes.
6. **Leave the terminal program.** Only one program can use the port.

For DOS, copy `RETRO.EXE` and `RETRONET.BAT` to `C:\RETRONET`. The batch file lets the client start the programs you have downloaded.

This menu is all a terminal gets. Searching and downloading need the client.

## Step 4: Call the board

1. Start the client: `RETRONET.BAT` in DOS, `RETRO16.EXE` in Windows 3.1, `RETRO32.EXE` in Windows 95 and later. There is no installer.
2. It asks for the address of the server. Enter the port the cable is in:

   | Address | Meaning |
   | --- | --- |
   | `COM1` | First serial port, at 19200 |
   | `COM2:57600` | Second serial port, at 57600 |

   DOS can use `COM1` to `COM4`.

   ![The client asks for the address of the server. COM1 is typed in.](docs/images/address.png)

3. It dials, and you are in. The modem and the hacking are only a show, and any key skips them.

Every screen shows its keys. These get you to your first program:

| Key | What it does |
| --- | --- |
| F | Search |
| ENTER | Open a title, and download the marked file |
| X | Look inside a file before you download it |
| T | Watch the transfers |
| L | Your library, where ENTER starts what you have downloaded |
| O | Options, also to change the address of the server |

The [guide on the website](https://retronet.ca/guide/use) goes through it with pictures. It is written for the server on a modern PC, but the client is the same.

## Speed

The board accepts 300 to 115200 bits per second and finds out by itself which speed is used. How fast you can go depends on the old PC:

| Computer | Speed to try |
| --- | --- |
| 386, or a serial chip without a buffer (8250, 16450) | 9600 or 19200 |
| Windows 3.1 | 19200, at most 57600 |
| Pentium with a 16550A chip | 57600 or 115200 |

A megabyte takes about ten minutes at 19200, and less than two at 115200. Bytes that get lost on the way are sent again, so a speed that is too high does not damage files. It only makes them slower.

## Display and buttons

UP and DOWN change between three pages: the state with the address of the board, the ports with the speed of the cable, and the version with the free space.
BACK returns to the first one. Holding ENTER opens the setup. The LED of the board shows that somebody is connected.

## Over the home network

An old PC with a network card can use the same board without the cable, even while another one is on the cable:

| Port | For |
| --- | --- |
| 1993 | The client. Enter the address on the display, such as `192.168.1.20`. |
| 8086 | Any old browser: `http://192.168.1.20:8086`. It has the same software as plain web pages, and the clients at `/client`. |

![The pages for old browsers](docs/images/pages.png)

The board answers only private addresses. **Never forward its ports from the Internet.** Old computers cannot encrypt, so nothing on this side is encrypted either.

## When something does not work

| Problem | What to do |
| --- | --- |
| The client says that `COM1` does not answer | Is the cable in this port? Is it a straight cable, not a null modem cable? Is the terminal program closed? Then try `COM1:9600`. |
| No menu in the terminal program | Press ENTER a few times, slowly. The board needs them to find out the speed. Turn off flow control. |
| The display says "Needs an SD card" | Format the card as FAT32, put it in, and reset the board. The terminal menu works without a card. |
| The display says "No Wi-Fi yet" | Is it a 2.4 GHz network? Hold ENTER for three seconds and check the password. |
| The lists are empty | They come from retronet.ca, so the board needs the Internet. |
| Downloads are slow or stop at a high speed | Choose a lower one, such as `COM1:19200`. |
| "The server is busy" | Too many are connected at once. Try again in a minute. |

## Limits

The ESP32 has 520 KB of memory, and an estimated 80 KB of it are free for all callers. Compared with the
[PC RetroNET server for Windows and Linux](https://retronet.ca/download):

- Files are **not scanned for viruses**.
- Only ZIP files are unpacked, with the methods "stored" and "deflate". ARJ, LZH, RAR and disk images arrive as they are.
- A folder of a shareware disc cannot be downloaded as a whole.
- Three or four callers at a time. Further ones wait for a moment.
- There is no board for terminal programs, only the menu that sends the client.

When the card is full, the downloads that have not been used for the longest time are deleted from it. The files are in the folder `RETRONET` of the card, and nothing else on the card is touched.

## Going back to the original firmware

This firmware replaces the modem, PPP, SLIP and file transfer functions of the board. To get them back, write `Firmware/wirsa_v3.bin` from the
[WiRSa repository](https://github.com/nullvalue0/WiRSa), the way it is described there.

## How it works

- **The cable.** The client and the board speak a small protocol of their own over the cable. It has checksums, repeats what got lost, and carries two connections at once, so that
  you can browse during a download. It needs only three wires (transmit, receive and ground) and no flow control.
- **The client protocol** on top of it is plain text, one command per line, and the same on port 1993. You can try it with Telnet. Both are described in [docs/PROTOCOL.md](docs/PROTOCOL.md).
- **The lists** come from retronet.ca. When you open a title, the board asks the archive that has it for the details, over HTTPS with checked certificates where the archive offers it. It
  follows the `robots.txt` of the archives and pauses between requests. DiscMaster is the exception: its file is closed to crawlers, but a note in it welcomes hobbyists who fetch single files.
- **Pictures** in JPEG, PNG and GIF are read piece by piece, made smaller, and reduced to 2, 16 or 256 colours.
- **Memory** is the tight spot. There is room for one or two encrypted connections at a time, so large tasks take turns.

Pins of the serial port, from the circuit board of the WiRSa v3:

| Connector pin | ESP32 pin | Direction |
| --- | --- | --- |
| 2 | GPIO17 | To the PC |
| 3 | GPIO16 | From the PC |
| 7, 4 | GPIO15, GPIO4 | Driven, always "on" |
| 8, 6, 1, 9 | GPIO27, GPIO26, GPIO33, GPIO25 | Come out of the MAX3243 chip, so they have to stay inputs. Not used. |
| 5 | Ground | |

## Building it yourself

You only need this if you want to change something. The finished firmware is in `bin`.

`build.cmd` builds it on Windows. It needs the Arduino IDE 2 or `arduino-cli`, with the ESP32 boards in version 3.3.12:

```
arduino-cli core install esp32:esp32@3.3.12
```

In the Arduino IDE, open `RetroNet/RetroNet.ino` and choose the board "ESP32 Dev Module", the partition scheme "Minimal SPIFFS" and the flash mode "DIO".

| File or folder | Contents |
| --- | --- |
| `RetroNet` | The firmware. `config.h` says what each file is for. |
| `RetroNet/clients.cpp`, `clients.h` | The three clients, ready to be sent |
| `RetroNet/cable.c`, `cable.h` | The protocol on the cable, the same files as in the clients |
| `RetroNet/assets.h` | The font of the display, and the logo |
| `bin` | The finished firmware |
| `build.cmd`, `flash.cmd` | Build it, and write it to the board |
| `assets.mjs` | Brings the clients and `docs/PROTOCOL.md` over from the rest of PC RetroNET. Without that project beside it, it does nothing. |
| `test` | The tests |
| `docs` | The protocol, and the pictures of this page |

The source code of the clients is not in this repository. They are programs for DOS and Windows, and are here in their finished form.

## Tests

The tests run the firmware in the [QEMU of Espressif](https://github.com/espressif/qemu/releases) and need Node.js. They ask the real website and the real archives,
so they need the Internet too. They play a client on the network, a client on a cable that loses bytes, and terminal programs with each of the transfer protocols.

1. Copy the folder `RetroNet` somewhere else, and `test/emulator.cpp` into the copy. It is a network card for the emulated chip.
2. Build that copy with the options from `build.cmd`, and with `--build-property "compiler.cpp.extra_flags=-DRETRONET_EMULATOR=1"`.
3. Run a part of the tests:

   ```
   node test/run.mjs <qemu-system-xtensa.exe> <RetroNet.ino.merged.bin> <empty folder> lists
   ```

The parts are `lists`, `web`, `cable`, `terminal` and `busy`. They can run at the same time.

The emulator has no Wi-Fi, display, buttons or real serial signals. `RETRO16.EXE` has been built and can be downloaded, but it has not been tried with
the firmware.

## Credits and licences

PC RetroNET and this firmware are made by DJ Sures, who also created [NABU RetroNET](https://nabu.ca). [Why it exists](https://retronet.ca/about).

The firmware is free software under the [MIT License](LICENSE). The parts made by others keep their own licences:

| Part | Used for | Licence |
| --- | --- | --- |
| [WiRSa](https://github.com/nullvalue0/WiRSa) by RetroDisks | The board. This firmware is written from scratch and contains none of its code. | MIT |
| [Arduino core for the ESP32](https://github.com/espressif/arduino-esp32) | Part of the finished firmware | LGPL 2.1, with parts under other licences |
| [Unscii](http://viznut.fi/unscii/) by Viznut | Font of the display and the clients | Public domain |
| [Open Watcom 2](https://github.com/open-watcom/open-watcom-v2) | Compiler of the clients | Sybase Open Watcom Public License |
| DOS/32 Advanced DOS Extender by Narech K. | Part of `RETRO.EXE` | [Its own licence](docs/licenses/DOS32A.txt) |

This product uses DOS/32 Advanced DOS Extender technology.

There is no old software in this repository. The board fetches it from the archives that offer it, and the rights stay with the owners. Shareware is still shareware: its authors
said what they expect if you keep using it. Thank you to everybody who keeps these archives open.

The picture at the top is generated, with a real screen of the client in it. Games and pictures in the screenshots belong to their owners.
