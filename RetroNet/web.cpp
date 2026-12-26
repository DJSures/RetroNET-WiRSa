#include "web.h"
#include "disk.h"
#include "text.h"
#include <Network.h>
#include <esp_heap_caps.h>
#include <mbedtls/platform.h>
#include <fcntl.h>
#include <unistd.h>

#define PATIENCE  20000           /* Milliseconds without a byte */
#define REDIRECTS 6
#define PAUSE     1000            /* Between two requests to a host */
#define REST      900000UL        /* For a host that has had enough */
#define HOSTS     8

/* Its robots.txt is closed to crawlers, but a note in it welcomes hobbyists who fetch what somebody chose */
static const char PERMITTED_HOST[] = "discmaster.textfiles.com";

#define HALF      16896           /* An encrypted connection has two buffers of nearly this size */

static SemaphoreHandle_t g_large, g_largeGate, g_hostGate, g_robotsGate;

/* ---------------------------------------------------------------- memory */

/*
 * Set aside at the start, because later there is no piece of this size left between the many small ones. It is enough
 * for the buffers of a connection, or for the 32 KB an unpacker looks back.
 */
static uint8_t     *g_reserve;
static TaskHandle_t g_owner;      /* The task that may use the reserve */
static bool         g_isUsed[2];

uint32_t freeMemory() {

  return heap_caps_get_free_size(MALLOC_CAP_8BIT);
}

uint32_t leastMemory() {

  return heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT);
}

void *takeLarge(size_t size) {

  /* Only the owner comes here, so there is nobody to race with */
  if (g_owner == xTaskGetCurrentTaskHandle() && g_reserve != NULL) {

    if (size > HALF && size <= 2 * HALF && !g_isUsed[0] && !g_isUsed[1]) {

      g_isUsed[0] = g_isUsed[1] = true;
      return g_reserve;
    }

    for (int i = 0; i < 2 && size <= HALF; i++) {

      if (!g_isUsed[i]) {

        g_isUsed[i] = true;
        return g_reserve + i * HALF;
      }
    }
  }

  return malloc(size);
}

/* The size tells whether it was one half or both */
void freeLarge(void *memory, bool isWhole) {

  uint8_t *place = (uint8_t *)memory;

  if (place == NULL || g_reserve == NULL || place < g_reserve || place >= g_reserve + 2 * HALF) {

    free(memory);
    return;
  }

  g_isUsed[(place - g_reserve) / HALF] = false;

  if (isWhole)
    g_isUsed[1] = false;
}

/* The memory of the encryption: only its two buffers are large */
static void *secureCalloc(size_t count, size_t size) {

  size_t length = count * size;

  if (length < HALF - 1024 || length > HALF)
    return calloc(count, size);

  void *memory = takeLarge(length);

  if (memory != NULL)
    memset(memory, 0, length);

  return memory;
}

static void secureFree(void *memory) {

  freeLarge(memory, false);
}

void openGates() {

  g_reserve = (uint8_t *)malloc(2 * HALF);
  g_large = xSemaphoreCreateCounting(2, 2);
  g_largeGate = xSemaphoreCreateMutex();
  g_hostGate = xSemaphoreCreateMutex();
  g_robotsGate = xSemaphoreCreateMutex();
  mbedtls_platform_set_calloc_free(secureCalloc, secureFree);
}

bool LargeTask::take(size_t piece, uint32_t beside, uint32_t single, uint32_t patience) {

  uint32_t since = millis();

  if (_isHeld)
    return true;

  if (xSemaphoreTake(g_large, pdMS_TO_TICKS(patience)) != pdTRUE)
    return false;

  while (true) {

    xSemaphoreTake(g_largeGate, portMAX_DELAY);

    if (g_owner == NULL && freeMemory() > beside && heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) > single) {

      g_owner = xTaskGetCurrentTaskHandle();
      _isOwner = _isHeld = true;
    } else if (freeMemory() > beside + 2 * HALF && heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) > piece) {

      _isHeld = true;
    }

    xSemaphoreGive(g_largeGate);

    if (_isHeld)
      return true;

    if (millis() - since >= patience) {

      xSemaphoreGive(g_large);
      return false;
    }

    delay(50);
  }
}

