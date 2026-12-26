#include "caller.h"
#include "cable.h"
#include "protocol.h"
#include "settings.h"
#include "terminal.h"
#include "web.h"
#include <atomic>

#define MOST_CALLERS 6
#define TASK_MEMORY  10240        /* Encryption needs most of it */
#define SPARE_MEMORY 40000        /* Its own memory, and enough for one of the callers to ask a web server */

/* ---------------------------------------------------------------- lines of text */

int Caller::kept(uint8_t *data, int length) {

  int part = min(length, _length - _at);

  memcpy(data, _buffer + _at, part);
  _at += part;

  return part;
}

bool Caller::line(String &text, unsigned limit, uint32_t patience) {

  uint32_t since = millis();

  text = "";

  while (true) {

    if (_at == _length) {

      _at = _length = 0;

      int got = read(_buffer, sizeof(_buffer), 1000);

      if (got < 0 || (got == 0 && millis() - since > patience))
        return false;

      _length = got;
      continue;
    }

    char c = _buffer[_at++];

    if (c == '\n')
      return true;

    if (c != '\r' && text.length() < limit)
      text += c;
  }
}

/* ---------------------------------------------------------------- the network */

NetCaller::NetCaller(const NetworkClient &client) : _client(client) {

  _client.setNoDelay(true);
  name = _client.remoteIP().toString();
}

int NetCaller::read(uint8_t *data, int length, uint32_t patience) {

  uint32_t since = millis();
  int got = kept(data, length);

  if (got > 0)
    return got;

  while (true) {

    got = _client.available() > 0 ? _client.read(data, length) : 0;

    if (got > 0)
      return got;

    if (!_client.connected())
      return -1;

    if (millis() - since >= patience)
      return 0;

    delay(5);
  }
}

bool NetCaller::write(const uint8_t *data, size_t length) {

  uint32_t since = millis();

  while (length > 0) {

    size_t sent = _client.write(data, length);

    if (sent > 0)
      since = millis();
    else if (!_client.connected() || millis() - since > 60000)
      return false;
    else
      delay(10);

    data += sent;
    length -= sent;
  }

  return true;
}

/* ---------------------------------------------------------------- conversations */

struct Conversation {

  Caller *caller;
  void  (*talk)(Caller &caller);
};

static std::atomic<int> g_callers { 0 };

static void conversationTask(void *argument) {

  Conversation *conversation = (Conversation *)argument;

  conversation->talk(*conversation->caller);

  delete conversation->caller;
  delete conversation;
  g_callers--;
  vTaskDelete(NULL);
}

bool hasRoom() {

  return g_callers < MOST_CALLERS && freeMemory() > SPARE_MEMORY;
}

bool serve(Caller *caller, void (*talk)(Caller &)) {

  Conversation *conversation = new Conversation { caller, talk };

  if (hasRoom()) {

    g_callers++;

    if (xTaskCreate(conversationTask, "caller", TASK_MEMORY, conversation, 2, NULL) == pdPASS)
      return true;

    g_callers--;
  }

  delete conversation;
  delete caller;

  return false;
}

int callerCount() {

  return g_callers;
}

/* ---------------------------------------------------------------- the cable */

#define RING_SIZE  1024           /* What callers send are short lines */
#define PART_COUNT 16             /* A power of two. Twice as many are not faster, even at 115200. */
#define SEND_QUEUE 1024

static CABLE             g_cable;
static SemaphoreHandle_t g_cableGate;
static CableState        g_state;

struct CableGate {

  CableGate() { xSemaphoreTake(g_cableGate, portMAX_DELAY); }
  ~CableGate() { xSemaphoreGive(g_cableGate); }
};

CableCaller::CableCaller(int line) : _line(line) {

  name = "Cable";
}

CableCaller::~CableCaller() {

  uint32_t since = millis();
  bool isOver = false;

  {
    CableGate gate;
    cableEnd(&g_cable, _line);
  }

  /* The last answer still has to arrive */
  while (!isOver && millis() - since < 10000) {

    delay(20);

    CableGate gate;
    isOver = cableIsSent(&g_cable, _line);
  }

  CableGate gate;
  cableDrop(&g_cable, _line, millis());
}

int CableCaller::read(uint8_t *data, int length, uint32_t patience) {

  uint32_t since = millis();
  int got = kept(data, length);

  while (got == 0) {

    {
      CableGate gate;

      got = cableRead(&g_cable, _line, (char *)data, length);

      if (got == 0 && g_cable.lines[_line].state != LINE_UP)
        return -1;
    }

    if (got > 0 || millis() - since >= patience)
      break;

    delay(5);
  }

  return got;
}

