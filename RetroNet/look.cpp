#include "look.h"
#include "text.h"
#include <fcntl.h>
#include <unistd.h>

#define TEXT_WIDTH  80
#define TEXT_LIMIT  1048576UL
#define DUMP_WIDTH  16

/* An archive and the folder on the card that has its content */
struct Container {

  String folder, name;                              /* name is that of the archive itself */
  Range  original;
  bool   isOpen = false;                            /* Its content is there */
};

/* Numbers with dots, and perhaps a slash and another number */
static bool parsePlace(const String &place, std::vector<int> &chain, int &folder) {

  int slash = place.indexOf('/');
  String numbers = slash < 0 ? place : place.substring(0, slash);

  folder = 0;

  if (place.length() > 60)
    return false;

  for (unsigned i = 0; i < place.length(); i++) {

    if (!isdigit((uint8_t)place[i]) && place[i] != '.' && place[i] != '/')
      return false;
  }

  if (slash >= 0)
    folder = place.substring(slash + 1).toInt();

  for (int i = 0, at = 0; numbers.length() > 0 && at >= 0; i++) {

    chain.push_back(fieldAt(numbers, i, '.').toInt());
    at = numbers.indexOf('.', at);
    at = at < 0 ? -1 : at + 1;
  }

  return chain.size() <= 8;
}

static String joinChain(const std::vector<int> &chain, size_t count) {

  String text;

  for (size_t i = 0; i < count; i++)
    text += (i > 0 ? "." : "") + String(chain[i]);

  return text;
}

static String parentOf(const String &path) {

  int slash = path.lastIndexOf('/');

  return slash < 0 ? String() : path.substring(0, slash);
}

/* Goes down the first "depth" archives of the chain, and unpacks those that nobody has opened yet */
static bool openChain(uint32_t id, const std::vector<int> &chain, size_t depth, Container &box, String &error) {

  static SemaphoreHandle_t gate = xSemaphoreCreateMutex();
  JobInfo job;

  if (!getJob(id, job) || job.state != JOB_READY) {

    error = "That download is not ready.";
    return false;
  }

  box.folder = jobFolder(id);
  box.name = job.name;
  box.original.path = box.folder + "/ORIGINAL.BIN";
  box.original.length = job.size;
  box.isOpen = job.files > 0;

  for (size_t i = 0; i < depth; i++) {

    Entry entry;
    Container inner;
    int files, damaged;

    if (!findEntry(box.folder, box.name, chain[i], entry)) {

      error = "That place does not exist.";
      return false;
    }

    inner.folder = jobFolder(id) + "/L" + joinChain(chain, i + 1);
    inner.name = leafOf(entry.path);
    inner.original = rangeOf(box.folder, box.original, entry);
    inner.isOpen = true;

    xSemaphoreTake(gate, portMAX_DELAY);

    bool isThere = fileExists(inner.folder + "/FILES.TXT") || unpackArchive(inner.original, inner.folder, files, damaged, [](int) {}, error);

    xSemaphoreGive(gate);

    if (!isThere)
      return false;

    box = inner;
  }

  return true;
}

static String folderName(const Container &box, int number) {

  LineFile file;
  String line;

  if (number > 0 && file.open(box.folder + "/FOLDERS.TXT")) {

    while (file.next(line)) {

      if (--number == 0)
        return line;
    }
  }

  return "";
}

static int folderNumber(const Container &box, const String &path) {

  LineFile file;
  String line;

  if (path.length() == 0 || !file.open(box.folder + "/FOLDERS.TXT"))
    return 0;

  for (int number = 1; file.next(line); number++) {

    if (line == path)
      return number;
  }

  return 0;
}

static String placeOf(const std::vector<int> &chain, size_t depth, int folder) {

  return joinChain(chain, depth) + (folder > 0 ? "/" + String(folder) : String());
}

bool lookInside(uint32_t job, const String &place, int page, LookPage &found, Spool &rows, String &error) {

  std::vector<int> chain;
  Container box;
  int folder, first = (max(page, 1) - 1) * LOOK_ROWS;
  String path, line;

  error = "That place does not exist.";

  if (!parsePlace(place, chain, folder) || !openChain(job, chain, chain.size(), box, error))
    return false;

  String prefix = joinChain(chain, chain.size());

  auto add = [&](char kind, const String &where, uint32_t size, const String &name) {

    if (found.count >= first && found.count < first + LOOK_ROWS)
      rows.line(String(kind) + "\t" + where + "\t" + size + "\t" + clean(name));

    found.count++;
  };

  found.title = box.name;

  /* Something that is no archive has only itself to show */
  if (!box.isOpen) {

    add(kindOf(box.original), "0", box.original.length, box.name);
    return true;
  }

  if (folder > 0) {

    path = folderName(box, folder);

    if (path.length() == 0) {

      error = "That folder does not exist.";
      return false;
    }

    found.title += ": " + path;
    found.hasParent = true;
    found.parent = placeOf(chain, chain.size(), folderNumber(box, parentOf(path)));
  } else if (chain.size() > 0) {

    /* Back to the folder that holds this archive */
    Container outer;
    Entry entry;

    if (openChain(job, chain, chain.size() - 1, outer, error) && findEntry(outer.folder, outer.name, chain.back(), entry)) {

      found.hasParent = true;
      found.parent = placeOf(chain, chain.size() - 1, folderNumber(outer, parentOf(entry.path)));
    }
  }

  {
    LineFile folders;

    if (folders.open(box.folder + "/FOLDERS.TXT")) {

      for (int number = 1; folders.next(line); number++) {

        if (parentOf(line) == path)
          add('D', prefix + "/" + number, 0, leafOf(line));
      }
    }
  }

  LineFile files;

  if (!files.open(box.folder + "/FILES.TXT")) {

    error = "The SD card cannot be read.";
    return false;
  }

  while (files.next(line)) {

    String name = fieldAt(line, 5);

    if (parentOf(name) == path)
      add(fieldAt(line, 2)[0], (prefix.length() > 0 ? prefix + "." : String()) + fieldAt(line, 0), strtoul(fieldAt(line, 1).c_str(), NULL, 10), leafOf(name));
  }

  found.hasMore = found.count > first + LOOK_ROWS;

  return true;
}

