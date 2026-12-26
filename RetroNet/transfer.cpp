#include "transfer.h"
#include "caller.h"
#include "text.h"
#include <esp_rom_crc.h>

#define SOH 0x01
#define STX 0x02
#define EOT 0x04
#define ACK 0x06
#define NAK 0x15
#define CAN 0x18
#define PAD 0x1A
#define CRC 'C'

static void put(uint8_t value) {

  portSend(&value, 1);
}

/* The CRC of both XMODEM and ZMODEM */
static uint16_t crc16(const uint8_t *data, int length, uint16_t sum = 0) {

  while (length-- > 0) {

    sum ^= *data++ << 8;

    for (int i = 0; i < 8; i++)
      sum = sum & 0x8000 ? sum << 1 ^ 0x1021 : sum << 1;
  }

  return sum;
}

/* Tells the other side to stop, in the way all three protocols understand */
static void cancel() {

  static const uint8_t bytes[] = { CAN, CAN, CAN, CAN, CAN, CAN, CAN, CAN, 8, 8, 8, 8, 8, 8, 8, 8 };

  portSend(bytes, sizeof(bytes));
}

/* ---------------------------------------------------------------- XMODEM and YMODEM */

/* Waits for the receiver to begin: C asks for a CRC, NAK for a sum. 0 when it does not. */
static int waitStart(uint32_t patience) {

  uint32_t since = millis();
  int cancels = 0;

  while (millis() - since < patience) {

    int value = portByte(1000);

    if (value == CRC || value == NAK)
      return value;

    if (value >= 0)
      cancels = value == CAN ? cancels + 1 : 0;

    if (cancels >= 2)
      return 0;
  }

  return 0;
}

/* Waits for ACK or NAK. Anything else is noise. */
static int waitAnswer(uint32_t patience) {

  uint32_t since = millis();
  int cancels = 0;

  while (millis() - since < patience) {

    int value = portByte(500);

    if (value == ACK || value == NAK || value == CRC)
      return value;

    if (value >= 0)
      cancels = value == CAN ? cancels + 1 : 0;

    if (cancels >= 2)
      return CAN;
  }

  return -1;
}

static bool sendBlock(uint8_t number, const uint8_t *data, int length, int size, uint8_t filler, bool hasCrc) {

  uint8_t *block = (uint8_t *)malloc(size + 5);
  int total = size + 3;
  bool isGood = false;

  if (block == NULL)
    return false;

  block[0] = size == 1024 ? STX : SOH;
  block[1] = number;
  block[2] = ~number;
  memset(block + 3, filler, size);
  memcpy(block + 3, data, length);

  if (hasCrc) {

    uint16_t sum = crc16(block + 3, size);

    block[total++] = sum >> 8;
    block[total++] = sum;
  } else {

    uint8_t sum = 0;

    for (int i = 0; i < size; i++)
      sum += block[3 + i];

    block[total++] = sum;
  }

  for (int attempt = 0; attempt < 10 && !isGood; attempt++) {

    portSend(block, total);
    portFlush();

    int answer = waitAnswer(15000);

    if (answer == CAN)
      break;

    isGood = answer == ACK;
  }

  free(block);

  return isGood;
}

static bool sendEnd() {

  for (int attempt = 0; attempt < 10; attempt++) {

    put(EOT);

    int answer = waitAnswer(10000);

    if (answer == ACK)
      return true;

    if (answer == CAN)
      return false;
  }

  return false;
}

static bool sendBlocks(const ClientFile &file, bool isLarge, bool hasCrc) {

  uint8_t number = 1;

  for (uint32_t at = 0; at < file.size; number++) {

    uint32_t left = file.size - at;
    int size = isLarge && left > 128 ? 1024 : 128, part = min(left, (uint32_t)size);

    if (!sendBlock(number, file.data + at, part, size, PAD, hasCrc)) {

      cancel();
      return false;
    }

    at += part;
  }

  return sendEnd();
}

bool sendXmodem(const ClientFile &file, bool isLarge) {

  int start = waitStart(90000);

  return start != 0 && sendBlocks(file, isLarge, start == CRC);
}

bool sendYmodem(const ClientFile *const *files, int count) {

  /* After the last file comes a block without a name */
  for (int i = 0; i <= count; i++) {

    uint8_t head[128] = {};
    int length = 0;

    if (waitStart(i == 0 ? 90000 : 20000) != CRC)
      return i == count;

    if (i < count)
      length = strlen(files[i]->name) + 1 + sprintf((char *)head + strlen(files[i]->name) + 1, "%u", (unsigned)files[i]->size);

    memcpy(head, i < count ? files[i]->name : "", i < count ? strlen(files[i]->name) : 0);

    if (!sendBlock(0, head, length, 128, 0, true))
      return i == count;

    if (i < count && (waitStart(20000) != CRC || !sendBlocks(*files[i], true, true)))
      return false;
  }

  return true;
}

