#include "protocol.h"
#include "catalogue.h"
#include "clients.h"
#include "look.h"
#include "picture.h"
#include "settings.h"
#include "text.h"
#include <fcntl.h>

#define IDLE_LIMIT 1800000UL      /* Milliseconds without a command */
#define PAGE_SIZE  25
#define MOST_LINES 400

static const char WELCOME[] = "Welcome to PC RetroNET. Software, drivers and magazines for the PC you already own.";

struct Session {

  Caller &caller;
  String  client;                 /* What it said about itself: version, system, screen */
  bool    isTrusted = false;
  bool    isBroken = false;       /* Only closing the connection is unambiguous now */
};

static void answer(Session &session, const String &text) {

  if (!session.caller.print(text + "\r\n"))
    session.isBroken = true;
}

static void refuse(Session &session, const String &reason) {

  answer(session, "500 " + reason);
}

/* A leading dot is doubled, so it cannot end the list */
static void sendList(Session &session, Spool &lines) {

  String line, text = "210 List follows\r\n";

  lines.rewind();

  while (lines.next(line)) {

    if (line.startsWith("."))
      text += '.';

    text += line;
    text += "\r\n";

    if (text.length() > 1000) {

      if (!session.caller.print(text)) {

        session.isBroken = true;
        return;
      }

      text = "";
    }
  }

  answer(session, text + ".");
}

bool sendRange(Caller &caller, const Range &range, uint32_t offset) {

  DiskFile file;
  uint8_t *buffer = (uint8_t *)malloc(4096);
  uint32_t left = range.length - offset;
  bool isGood = buffer != NULL && file.open(range.path, O_RDONLY) && file.seek(range.start + offset);

  while (isGood && left > 0) {

    /* Up to the end of a sector first, because the card is fastest with whole ones */
    int part = min(left, 4096 - (range.start + range.length - left) % 512);

    isGood = file.read(buffer, part) == part && caller.write(buffer, part);
    left -= part;
  }

  free(buffer);

  return isGood;
}

/* ---------------------------------------------------------------- lists */

static void sendItems(Session &session, const Query &query) {

  Spool lines;
  int count = 0;
  bool isMaker = query.sort == "maker";

  auto head = [&](bool hasMore, const String &notice) { lines.line(String(hasMore ? "1" : "0") + "\t" + shorten(notice, 120)); };

  bool isGood = listTitles(query, head, [&](const Item &item) {

    String line = String(item.id) + "\t" + clean(shorten(nameOf(item), 80)) + "\t" + (item.year > 0 ? String(item.year) : String()) + "\t"
      + shorten(item.platform, 20) + "\t" + item.source;

    if (isMaker)
      line += "\t" + shorten(item.maker, 40);

    lines.line(line);
    count++;
  });

  if (!isGood && count == 0) {

    Spool empty;

    empty.line("0\tThe website with the lists does not answer.");
    sendList(session, empty);

    return;
  }

  sendList(session, lines);
}

/* 3/oldest/MS-DOS/m is page, order, platform and first letter */
static void readPage(const String &text, Query &query) {

  query.page = constrain(fieldAt(text, 0, '/').toInt(), 1L, 5000L);
  query.sort = fieldAt(text, 1, '/');
  query.platform = fieldAt(text, 2, '/');
  query.letter = fieldAt(text, 3, '/');
}

static void listCommand(Session &session, const String &argument) {

  Query query;
  int space = argument.indexOf(' ');
  String node = space < 0 ? String() : argument.substring(space + 1);
  int colon = node.indexOf(':');
  String source = colon < 0 ? node : node.substring(0, colon), path = colon < 0 ? String() : node.substring(colon + 1);

  readPage(space < 0 ? argument : argument.substring(0, space), query);
  query.size = PAGE_SIZE;

  if (source == "*") {

    bool isMixed = false;

    for (const CategoryInfo &category : CATEGORIES)
      isMixed |= category.isMixed && path == category.id;

    /* Discs and magazines name no platform, so it would hide most of them */
    if (!isMixed)
      query.platform = "";

    query.category = path;
  } else {

    query.platform = "";
    query.source = source;
    query.node = path;

    /* Sections and no titles */
    if (path.length() == 0 && query.sort != "random") {

      Spool lines;

      lines.line("0");
      sendList(session, lines);

      return;
    }
  }

  sendItems(session, query);
}

static void sectionsCommand(Session &session, const String &argument) {

  Spool lines;

  if (argument.length() == 0) {

    for (const CategoryInfo &category : CATEGORIES)
      lines.line(String("*:") + category.id + "\t0\t" + category.name);

    for (const SourceInfo &source : SOURCES)
      lines.line(String(source.id) + ":\t1\t" + source.name);

    sendList(session, lines);

    return;
  }

  int colon = argument.indexOf(':');
  String source = colon < 0 ? argument : argument.substring(0, colon), path = colon < 0 ? String() : argument.substring(colon + 1);

  bool isGood = listSections(source, path, [&](const String &id, const String &name, const String &, bool hasChildren) {

    lines.line(source + ":" + id + "\t" + (hasChildren ? "1" : "0") + "\t" + shorten(name, 60) + "\t0");
  });

  if (isGood)
    sendList(session, lines);
  else
    refuse(session, "The website with the lists does not answer.");
}

