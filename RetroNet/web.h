#pragma once
#include "config.h"
#include "json.h"
#include <NetworkClientSecure.h>

/* Bytes that can hold anything. The numbers of the core include memory that only takes whole words. */
uint32_t freeMemory();
uint32_t leastMemory();

/*
 * There is memory for two large things at a time: encrypted connections, which need 45 KB each, and unpacking, which
 * needs as much. Whoever wants to do one of them takes a place here first, and says how large the largest piece will
 * be. One of the two gets the reserve, a piece of memory set aside at the start. The other one waits until there is
 * enough beside it. Nobody may wait for a second place while holding the first.
 */
class LargeTask {
public:
  ~LargeTask() { release(); }
  /*
   * beside: what the task needs in addition to its large pieces, with something to spare for the others.
   * single: the largest piece of that. The defaults are those of an encrypted connection.
   */
  bool take(size_t piece, uint32_t beside = 26000, uint32_t single = 5000, uint32_t patience = 60000);
  void release();
private:
  bool _isHeld = false, _isOwner = false;
};

/* A large piece of memory for the task that holds a place, up to 33 KB from the reserve */
void *takeLarge(size_t size);
void  freeLarge(void *memory, bool isWhole = true);

void openGates();

/* Set by the start-up: whether there is a network, and the address in it */
bool   hasNetwork();
String homeAddress();

/*
 * The answer of a web server. A polite request obeys robots.txt, leaves pauses between requests to a host, keeps away
 * from hosts that asked for rest, and never goes to an address in the home network.
 */
class WebReader : public ByteSource {
public:
  ~WebReader() { close(); }

  bool open(const String &url, uint32_t offset, bool isPolite, String &error);
  void close();
  int  read() override;
  int  read(uint8_t *data, size_t length);          /* 0 at the end, -1 when the connection broke */

  int      status = 0;
  bool     isFinal = false;                         /* The host answered, and asking again would not help */
  uint32_t start = 0;                               /* Where the answer begins. Zero when the host cannot resume. */
  int64_t  length = -1;                             /* Bytes from there on, when the host names them */
private:
  bool request(const String &url, uint32_t offset, bool isPolite, String &next, int &rest, String &error);
  int  pull(uint8_t *data, size_t length);
  bool headerLine(String &line);
  bool nextChunk();
  NetworkClient *_client = NULL;
  LargeTask _place;
  uint8_t   _buffer[512];
  int       _held = 0, _at = 0;
  bool      _isChunked = false, _isBroken = false;
  int64_t   _left = -1;                             /* Of the chunk, or of everything */
};

/* Reads a short text, such as a version */
String fetchText(const String &url, unsigned limit);

/* Stores what a web server sends. The file only appears when all of it has arrived. */
bool   fetchFile(const String &url, const String &path, uint32_t limit, bool isPolite, String &error);
