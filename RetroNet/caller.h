#pragma once
#include "config.h"
#include <NetworkClient.h>

/* Somebody at the other end of a line, whatever the line is made of */
class Caller {
public:
  virtual ~Caller() {}
  virtual int  read(uint8_t *data, int length, uint32_t patience) = 0;      /* 0 when nothing came, -1 when the line is closed */
  virtual bool write(const uint8_t *data, size_t length) = 0;

  bool print(const String &text) { return write((const uint8_t *)text.c_str(), text.length()); }
  bool line(String &text, unsigned limit, uint32_t patience);                /* False when the line is closed or stays silent */

  String name;                                      /* An address, or "Cable" */
private:
  uint8_t _buffer[128];
  int     _length = 0, _at = 0;
protected:
  int     kept(uint8_t *data, int length);          /* What came along with the last line */
};

class NetCaller : public Caller {
public:
  NetCaller(const NetworkClient &client);
  ~NetCaller() { _client.stop(); }
  int  read(uint8_t *data, int length, uint32_t patience) override;
  bool write(const uint8_t *data, size_t length) override;
private:
  NetworkClient _client;
};

/* One of the two calls the client makes over the cable */
class CableCaller : public Caller {
public:
  CableCaller(int line);
  ~CableCaller();
  int  read(uint8_t *data, int length, uint32_t patience) override;
  bool write(const uint8_t *data, size_t length) override;
private:
  int _line;
};

/* Starts a conversation in a task of its own. The task deletes the caller. False when there is no room for one more. */
bool serve(Caller *caller, void (*conversation)(Caller &caller));
bool hasRoom();
int  callerCount();

/* ---------------------------------------------------------------- the serial port */

struct CableState {

  int  speed = 0;
  int  calls = 0;                                   /* 0 to 2 */
  bool isTerminal = false;
};

void       startCable();
CableState cableState();

/* The port itself, for the terminal and its transfers */
int  portByte(uint32_t patience);                   /* -1 when nothing came */
void portSend(const uint8_t *data, int length);
void portFlush();                                   /* Waits until everything has left */

/* The same for the menu. -2 when the client calls instead of a person. */
int  portKey(uint32_t patience);