void LargeTask::release() {

  if (!_isHeld)
    return;

  if (_isOwner)
    g_owner = NULL;

  xSemaphoreGive(g_large);
  _isHeld = _isOwner = false;
}

/* ---------------------------------------------------------------- manners */

struct Host {

  String   name;
  uint32_t last = 0;              /* When the next request may go out */
  uint32_t restsSince = 0, rest = 0;
  String   rules;                 /* Lines of robots.txt for us: + or - and a pattern */
  uint32_t rulesAt = 0;
  bool     hasRules = false;
  uint32_t pause = PAUSE;
};

static Host g_hosts[HOSTS];

/* The entry of a host, or the one that has not been used for the longest time. Call it with the gate closed. */
static Host &hostOf(const String &name) {

  Host *oldest = &g_hosts[0];

  for (Host &host : g_hosts) {

    if (host.name == name)
      return host;

    if (host.name.length() == 0 || (oldest->name.length() > 0 && (int32_t)(host.last - oldest->last) < 0))
      oldest = &host;
  }

  *oldest = Host();
  oldest->name = name;

  return *oldest;
}

/* Waits until it is polite to ask. False while the host rests. */
static bool waitTurn(const String &name) {

  uint32_t wait = 0;

  xSemaphoreTake(g_hostGate, portMAX_DELAY);

  Host &host = hostOf(name);
  uint32_t now = millis();
  bool rests = host.rest > 0 && now - host.restsSince < host.rest;

  if (!rests) {

    host.rest = 0;
    wait = host.last != 0 && (int32_t)(host.last - now) > 0 ? host.last - now : 0;
    host.last = now + wait + host.pause;
  }

  xSemaphoreGive(g_hostGate);

  if (rests)
    return false;

  delay(wait);

  return true;
}

static void letRest(const String &name, uint32_t duration) {

  xSemaphoreTake(g_hostGate, portMAX_DELAY);

  Host &host = hostOf(name);

  host.restsSince = millis();
  host.rest = duration;

  xSemaphoreGive(g_hostGate);
}

static bool matchesRule(String pattern, const String &path) {

  bool isAnchored = pattern.endsWith("$");
  int position = 0, at = 0;
  bool isFirst = true;

  if (isAnchored)
    pattern.remove(pattern.length() - 1);

  while (true) {

    int star = pattern.indexOf('*', at);
    String part = star < 0 ? pattern.substring(at) : pattern.substring(at, star);

    if (isFirst && !path.startsWith(part))
      return false;

    if (isFirst) {

      position = part.length();
    } else if (isAnchored && star < 0) {

      return (int)path.length() - (int)part.length() >= position && path.endsWith(part);
    } else {

      int found = path.indexOf(part, position);

      if (found < 0)
        return false;

      position = found + part.length();
    }

    if (star < 0)
      return !isAnchored || position == (int)path.length();

    isFirst = false;
    at = star + 1;
  }
}

/* The longest matching rule wins, and permission wins a tie */
static bool isAllowed(const String &rules, const String &path) {

  int best = -1, at = 0;
  bool isGood = true;

  while (at < (int)rules.length()) {

    int end = rules.indexOf('\n', at);
    String pattern = rules.substring(at + 1, end);
    bool allows = rules[at] == '+';

    if (matchesRule(pattern, path) && ((int)pattern.length() > best || ((int)pattern.length() == best && allows))) {

      best = pattern.length();
      isGood = allows;
    }

    at = end + 1;
  }

  return isGood;
}