bool findInside(uint32_t job, const String &place, Entry &entry, Range &range, String &error) {

  std::vector<int> chain;
  Container box;
  int folder;

  error = "That is not a file.";

  if (!parsePlace(place, chain, folder) || chain.size() == 0 || folder > 0 || !openChain(job, chain, chain.size() - 1, box, error))
    return false;

  if (!findEntry(box.folder, box.name, chain.back(), entry)) {

    error = "That file no longer exists.";
    return false;
  }

  range = rangeOf(box.folder, box.original, entry);
  entry.size = range.length;

  return true;
}

/* ---------------------------------------------------------------- reading */

/* Splits text into lines that fit on a screen, without what only a printer or ANSI.SYS understands */
static bool readText(DiskFile &file, uint32_t length, int first, Spool &lines) {

  uint8_t buffer[512];
  String line;
  uint32_t left = min(length, (uint32_t)TEXT_LIMIT);
  int number = 0, escape = 0, got;
  bool isOver = false;

  /* Returns false when more than the page has been seen */
  auto put = [&](const String &text) {

    if (number >= first && number < first + LOOK_LINES)
      lines.line(text);

    return ++number <= first + LOOK_LINES;
  };

  while (!isOver && left > 0 && (got = file.read(buffer, min(left, (uint32_t)sizeof(buffer)))) > 0) {

    left -= got;

    for (int i = 0; i < got && !isOver; i++) {

      uint8_t c = buffer[i];

      /* ESC [ 1 ; 33 m and its relatives */
      if (escape == 1) {

        escape = c == '[' ? 2 : 0;

        if (escape)
          continue;
      } else if (escape == 2) {

        if (!isdigit(c) && c != ';' && c != '?')
          escape = 0;

        continue;
      }

      if (c == 0x1B) {

        escape = 1;
      } else if (c == 0x1A) {

        /* DOS ends a text at this mark, and editors of the time filled the rest with anything */
        left = 0;
        length = 0;
        break;
      } else if (c == '\n') {

        if (!put(line))
          return true;

        line = "";
      } else if (c == '\t') {

        do {

          line += ' ';
        } while (line.length() % 8 != 0);
      } else if (c != '\r') {

        line += c < ' ' ? ' ' : (char)c;
      }

      while (line.length() > TEXT_WIDTH) {

        int cut = line.lastIndexOf(' ', TEXT_WIDTH);

        /* Pictures made of characters and long rows of them have no better place */
        if (cut < TEXT_WIDTH / 2)
          cut = TEXT_WIDTH;

        if (!put(line.substring(0, cut)))
          return true;

        line = line.substring(line[cut] == ' ' ? cut + 1 : cut);
      }
    }
  }

  if (line.length() > 0)
    put(line);

  if (length > TEXT_LIMIT)
    put("(The rest is not shown. Get the file to read all of it.)");

  return number > first + LOOK_LINES;
}

static bool readDump(DiskFile &file, const Range &range, int first, Spool &lines) {

  uint32_t at = (uint32_t)first * DUMP_WIDTH;
  uint8_t row[DUMP_WIDTH];

  file.seek(range.start + min(at, range.length));

  for (int i = 0; i < LOOK_LINES && at < range.length; i++) {

    int got = file.read(row, min((uint32_t)DUMP_WIDTH, range.length - at));
    char text[90];
    int length = sprintf(text, "%08X ", (unsigned)at);

    for (int n = 0; n < DUMP_WIDTH; n++)
      length += n < got ? sprintf(text + length, "%s%02X", n == DUMP_WIDTH / 2 ? "  " : " ", row[n]) : sprintf(text + length, n == DUMP_WIDTH / 2 ? "    " : "   ");

    text[length++] = ' ';
    text[length++] = ' ';

    for (int n = 0; n < got; n++)
      text[length++] = row[n] < 32 || row[n] == 127 || row[n] == 255 ? '.' : (char)row[n];

    text[length] = 0;
    lines.line(text);
    at += DUMP_WIDTH;
  }

  return at < range.length;
}

bool readInside(uint32_t job, const String &place, int page, LookText &found, Spool &lines, String &error) {

  Entry entry;
  Range range;
  DiskFile file;
  int first = (max(page, 1) - 1) * LOOK_LINES;

  if (!findInside(job, place, entry, range, error))
    return false;

  found.isText = kindOf(range) == 'T';
  found.name = leafOf(entry.path);
  found.size = range.length;

  if (!file.open(range.path, O_RDONLY) || !file.seek(range.start)) {

    error = "The SD card cannot be read.";
    return false;
  }

  found.hasMore = found.isText ? readText(file, range.length, first, lines) : readDump(file, range, first, lines);

  return true;
}