/* ---------------------------------------------------------------- ZMODEM */

#define ZPAD  '*'
#define ZDLE  0x18
#define ZBIN  'A'
#define ZHEX  'B'
#define ZBIN32 'C'

enum { ZRQINIT, ZRINIT, ZSINIT, ZACK, ZFILE, ZSKIP, ZNAK, ZABORT, ZFIN, ZRPOS, ZDATA, ZEOF, ZFERR, ZCRC, ZCHALLENGE, ZCOMPL, ZCAN };

/* How a piece of data ends */
#define ZCRCE 'h'
#define ZCRCG 'i'
#define ZCRCW 'k'

#define CAN_CRC32  0x20
#define ESCAPE_ALL 0x40
#define PIECE      1024
#define SEGMENT    8192           /* After so much, the receiver may write to its disk in peace */

static bool g_isWide, g_escapesAll;

/* Collects bytes, with the escapes modems and drivers of the time need */
struct Escaper {

  uint8_t buffer[256];
  int     length = 0;

  void raw(uint8_t value) {

    if (length == sizeof(buffer))
      flush();

    buffer[length++] = value;
  }

  void byte(uint8_t value) {

    uint8_t plain = value & 0x7F;

    if (value == ZDLE || plain == 0x10 || plain == 0x11 || plain == 0x13 || plain == 0x0D || (g_escapesAll && plain < 0x20)) {

      raw(ZDLE);
      value ^= 0x40;
    }

    raw(value);
  }

  void flush() {

    portSend(buffer, length);
    length = 0;
  }
};

static void hexHeader(int type, uint32_t value) {

  uint8_t bytes[5] = { (uint8_t)type, (uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16), (uint8_t)(value >> 24) };
  uint16_t sum = crc16(bytes, 5);
  char text[32];

  int length = sprintf(text, "**\x18" "B%02x%02x%02x%02x%02x%02x%02x\r\n", bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], sum >> 8, sum & 255);

  if (type != ZFIN && type != ZACK)
    text[length++] = 0x11;

  portSend((const uint8_t *)text, length);
}

static void binaryHeader(int type, uint32_t value) {

  uint8_t bytes[5] = { (uint8_t)type, (uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16), (uint8_t)(value >> 24) };
  Escaper out;

  out.raw(ZPAD);
  out.raw(ZDLE);
  out.raw(g_isWide ? ZBIN32 : ZBIN);

  for (uint8_t byte : bytes)
    out.byte(byte);

  if (g_isWide) {

    uint32_t sum = esp_rom_crc32_le(0, bytes, 5);

    for (int i = 0; i < 4; i++)
      out.byte(sum >> i * 8);
  } else {

    uint16_t sum = crc16(bytes, 5);

    out.byte(sum >> 8);
    out.byte(sum);
  }

  out.flush();
}

static void dataPiece(const uint8_t *data, int length, uint8_t end) {

  Escaper out;

  for (int i = 0; i < length; i++)
    out.byte(data[i]);

  out.raw(ZDLE);
  out.raw(end);

  if (g_isWide) {

    uint32_t sum = esp_rom_crc32_le(esp_rom_crc32_le(0, data, length), &end, 1);

    for (int i = 0; i < 4; i++)
      out.byte(sum >> i * 8);
  } else {

    uint16_t sum = crc16(&end, 1, crc16(data, length));

    out.byte(sum >> 8);
    out.byte(sum);
  }

  if (end == ZCRCW)
    out.raw(0x11);

  out.flush();
}

/* Reads the next header. Returns its type, -1 when none came, or ZCAN when the other side gave up. */
static int readHeader(uint32_t &value, uint32_t patience) {

  uint32_t since = millis();
  int cancels = 0;

  while (millis() - since < patience) {

    int byte = portByte(200);

    if (byte < 0)
      continue;

    cancels = byte == CAN ? cancels + 1 : 0;

    if (cancels >= 5)
      return ZCAN;

    if (byte != ZPAD)
      continue;

    do {

      byte = portByte(1000);
    } while (byte == ZPAD);

    if (byte != ZDLE)
      continue;

    int kind = portByte(1000), count = kind == ZBIN32 ? 9 : 7;
    uint8_t bytes[9] = {};
    bool isGood = kind == ZHEX || kind == ZBIN || kind == ZBIN32;

    for (int i = 0; i < count && isGood; i++) {

      int first = portByte(1000);

      if (kind == ZHEX) {

        char digits[3] = { (char)(first & 0x7F), (char)(portByte(1000) & 0x7F), 0 };

        isGood = isxdigit((uint8_t)digits[0]) && isxdigit((uint8_t)digits[1]);
        bytes[i] = strtoul(digits, NULL, 16);
      } else {

        if (first == ZDLE)
          first = portByte(1000) ^ 0x40;

        isGood = first >= 0;
        bytes[i] = first;
      }
    }

    if (isGood && kind == ZBIN32) {

      uint32_t sum = esp_rom_crc32_le(0, bytes, 5);

      isGood = memcmp(&sum, bytes + 5, 4) == 0;
    } else {

      isGood = isGood && crc16(bytes, 7) == 0;
    }

    if (!isGood)
      continue;

    value = bytes[1] | bytes[2] << 8 | bytes[3] << 16 | (uint32_t)bytes[4] << 24;

    return bytes[0];
  }

  return -1;
}