/* Keeps the group for this product, or else the one for everybody */
static void readRobots(ByteSource &source, String &rules, uint32_t &pause) {

  String own, common, line;
  bool isOwn = false, isCommon = false, hasOwn = false, readsAgents = false;
  uint32_t ownPause = PAUSE, commonPause = PAUSE;
  int value;

  do {

    value = source.read();

    if (value >= 0 && value != '\n') {

      if (line.length() < 300)
        line += (char)value;

      continue;
    }

    int comment = line.indexOf('#');

    if (comment >= 0)
      line.remove(comment);

    int colon = line.indexOf(':');
    String name = colon > 0 ? line.substring(0, colon) : String();
    String text = colon > 0 ? line.substring(colon + 1) : String();

    name.trim();
    name.toLowerCase();
    text.trim();
    line = "";

    if (name == "user-agent") {

      if (!readsAgents)
        isOwn = isCommon = false;

      readsAgents = true;
      isOwn |= text.equalsIgnoreCase(PRODUCT);
      isCommon |= text == "*";
      hasOwn |= isOwn;
      continue;
    }

    if (name.length() == 0)
      continue;

    readsAgents = false;

    if (name == "crawl-delay") {

      uint32_t wanted = constrain(text.toInt(), 1L, 60L) * 1000;

      if (isOwn)
        ownPause = wanted;

      if (isCommon)
        commonPause = wanted;
    }

    if ((name == "allow" || name == "disallow") && text.length() > 0) {

      String rule = (name == "allow" ? "+" : "-") + text + "\n";

      if (isOwn && own.length() < 3000)
        own += rule;

      if (isCommon && common.length() < 3000)
        common += rule;
    }
  } while (value >= 0);

  rules = hasOwn ? own : common;
  pause = hasOwn ? ownPause : commonPause;
}

/* Asks for robots.txt once a day. A missing file allows everything, a failing server nothing. */
static bool isPermitted(const String &root, const String &name, const String &path, String &error) {

  String rules;
  uint32_t pause = PAUSE;
  bool isKnown;

  if (name == PERMITTED_HOST)
    return true;

  xSemaphoreTake(g_robotsGate, portMAX_DELAY);
  xSemaphoreTake(g_hostGate, portMAX_DELAY);

  Host &host = hostOf(name);

  isKnown = host.hasRules && millis() - host.rulesAt < 86400000UL;
  rules = host.rules;

  xSemaphoreGive(g_hostGate);

  if (!isKnown) {

    WebReader reader;
    String reason;
    bool isOpen = reader.open(root + "/robots.txt", 0, false, reason);

    if (!isOpen && (reader.status < 400 || reader.status >= 500)) {

      xSemaphoreGive(g_robotsGate);
      error = name + " does not answer.";

      return false;
    }

    if (isOpen)
      readRobots(reader, rules, pause);

    xSemaphoreTake(g_hostGate, portMAX_DELAY);

    Host &again = hostOf(name);

    again.rules = rules;
    again.rulesAt = millis();
    again.hasRules = true;
    again.pause = pause;

    xSemaphoreGive(g_hostGate);
  }

  xSemaphoreGive(g_robotsGate);

  if (isAllowed(rules, path))
    return true;

  error = name + " does not permit automated access to this address.";

  return false;
}

/* A hostile link must not reach the home network */
static bool isPublic(const IPAddress &address) {

  uint8_t a = address[0], b = address[1];

  return !(a == 0 || a == 10 || a == 127 || a >= 224 || (a == 100 && b >= 64 && b < 128) || (a == 169 && b == 254)
    || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168) || (a == 198 && (b == 18 || b == 19)));
}

/* ---------------------------------------------------------------- requests */

void WebReader::close() {

  if (_client != NULL) {

    _client->stop();
    delete _client;
  }

  _client = NULL;
  _held = _at = 0;
  _place.release();
}

int WebReader::pull(uint8_t *data, size_t length) {

  uint32_t since = millis();

  while (_client != NULL) {

    int got = _client->read(data, length);

    if (got > 0)
      return got;

    if (!_client->connected() && _client->available() <= 0)
      return 0;

    if (millis() - since > PATIENCE)
      return -1;

    delay(2);
  }

  return -1;
}

bool WebReader::headerLine(String &line) {

  line = "";

  while (true) {

    if (_at == _held) {

      _held = pull(_buffer, sizeof(_buffer));
      _at = 0;

      if (_held <= 0) {

        _held = 0;
        return false;
      }
    }

    char c = _buffer[_at++];

    if (c == '\n')
      return true;

    if (c != '\r' && line.length() < 1000)
      line += c;
  }
}

