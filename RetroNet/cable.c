/*
 * The protocol of the serial cable. See cable.h.
 */
#include "cable.h"
#include <string.h>

#define ESCAPE 0x7D

/* Kinds of frames */
enum { KIND_CALL = 1, KIND_ACCEPT, KIND_DATA, KIND_END, KIND_STATE, KIND_ASK, KIND_AGAIN, KIND_GONE };

/* The checksum of X.25 */
static unsigned checkFrame(const unsigned char *data, int count) {

  unsigned sum = 0xFFFF;
  int i;

  while (count-- > 0) {

    sum ^= *data++;

    for (i = 0; i < 8; i++)
      sum = sum & 1 ? (sum >> 1) ^ 0x8408 : sum >> 1;
  }

  return sum ^ 0xFFFF;
}

/* How many more parts of the greatest length can come in */
static unsigned char limitOf(const CABLE *cable, const CABLE_LINE *line) {

  return (unsigned char)(line->expected + (cable->ringSize - line->count) / CABLE_PART);
}

/* Puts a frame on the wire. Bytes that serial drivers may keep to themselves are escaped. */
static void sendFrame(CABLE *cable, int index, int kind, unsigned char number, const unsigned char *data, int count, unsigned long now) {

  CABLE_LINE *line = &cable->lines[index];
  unsigned char head[CABLE_HEAD + CABLE_PART + 2];
  unsigned char wire[CABLE_FRAME];
  unsigned sum;
  int i, length = 0;

  head[0] = (unsigned char)(kind << 4 | index);
  head[1] = line->call;
  head[2] = number;
  head[3] = line->expected;
  head[4] = limitOf(cable, line);

  if (count > 0)
    memcpy(head + CABLE_HEAD, data, count);

  count += CABLE_HEAD;
  sum = checkFrame(head, count);
  head[count++] = (unsigned char)(sum & 255);
  head[count++] = (unsigned char)(sum >> 8);

  wire[length++] = CABLE_MARK;

  for (i = 0; i < count; i++) {

    unsigned char value = head[i];

    if (value == CABLE_MARK || value == ESCAPE || value == 0x11 || value == 0x13) {

      wire[length++] = ESCAPE;
      value ^= 0x20;
    }

    wire[length++] = value;
  }

  wire[length++] = CABLE_MARK;

  /* Every frame says what has arrived, so nothing else is due. */
  line->told = head[4];
  line->isDue = 0;
  line->sentAt = now;
  cable->room -= length;
  cable->write(wire, length);
}

static void resetLine(CABLE_LINE *line, unsigned long now) {

  line->base = line->send = line->next = line->limit = 0;
  line->expected = line->told = 0;
  line->isEnding = line->isDue = line->isLost = line->tries = 0;
  line->head = line->count = 0;
  line->sentAt = line->heardAt = line->movedAt = now;
}

unsigned cableMemory(unsigned ringSize, unsigned partCount) {

  return CABLE_LINES * (ringSize + partCount * CABLE_PART);
}

void cableSetup(CABLE *cable, unsigned char *memory, unsigned ringSize, unsigned partCount, long speed, void (*write)(const unsigned char *data, int count)) {

  int i;

  memset(cable, 0, sizeof(CABLE));
  cable->ringSize = ringSize;
  cable->partCount = partCount;
  cable->speed = speed;
  cable->patience = 30000UL;
  cable->write = write;

  for (i = 0; i < CABLE_LINES; i++) {

    cable->lines[i].ring = memory;
    cable->lines[i].parts = memory + ringSize;
    memory += ringSize + partCount * CABLE_PART;
  }
}

/* ---------------------------------------------------------------- receiving */

/* What the other side has, and how much it can take */
static void takeReceipt(CABLE_LINE *line, const unsigned char *frame, unsigned long now) {

  unsigned char expected = frame[3], limit = frame[4];

  if ((unsigned char)(expected - line->base) <= (unsigned char)(line->next - line->base)) {

    if (expected != line->base) {

      line->movedAt = now;
      line->tries = 0;
    }

    /* A repetition may have started before this receipt came. */
    if ((unsigned char)(line->send - line->base) < (unsigned char)(expected - line->base))
      line->send = expected;

    line->base = expected;
  }

  if ((unsigned char)(limit - line->limit) < 128)
    line->limit = limit;
}

static void takeData(CABLE *cable, CABLE_LINE *line, const unsigned char *data, int count) {

  unsigned at = (line->head + line->count) % cable->ringSize;
  unsigned first = cable->ringSize - at;

  if (first > (unsigned)count)
    first = count;

  memcpy(line->ring + at, data, first);
  memcpy(line->ring, data + first, count - first);
  line->count += count;
}

