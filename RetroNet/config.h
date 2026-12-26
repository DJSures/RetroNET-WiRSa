/*
 * PC RetroNET home server for the RetroDisks WiRSa v3 (ESP32-WROOM-32, 4 MB flash, no PSRAM).
 *
 *   RetroNet.ino   start-up, listening ports and the calls that come in
 *   settings       what the owner has chosen, kept in flash
 *   setup          the page on which it is chosen, on a Wi-Fi network of its own
 *   home           the home network
 *   panel          display and buttons
 *   text           character sets, wrapping, DOS names
 *   disk           the SD card
 *   web            requests to web servers, polite ones
 *   json           reads answers of any length with little memory
 *   catalogue      titles: lists from the website, details from the repositories
 *   archive        ZIP files, read where they are
 *   jobs           downloads
 *   look           what is inside a download
 *   picture        pictures for old displays
 *   caller         the lines callers are on: network and cable
 *   protocol       the native client, docs/PROTOCOL.md
 *   cable          the protocol on the cable, the same file as in the clients
 *   terminal       hands the client to whoever calls with a terminal program
 *   transfer       ZMODEM, YMODEM and XMODEM
 *   site           pages for old browsers
 */
#pragma once

#include <Arduino.h>
#include <functional>
#include <vector>

#define FIRMWARE_VERSION "1.0.0"

/* How the server introduces itself. Its group in robots.txt follows the product name. */
#define PRODUCT "VintageSoftwareGateway"

#define CLIENT_PORT  1993
#define VINTAGE_PORT 8086

/*
 * Pins, from the netlist of the board (PCB/WiRSa.kicad_pcb). The MAX3243 has three drivers and five receivers, and the
 * drivers go to pins 2, 7 and 4 of the connector. DCD, RI, DSR and CTS come out of the chip, so these four must stay
 * inputs, whatever they are called. The chip inverts: low is "on".
 */
#define PIN_RX         16         /* Connector pin 3 */
#define PIN_TX         17         /* Connector pin 2 */
#define PIN_OUT_RTS    15         /* Connector pin 7 */
#define PIN_OUT_DTR    4          /* Connector pin 4 */
#define PIN_IN_CTS     27         /* Connector pin 8 */
#define PIN_IN_DSR     26         /* Connector pin 6 */
#define PIN_IN_DCD     33         /* Connector pin 1 */
#define PIN_IN_RI      25         /* Connector pin 9 */

#define PIN_DOWN       36
#define PIN_BACK       39
#define PIN_ENTER      34
#define PIN_UP         35
#define PIN_LED        2
#define PIN_SD_SELECT  5
#define PIN_SDA        21
#define PIN_SCL        22
#define DISPLAY_ADDRESS 0x3C

#define ROOT "/sd/RETRONET"

/* Nothing released later is stored */
#define LAST_YEAR 1999