bool CableCaller::write(const uint8_t *data, size_t length) {

  while (length > 0) {

    int sent;

    {
      CableGate gate;

      if (g_cable.lines[_line].state != LINE_UP)
        return false;

      sent = cableSend(&g_cable, _line, (const char *)data, min(length, (size_t)4096), millis());
    }

    data += sent;
    length -= sent;

    if (length > 0)
      delay(4);
  }

  return true;
}

static void cableWrite(const unsigned char *data, int length) {

  Serial2.write(data, length);
}

int portByte(uint32_t patience) {

  uint32_t since = millis();

  while (Serial2.available() == 0) {

    if (millis() - since >= patience)
      return -1;

    delay(1);
  }

  return Serial2.read();
}

void portSend(const uint8_t *data, int length) {

  Serial2.write(data, length);
}

void portFlush() {

  Serial2.flush();
}

int portKey(uint32_t patience) {

  int value = portByte(patience);

  if (value < 0)
    return -1;

  uint8_t byte = value;
  CableGate gate;
  uint32_t frames = g_cable.frames;

  cableInput(&g_cable, &byte, 1, millis());

  return g_cable.frames != frames ? -2 : value;
}

CableState cableState() {

  return g_state;
}

/* Lets those in who are at the door */
static void answerCalls() {

  for (int i = 0; i < CABLE_LINES; i++) {

    {
      CableGate gate;

      if (g_cable.lines[i].state != LINE_RINGING)
        continue;
    }

    /* Without room for another caller the line is free again, and the client repeats its call */
    if (serve(new CableCaller(i), serveClient)) {

      CableGate gate;
      cableAnswer(&g_cable, i, millis());
    }
  }
}

/*
 * What comes in while nobody has called tells who is there: the client, a person who has pressed ENTER, or somebody at
 * another speed, whose bytes make no sense. Then the next speed gets a chance.
 */
static void cableTask(void *) {

  uint8_t data[128];
  uint32_t lastAt = 0, frames = 0;
  bool isBurst = false, hasEnter = false, isStrange = false;

  while (true) {

    int count = Serial2.available(), calls = 0;

    if (count > 0) {

      count = Serial2.read(data, min(count, (int)sizeof(data)));
      lastAt = millis();
      isBurst = true;

      CableGate gate;
      cableInput(&g_cable, data, count, lastAt);
    }

    {
      CableGate gate;
      int queued = SEND_QUEUE - Serial2.availableForWrite(), limit = g_state.speed / 80;

      /* A tenth of a second in the queue is enough. More would only delay the other call. */
      g_cable.room = queued <= limit ? CABLE_FRAME + limit - queued : 0;
      cableTick(&g_cable, millis());

      for (CABLE_LINE &line : g_cable.lines)
        calls += line.state != LINE_FREE;
    }

    g_state.calls = calls;
    answerCalls();

    if (calls > 0) {

      isBurst = hasEnter = isStrange = false;
    } else {

      for (int i = 0; i < count; i++) {

        hasEnter |= data[i] == '\r';
        isStrange |= data[i] >= 0x7F || (data[i] < 0x20 && strchr("\r\n\t\b\x1B", data[i]) == NULL) || data[i] == 0;
      }
    }

    if (isBurst && millis() - lastAt > 40) {

      if (g_cable.frames == frames && isStrange) {

        CableGate gate;

        g_state.speed = nextSpeed(g_state.speed);
        g_cable.speed = g_state.speed;
        Serial2.updateBaudRate(g_state.speed);
      } else if (g_cable.frames == frames && hasEnter) {

        g_state.isTerminal = true;
        runTerminal(g_state.speed);
        g_state.isTerminal = false;
      }

      isBurst = hasEnter = isStrange = false;
    }

    frames = g_cable.frames;
    delay(2);
  }
}

void startCable() {

  static uint8_t *memory = (uint8_t *)malloc(cableMemory(RING_SIZE, PART_COUNT));

  /* Low is "on". The computer sees a device that is there and ready, if its cable has these wires at all. */
  for (int pin : { PIN_OUT_RTS, PIN_OUT_DTR }) {

    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
  }

  /* These come from the chip. Driving them would work against it. */
  for (int pin : { PIN_IN_CTS, PIN_IN_DSR, PIN_IN_DCD, PIN_IN_RI })
    pinMode(pin, INPUT);

  g_cableGate = xSemaphoreCreateMutex();
  g_state.speed = g_settings.speed;
  cableSetup(&g_cable, memory, RING_SIZE, PART_COUNT, g_state.speed, cableWrite);
  g_cable.isServer = 1;
  g_cable.patience = 60000;

  Serial2.setRxBufferSize(2048);
  Serial2.setTxBufferSize(SEND_QUEUE);
  Serial2.begin(g_state.speed, SERIAL_8N1, PIN_RX, PIN_TX);
  xTaskCreate(cableTask, "cable", 4096, NULL, 5, NULL);
}