static void takeFrame(CABLE *cable, const unsigned char *frame, int count, unsigned long now) {

  int index = frame[0] & 15, kind = frame[0] >> 4;
  CABLE_LINE *line = &cable->lines[index];
  unsigned char call = frame[1], number = frame[2];

  if (index >= CABLE_LINES)
    return;

  if (kind == KIND_CALL) {

    if (!cable->isServer)
      return;

    /* The answer got lost, and the caller asks again. */
    if ((line->state == LINE_UP || line->state == LINE_RINGING) && line->call == call && line->expected == 0) {

      line->heardAt = now;

      if (line->state == LINE_UP)
        sendFrame(cable, index, KIND_ACCEPT, 0, NULL, 0, now);

      return;
    }

    /* Whoever serves the earlier call has to notice its end first. The caller goes on asking. */
    if (line->state != LINE_FREE) {

      line->state = LINE_OVER;
      line->count = 0;
      return;
    }

    resetLine(line, now);
    line->call = call;
    line->limit = frame[4];
    line->state = LINE_RINGING;
    return;
  }

  if (line->call != call || line->state == LINE_FREE || line->state == LINE_OVER) {

    /* The other side believes in a call that is over. */
    if (kind == KIND_DATA || kind == KIND_END || kind == KIND_ASK) {

      unsigned char mine = line->call;

      line->call = call;
      sendFrame(cable, index, KIND_GONE, 0, NULL, 0, now);
      line->call = mine;
    }

    return;
  }

  line->heardAt = now;

  if (line->state == LINE_CALLING) {

    if (kind != KIND_ACCEPT)
      return;

    line->state = LINE_UP;
    line->limit = frame[4];
    line->movedAt = now;
    return;
  }

  if (line->state != LINE_UP)
    return;

  if (kind == KIND_GONE) {

    line->state = LINE_OVER;
    return;
  }

  takeReceipt(line, frame, now);

  switch (kind) {

    case KIND_ASK:
      line->isDue = 1;
      break;

    case KIND_AGAIN:
      line->send = line->base;
      break;

    case KIND_DATA:
    case KIND_END:
      line->isDue = 1;

      if (number == line->expected && cable->ringSize - line->count >= (unsigned)count) {

        line->isLost = 0;
        line->expected++;

        if (kind == KIND_DATA) {

          takeData(cable, line, frame + CABLE_HEAD, count);
        } else {

          sendFrame(cable, index, KIND_STATE, 0, NULL, 0, now);
          line->state = LINE_OVER;
        }
      } else if ((unsigned char)(number - line->expected) < 128) {

        /* Something before this part got lost. Saying so once is enough, unless the repetition had the same fate. */
        if (!line->isLost || (unsigned char)(line->ahead - number) < 128)
          sendFrame(cable, index, KIND_AGAIN, 0, NULL, 0, now);

        line->isLost = 1;
        line->ahead = number;
      }

      break;
  }
}

void cableInput(CABLE *cable, const unsigned char *data, int count, unsigned long now) {

  while (count-- > 0) {

    unsigned char value = *data++;

    if (value == CABLE_MARK) {

      /* The mark ends one frame and may begin the next. */
      if (cable->isInside && cable->length >= CABLE_HEAD + 2) {

        int length = cable->length - 2;
        unsigned sum = checkFrame(cable->frame, length);

        if (cable->frame[length] == (sum & 255) && cable->frame[length + 1] == sum >> 8) {

          cable->frames++;
          cable->isInside = cable->isEscaped = cable->length = 0;
          takeFrame(cable, cable->frame, length - CABLE_HEAD, now);
          continue;
        }

        cable->damaged++;
      }

      cable->isInside = 1;
      cable->isEscaped = cable->length = 0;
      continue;
    }

    if (!cable->isInside)
      continue;

    if (value == ESCAPE) {

      cable->isEscaped = 1;
      continue;
    }

    /* Too long for a frame: the mark at its end got lost, or this is something else. */
    if (cable->length == (int)sizeof(cable->frame)) {

      cable->isInside = 0;
      cable->damaged++;
      continue;
    }

    cable->frame[cable->length++] = cable->isEscaped ? value ^ 0x20 : value;
    cable->isEscaped = 0;
  }
}

/* ---------------------------------------------------------------- sending */

