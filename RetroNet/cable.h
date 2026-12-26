/*
 * Two calls over one serial cable, with three wires: transmit, receive and ground.
 *
 * Small serial servers have no carrier signal, and often no wires to say "wait" either. This does without both. Everything
 * travels in small numbered parts with a checksum. The receiver says what it has and how much more it can take, and the
 * sender repeats what got lost. docs/PROTOCOL.md describes it.
 *
 * The same file is in the clients and in the firmware of the WiRSa server. It knows nothing of ports, windows or tasks.
 */
#ifndef RETRONET_CABLE_H
#define RETRONET_CABLE_H

#ifdef __cplusplus
extern "C" {
#endif

#define CABLE_LINES 2             /* Browsing and downloads */
#define CABLE_PART  128           /* Most bytes of a part */
#define CABLE_HEAD  5
#define CABLE_FRAME 280           /* Longest frame on the wire, when every byte has to be escaped */
#define CABLE_MARK  0x7E

/* States of a call. After LINE_OVER, what has arrived can still be read. */
enum { LINE_FREE, LINE_CALLING, LINE_RINGING, LINE_UP, LINE_OVER };

typedef struct {
  int           state;
  unsigned char call;             /* Number of the call, so that echoes of an earlier one are recognised */

  /* Sending: parts from "base" to "next" are kept until the other side has them. "send" is the next one to go out. */
  unsigned char base, send, next, limit;
  int           isEnding;         /* The end of the call has been queued */
  unsigned char endAt;

  /* Receiving */
  unsigned char expected, told;   /* The next part, and the limit the other side knows */
  int           isDue, isLost;    /* An answer is due. A part got lost, and the other side knows. */
  unsigned char ahead;            /* The last part that came too early */
  unsigned      head, count;

  unsigned long sentAt, heardAt, movedAt;
  int           tries;
  unsigned char *ring, *parts;
  unsigned char lengths[32];
} CABLE_LINE;

typedef struct {
  CABLE_LINE    lines[CABLE_LINES];
  unsigned      ringSize, partCount;
  long          speed;
  unsigned long patience;         /* Milliseconds of silence that end a call */
  int           isServer;
  int           room;             /* Bytes the port can take without waiting. Set before every cableTick. */
  int           turn;
  unsigned char number;

  /* The frame that is arriving */
  int           isInside, isEscaped, length;
  unsigned char frame[CABLE_HEAD + CABLE_PART + 2];
  unsigned long frames, damaged;

  void (*write)(const unsigned char *data, int count);
} CABLE;

/* Memory: for each line, a ring of ringSize bytes for what arrives, and partCount (at most 32) parts for what leaves. */
unsigned cableMemory(unsigned ringSize, unsigned partCount);
void     cableSetup(CABLE *cable, unsigned char *memory, unsigned ringSize, unsigned partCount, long speed, void (*write)(const unsigned char *data, int count));

/* What came in from the port, and, as often as possible, a turn to do what is due */
void     cableInput(CABLE *cable, const unsigned char *data, int count, unsigned long now);
void     cableTick(CABLE *cable, unsigned long now);

void     cableDial(CABLE *cable, int line, unsigned long now);
void     cableAnswer(CABLE *cable, int line, unsigned long now);     /* Takes a call that is LINE_RINGING */
int      cableSend(CABLE *cable, int line, const char *data, int count, unsigned long now);   /* Returns how much fitted */
int      cableRead(CABLE *cable, int line, char *data, int count);
int      cableIsSent(const CABLE *cable, int line);                  /* The other side has everything */
void     cableEnd(CABLE *cable, int line);                           /* Ends the call after everything has been sent */
void     cableDrop(CABLE *cable, int line, unsigned long now);       /* Ends the call now */

#ifdef __cplusplus
}
#endif

#endif