/* ---------------------------------------------------------------- one title */

static void infoCommand(Session &session, uint32_t id) {

  LineFile file;
  Spool lines;
  String line, error;
  int written = 0;
  bool isText = false;

  if (!openDetails(id, file, error)) {

    refuse(session, error);
    return;
  }

  while (file.next(line)) {

    if (line.startsWith("F\t")) {

      lines.line(fieldAt(line, 1) + ": " + fieldAt(line, 2));
    } else if (line.startsWith("D\t")) {

      if (!isText)
        lines.line("");

      isText = true;

      wrapText(line.substring(2), 72, [&](const String &part) {

        if (written++ < MOST_LINES)
          lines.line(part);
      });
    }
  }

  sendList(session, lines);
}

static void sourcesCommand(Session &session, uint32_t id) {

  LineFile file;
  Spool lines;
  String line, error;
  int number = 0;

  if (!openDetails(id, file, error)) {

    refuse(session, error);
    return;
  }

  while (file.next(line)) {

    if (line.startsWith("S\t") && number < 200)
      lines.line(String(number++) + "\t" + fieldAt(line, 1) + "\t" + fieldAt(line, 2) + "\t" + shorten(fieldAt(line, 3), 80));
  }

  sendList(session, lines);
}

static void imageCommand(Session &session, const String &argument) {

  Picture picture;
  String address, error;
  int count;
  int width = constrain(fieldAt(argument, 2, ' ').toInt(), 16L, 1024L), height = constrain(fieldAt(argument, 3, ' ').toInt(), 16L, 768L);

  if (!findPicture(strtoul(argument.c_str(), NULL, 10), fieldAt(argument, 1, ' ').toInt(), address, count, error)
    || !makePicture(address, width, height, fieldAt(argument, 4, ' ').toInt(), picture, error)) {

    refuse(session, error);
    return;
  }

  answer(session, "250 " + String(bitmapSize(picture)));

  /* Small pieces are collected, because each of them would be a packet of its own */
  std::vector<uint8_t> buffer;

  buffer.reserve(2048);

  bool isGood = sendBitmap(picture, [&](const uint8_t *data, int length) {

    if (buffer.size() + length > 2048) {

      if (!session.caller.write(buffer.data(), buffer.size()))
        return false;

      buffer.clear();
    }

    buffer.insert(buffer.end(), data, data + length);

    return true;
  });

  session.isBroken |= !isGood || !session.caller.write(buffer.data(), buffer.size());
}

/* ---------------------------------------------------------------- downloads */

static void filesCommand(Session &session, uint32_t id) {

  JobInfo job;
  LineFile file;
  Spool lines;
  String line;

  if (!getJob(id, job) || job.state != JOB_READY) {

    refuse(session, "That download is not ready.");
    return;
  }

  lines.line("0\t" + String(job.size) + "\t" + dosName(job.name));

  if (job.files > 0 && file.open(jobFolder(id) + "/FILES.TXT")) {

    while (file.next(line))
      lines.line(fieldAt(line, 0) + "\t" + fieldAt(line, 1) + "\t" + fieldAt(line, 4));
  }

  sendList(session, lines);
}

static void statusCommand(Session &session, uint32_t id) {

  JobInfo job;

  if (!getJob(id, job)) {

    refuse(session, "That download no longer exists.");
    return;
  }

  answer(session, String("200 ") + (job.state == JOB_READY ? "READY" : job.state == JOB_FAILED ? "FAILED" : "BUSY") + "\t" + job.percent + "\t" + clean(shorten(job.message, 120)));
}

static void getCommand(Session &session, const String &argument) {

  Entry entry;
  Range range;

  if (!findJobFile(strtoul(argument.c_str(), NULL, 10), fieldAt(argument, 1, ' ').toInt(), entry, range)) {

    refuse(session, "That file no longer exists.");
    return;
  }

  uint32_t offset = min((uint32_t)strtoul(fieldAt(argument, 2, ' ').c_str(), NULL, 10), range.length);

  answer(session, "250 " + String(range.length - offset));
  session.isBroken |= !sendRange(session.caller, range, offset);
}