/* Sends one file. The receiver may ask for any position at any time, after an error or to resume. */
static bool sendFile(const ClientFile &file, uint32_t window, bool &isOver) {

  uint8_t head[80] = {};
  uint32_t value = 0, at = 0;
  int type = -1, tries = 0;
  int length = strlen(file.name) + 1;

  memcpy(head, file.name, length);
  length += sprintf((char *)head + length, "%u 0 0", (unsigned)file.size) + 1;
  isOver = false;

  do {

    if (tries++ == 6)
      return false;

    binaryHeader(ZFILE, 0);
    dataPiece(head, length, ZCRCW);

    /* Another ZRINIT was already on its way */
    do {

      type = readHeader(value, 15000);
    } while (type == ZRINIT);

    if (type == ZCAN || type == ZABORT || type == ZFIN) {

      isOver = true;
      return false;
    }

    if (type == ZCRC)
      hexHeader(ZCRC, checksum(file.data, file.size));
  } while (type != ZRPOS && type != ZSKIP);

  if (type == ZSKIP)
    return true;

  at = min(value, file.size);
  tries = 0;

  while (tries < 15) {

    uint32_t segment = at;
    bool isMoved = false;

    binaryHeader(ZDATA, at);

    /* One segment, and then a word from the receiver */
    while (at < file.size && at - segment < window && !isMoved) {

      int part = min(min((uint32_t)PIECE, file.size - at), window - (at - segment));

      at += part;
      dataPiece(file.data + at - part, part, at == file.size ? ZCRCE : at - segment >= window ? ZCRCW : ZCRCG);

      /* Complaints come at any time */
      if (Serial2.available() > 0 && (type = readHeader(value, 300)) == ZRPOS)
        isMoved = true;
    }

    if (at == file.size && !isMoved)
      binaryHeader(ZEOF, at);

    if (!isMoved)
      type = readHeader(value, 30000);

    if (type == ZCAN || type == ZABORT || type == ZFIN) {

      isOver = true;
      return false;
    }

    if (type == ZRINIT && at == file.size)
      return true;

    if (type == ZSKIP)
      return true;

    if (type == ZACK) {

      tries = 0;
      continue;
    }

    /* Back to where the receiver is. Whatever else came, or nothing, means trying the last segment again. */
    at = type == ZRPOS ? min(value, file.size) : segment;
    tries++;
  }

  return false;
}

bool sendZmodem(const ClientFile *const *files, int count) {

  uint32_t value = 0, window = SEGMENT;
  int type = -1;
  bool isGood = true, isOver = false;

  portSend((const uint8_t *)"rz\r", 3);

  for (int attempt = 0; attempt < 12 && type != ZRINIT; attempt++) {

    hexHeader(ZRQINIT, 0);

    /* A receiver that has just been started may answer an old question first */
    do {

      type = readHeader(value, 8000);
    } while (type == ZCHALLENGE);

    if (type == ZCAN)
      return false;
  }

  if (type != ZRINIT) {

    cancel();
    return false;
  }

  g_isWide = value >> 24 & CAN_CRC32;
  g_escapesAll = value >> 24 & ESCAPE_ALL;

  /* A receiver may name the size of its buffer */
  if ((value & 0xFFFF) != 0)
    window = constrain(value & 0xFFFF, 256UL, (uint32_t)SEGMENT);

  for (int i = 0; i < count && isGood; i++)
    isGood = sendFile(*files[i], window, isOver);

  if (!isGood) {

    if (!isOver)
      cancel();

    return false;
  }

  for (int attempt = 0; attempt < 4; attempt++) {

    hexHeader(ZFIN, 0);

    if (readHeader(value, 5000) == ZFIN) {

      portSend((const uint8_t *)"OO", 2);
      break;
    }
  }

  return true;
}