/* One request. next is set when the host sends us elsewhere, rest when it wants a pause. */
bool WebReader::request(const String &url, uint32_t offset, bool isPolite, String &next, int &rest, String &error) {

  bool isSecure = url.startsWith("https://");
  int from = isSecure ? 8 : 7;
  int slash = url.indexOf('/', from);
  String host = slash < 0 ? url.substring(from) : url.substring(from, slash);
  String path = slash < 0 ? String("/") : url.substring(slash);
  String root = url.substring(0, from) + host;
  String line;
  int port = isSecure ? 443 : 80, colon = host.indexOf(':');
  String name = colon < 0 ? host : host.substring(0, colon);
  IPAddress address;

  if (!isSecure && !url.startsWith("http://")) {

    error = "Only web addresses can be fetched.";
    isFinal = true;

    return false;
  }

  if (colon >= 0)
    port = host.substring(colon + 1).toInt();

  error = name + " does not answer.";

  if (isPolite && !isPermitted(root, name, path, error)) {

    isFinal = error.indexOf("permit") > 0;
    return false;
  }

  if (isPolite && !waitTurn(name)) {

    error = name + " is busy and asked for a pause.";
    isFinal = true;

    return false;
  }

  if (!Network.hostByName(name.c_str(), address))
    return false;

  if (isPolite && !isPublic(address)) {

    error = name + " is not a public address.";
    isFinal = true;

    return false;
  }

  if (isSecure) {

    if (!_place.take(HALF)) {

      error = "The server is busy. Try again in a minute.";
      return false;
    }

    NetworkClientSecure *secure = new NetworkClientSecure();

    secure->useBuiltinCACertBundle();
    secure->setHandshakeTimeout(20);
    secure->setConnectionTimeout(15000);
    _client = secure;

    if (!secure->connect(address, port, name.c_str(), NULL, NULL, NULL))
      return false;
  } else {

    _client = new NetworkClient();

    if (!_client->connect(address, port, 15000))
      return false;
  }

  String text = "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\nUser-Agent: " PRODUCT "/" FIRMWARE_VERSION "\r\nAccept: */*\r\nConnection: close\r\n";

  if (offset > 0)
    text += "Range: bytes=" + String(offset) + "-\r\n";

  text += "\r\n";

  if (_client->write((const uint8_t *)text.c_str(), text.length()) != text.length() || !headerLine(line))
    return false;

  status = line.substring(line.indexOf(' ') + 1).toInt();
  _isChunked = _isBroken = false;
  length = -1;
  start = 0;

  while (headerLine(line) && line.length() > 0) {

    int split = line.indexOf(':');
    String key = line.substring(0, split), value = line.substring(split + 1);

    key.toLowerCase();
    value.trim();

    if (key == "content-length")
      length = strtoll(value.c_str(), NULL, 10);
    else if (key == "transfer-encoding")
      _isChunked = value.equalsIgnoreCase("chunked");
    else if (key == "location")
      next = value.startsWith("/") ? (value.startsWith("//") ? url.substring(0, from - 2) + value : root + value) : value;
    else if (key == "retry-after")
      rest = value.toInt();
    else if (key == "content-range" && status == 206)
      start = strtoul(value.c_str() + 6, NULL, 10);
  }

  _left = _isChunked ? 0 : length;

  if (_isChunked)
    length = -1;

  return status > 0;
}