/* Gives a line one chance to send. Returns whether it did. */
static int serveLine(CABLE *cable, int index, unsigned long now) {

  CABLE_LINE *line = &cable->lines[index];
  /* Half a second of data may be under way, so that little has to be repeated after an error */
  unsigned flight = (unsigned)(3 + cable->speed / 2800);

  /* As much of the other call may be in the queue before it. A receipt needs time to get through all of that. */
  unsigned long pause = 1000UL + (flight < 32 ? flight : 32) * 3500000UL / cable->speed;

  if (line->state == LINE_CALLING && now - line->sentAt >= 500UL + 200000UL / cable->speed) {

    sendFrame(cable, index, KIND_CALL, 0, NULL, 0, now);
    return 1;
  }

  if (line->state != LINE_UP)
    return 0;

  if (now - line->heardAt > cable->patience) {

    line->state = LINE_OVER;
    return 0;
  }

  /* Data, as far as the other side can take it */
  if (line->send != line->next && (unsigned char)(line->limit - line->send - 1) < 128 && (unsigned char)(line->send - line->base) < flight) {

    unsigned slot = line->send % cable->partCount;
    int isEnd = line->isEnding && line->send == line->endAt;

    sendFrame(cable, index, isEnd ? KIND_END : KIND_DATA, line->send, line->parts + slot * CABLE_PART, isEnd ? 0 : line->lengths[slot], now);
    line->send++;
    line->movedAt = now;

    return 1;
  }

  /* No receipt for a while: everything after the last one goes out again, and the pauses get longer. */
  if (line->base != line->next && now - line->movedAt > pause << line->tries) {

    if (line->tries < 3)
      line->tries++;

    line->movedAt = now;

    if (line->send != line->base) {

      line->send = line->base;
      return serveLine(cable, index, now);
    }

    /* There is no room on the other side, or the message that there is some got lost. */
    sendFrame(cable, index, KIND_ASK, 0, NULL, 0, now);
    return 1;
  }

  /* A quarter of the ring is worth a message of its own. */
  if (line->isDue || (unsigned char)(limitOf(cable, line) - line->told) * 4U >= cable->ringSize / CABLE_PART) {

    sendFrame(cable, index, KIND_STATE, 0, NULL, 0, now);
    return 1;
  }

  /* A sign of life, which asks for another one */
  if (now - line->sentAt > 5000UL) {

    sendFrame(cable, index, KIND_ASK, 0, NULL, 0, now);
    return 1;
  }

  return 0;
}

void cableTick(CABLE *cable, unsigned long now) {

  int idle = 0;

  while (idle < CABLE_LINES && cable->room >= CABLE_FRAME) {

    idle = serveLine(cable, cable->turn, now) ? 0 : idle + 1;
    cable->turn = (cable->turn + 1) % CABLE_LINES;
  }
}

/* ---------------------------------------------------------------- calls */

void cableDial(CABLE *cable, int index, unsigned long now) {

  CABLE_LINE *line = &cable->lines[index];

  resetLine(line, now);

  /* The clock makes sure that a program that was started again does not repeat the number of its last call. */
  cable->number = (unsigned char)(cable->number == 0 ? now / 55 | 1 : cable->number + 1);
  line->call = cable->number;
  line->state = LINE_CALLING;
  line->sentAt = now - 60000UL;
}

void cableAnswer(CABLE *cable, int index, unsigned long now) {

  CABLE_LINE *line = &cable->lines[index];

  if (line->state != LINE_RINGING)
    return;

  line->state = LINE_UP;
  line->heardAt = now;
  sendFrame(cable, index, KIND_ACCEPT, 0, NULL, 0, now);
}

int cableSend(CABLE *cable, int index, const char *data, int count, unsigned long now) {

  CABLE_LINE *line = &cable->lines[index];
  int done = 0;

  if (line->state != LINE_UP || line->isEnding)
    return 0;

  if (line->base == line->next)
    line->movedAt = now;

  /* One place stays free for the end of the call. */
  while (done < count && (unsigned char)(line->next - line->base) + 1U < cable->partCount) {

    unsigned slot = line->next % cable->partCount;
    int part = count - done > CABLE_PART ? CABLE_PART : count - done;

    memcpy(line->parts + slot * CABLE_PART, data + done, part);
    line->lengths[slot] = (unsigned char)part;
    line->next++;
    done += part;
  }

  return done;
}

int cableRead(CABLE *cable, int index, char *data, int count) {

  CABLE_LINE *line = &cable->lines[index];
  unsigned first;

  if ((unsigned)count > line->count)
    count = (int)line->count;

  first = cable->ringSize - line->head;

  if (first > (unsigned)count)
    first = count;

  memcpy(data, line->ring + line->head, first);
  memcpy(data + first, line->ring, count - first);
  line->head = (line->head + count) % cable->ringSize;
  line->count -= count;

  return count;
}

int cableIsSent(const CABLE *cable, int index) {

  const CABLE_LINE *line = &cable->lines[index];

  return line->state != LINE_UP || line->base == line->next;
}

void cableEnd(CABLE *cable, int index) {

  CABLE_LINE *line = &cable->lines[index];

  if (line->state != LINE_UP || line->isEnding)
    return;

  line->isEnding = 1;
  line->endAt = line->next++;
}

void cableDrop(CABLE *cable, int index, unsigned long now) {

  CABLE_LINE *line = &cable->lines[index];

  if (line->state == LINE_UP)
    sendFrame(cable, index, KIND_GONE, 0, NULL, 0, now);

  line->state = LINE_FREE;
  line->count = 0;
}