static void lookCommand(Session &session, const String &argument) {

  LookPage found;
  Spool rows, lines;
  String line, error;

  if (!lookInside(strtoul(argument.c_str(), NULL, 10), fieldAt(argument, 2, ' '), fieldAt(argument, 1, ' ').toInt(), found, rows, error)) {

    refuse(session, error);
    return;
  }

  lines.line(String(found.hasMore ? "1" : "0") + "\t" + found.count + "\t" + clean(shorten(found.title, 80)));
  rows.rewind();

  while (rows.next(line))
    lines.line(fieldAt(line, 0) + "\t" + fieldAt(line, 1) + "\t" + fieldAt(line, 2) + "\t" + shorten(fieldAt(line, 3), 80));

  sendList(session, lines);
}

static void readCommand(Session &session, const String &argument) {

  LookText found;
  Spool text, lines;
  String line, error;

  if (!readInside(strtoul(argument.c_str(), NULL, 10), fieldAt(argument, 2, ' '), fieldAt(argument, 1, ' ').toInt(), found, text, error)) {

    refuse(session, error);
    return;
  }

  lines.line(String(found.hasMore ? "1" : "0") + "\t" + (found.isText ? "T" : "B") + "\t" + found.size + "\t" + clean(shorten(found.name, 80)));
  text.rewind();

  while (text.next(line))
    lines.line(line);

  sendList(session, lines);
}

/* ---------------------------------------------------------------- the conversation */

static void execute(Session &session, const String &command, const String &argument) {

  uint32_t number = strtoul(argument.c_str(), NULL, 10);

  if (command == "HELLO") {

    session.client = shorten(argument, 80);
    session.isTrusted |= g_settings.code.length() == 0;
    answer(session, String(session.isTrusted ? "200 " : "401 ") + clean(g_settings.name));
  } else if (command == "PASS") {

    session.isTrusted = g_settings.code.length() == 0 || argument == g_settings.code;

    if (!session.isTrusted)
      delay(1500);

    answer(session, session.isTrusted ? "200 Welcome" : "401 That code is not right");
  } else if (!session.isTrusted) {

    answer(session, "401 Access code required");
  } else if (command == "NOOP") {

    answer(session, "200 OK");
  } else if (command == "MOTD") {

    Spool lines;
    String version = fieldAt(session.client, 0, ' '), text;

    /* Versions are dates, so they compare like words. The clients in this firmware are the newest it knows. */
    if (isdigit((uint8_t)version[0]) && version < CLIENT_VERSION)
      text = "This terminal is out of date. Version " CLIENT_VERSION " waits on your server: open /client there in a browser, or call with a terminal program. ";

    wrapText(text + WELCOME, 70, [&](const String &line) { lines.line(line); });
    sendList(session, lines);
  } else if (command == "STATS") {

    uint32_t titles = 0, places = 0;

    countTitles(titles, places);
    answer(session, "200 " + String(titles) + "\t" + places + "\t" + (int)(sizeof(SOURCES) / sizeof(SOURCES[0])));
  } else if (command == "WARP") {

    Query query;

    query.size = PAGE_SIZE;
    query.platform = argument;
    query.sort = "random";
    query.isAnywhere = argument.length() == 0;
    sendItems(session, query);
  } else if (command == "CATS") {

    sectionsCommand(session, argument);
  } else if (command == "LIST") {

    listCommand(session, argument);
  } else if (command == "FIND") {

    Query query;
    int space = argument.indexOf(' ');

    readPage(space < 0 ? argument : argument.substring(0, space), query);
    query.size = PAGE_SIZE;
    query.text = space < 0 ? String() : argument.substring(space + 1);
    query.text.trim();
    sendItems(session, query);
  } else if (command == "INFO") {

    infoCommand(session, number);
  } else if (command == "SRCS") {

    sourcesCommand(session, number);
  } else if (command == "IMG") {

    imageCommand(session, argument);
  } else if (command == "PREP") {

    String error;
    uint32_t job = enqueueJob(number, fieldAt(argument, 1, ' ').toInt(), error);

    if (job != 0)
      answer(session, "200 " + String(job));
    else
      refuse(session, error);
  } else if (command == "STAT") {

    statusCommand(session, number);
  } else if (command == "FILES") {

    filesCommand(session, number);
  } else if (command == "LOOK") {

    lookCommand(session, argument);
  } else if (command == "READ") {

    readCommand(session, argument);
  } else if (command == "GET") {

    getCommand(session, argument);
  } else if (command == "FOLD") {

    refuse(session, "This small server cannot send a whole folder. Take its files one by one.");
  } else if (command == "SAVE") {

    answer(session, "403 This server shares no disk with you");
  } else {

    answer(session, "502 Unknown command");
  }
}

void serveClient(Caller &caller) {

  Session session = { caller };
  String line;

  while (!session.isBroken && caller.line(line, 512, IDLE_LIMIT)) {

    int space = line.indexOf(' ');
    String command = upper(space < 0 ? line : line.substring(0, space)), argument = space < 0 ? String() : line.substring(space + 1);

    argument.trim();

    if (command.length() == 0)
      continue;

    if (command == "QUIT") {

      answer(session, "200 Goodbye");
      return;
    }

    execute(session, command, argument);
  }
}