bool WebReader::open(const String &url, uint32_t offset, bool isPolite, String &error) {

  String target = url;
  bool hasWaited = false;

  status = 0;
  isFinal = false;

  for (int hop = 0; hop <= REDIRECTS; hop++) {

    String next;
    int rest = -1;

    if (!request(target, offset, isPolite, next, rest, error)) {

      close();
      return false;
    }

    if (status == 200 || status == 206)
      return true;

    close();

    if (status >= 300 && status < 400 && next.length() > 0) {

      target = next;
      continue;
    }

    int from = target.indexOf("//") + 2, slash = target.indexOf('/', from);
    String host = slash < 0 ? target.substring(from) : target.substring(from, slash);

    if (status == 429 || status == 503) {

      /* A short pause the host itself has named is worth waiting for */
      if (!hasWaited && rest >= 0 && rest <= 10) {

        hasWaited = true;
        delay(rest * 1000);
        continue;
      }

      if (isPolite)
        letRest(host, max(REST, rest > 0 ? min(rest, 86400) * 1000UL : 0UL));

      error = host + " is busy and asked for a pause.";
      isFinal = true;

      return false;
    }

    error = host + " answered " + String(status) + ".";
    isFinal = true;

    return false;
  }

  error = "The address leads in circles.";
  isFinal = true;

  return false;
}

/* Reads the length of the next chunk. False at the last one. */
bool WebReader::nextChunk() {

  String line;

  /* The end of the line behind the previous chunk comes first */
  do {

    if (!headerLine(line)) {

      _isBroken = true;
      return false;
    }
  } while (line.length() == 0);

  _left = strtoul(line.c_str(), NULL, 16);

  return _left > 0;
}

int WebReader::read(uint8_t *data, size_t size) {

  if (_client == NULL || _isBroken)
    return -1;

  if (_isChunked && _left == 0 && !nextChunk()) {

    if (!_isBroken)
      _isChunked = false;         /* From now on there is nothing left */

    return _isBroken ? -1 : 0;
  }

  if (_left == 0)
    return 0;

  if (_left > 0 && (int64_t)size > _left)
    size = _left;

  int got;

  if (_at < _held) {

    got = min((int)size, _held - _at);
    memcpy(data, _buffer + _at, got);
    _at += got;
  } else {

    got = pull(data, size);
  }

  /* Less than was promised */
  if (got < 0 || (got == 0 && _left > 0)) {

    _isBroken = true;
    return -1;
  }

  if (_left > 0)
    _left -= got;

  return got;
}

/* Bytes one by one come through the buffer too, so that a slow library is not called for each */
int WebReader::read() {

  if (_at < _held && _left != 0) {

    if (_left > 0)
      _left--;

    return _buffer[_at++];
  }

  if (_client == NULL || _isBroken)
    return -1;

  if (_isChunked && _left == 0 && !nextChunk()) {

    if (!_isBroken)
      _isChunked = false;

    return -1;
  }

  if (_left == 0)
    return -1;

  if (_at == _held) {

    _held = pull(_buffer, sizeof(_buffer));
    _at = 0;

    if (_held <= 0) {

      _isBroken = _left > 0 || _held < 0;
      _held = 0;

      return -1;
    }
  }

  return read();
}

String fetchText(const String &url, unsigned limit) {

  WebReader reader;
  String text, error;

  if (!reader.open(url, 0, false, error))
    return "";

  for (int value = reader.read(); value >= 0 && text.length() < limit; value = reader.read())
    text += (char)value;

  return text;
}

bool fetchFile(const String &url, const String &path, uint32_t limit, bool isPolite, String &error) {

  WebReader reader;
  String part = path + ".PRT";
  uint8_t *buffer = (uint8_t *)malloc(2048);
  uint32_t total = 0;
  int got = -1;

  if (buffer != NULL && reader.open(url, 0, isPolite, error)) {

    DiskFile file;

    if (file.open(part, O_WRONLY | O_CREAT | O_TRUNC)) {

      while ((got = reader.read(buffer, 2048)) > 0) {

        total += got;

        if (total > limit || !file.write(buffer, got)) {

          error = total > limit ? "The file is too large." : "The SD card is full.";
          got = -2;
          break;
        }
      }

      if (got == -1)
        error = "The connection closed early.";
    } else {

      error = "The SD card cannot be written.";
    }
  }

  free(buffer);
  reader.close();

  if (got != 0) {

    unlink(part.c_str());
    return false;
  }

  unlink(path.c_str());

  return rename(part.c_str(), path.c_str()) == 0;
}
