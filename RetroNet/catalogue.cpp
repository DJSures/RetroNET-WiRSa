#include "catalogue.h"
#include "json.h"
#include "settings.h"
#include "text.h"
#include "web.h"
#include <fcntl.h>
#include <unistd.h>

const SourceInfo SOURCES[5] = {
  { "archive",   "Internet Archive",       "Programs, shareware discs and magazines" },
  { "textfiles", "CD.TEXTFILES.COM",       "Hundreds of shareware CD-ROMs, file by file" },
  { "dosgames",  "DOS Games Archive",      "Shareware and freeware games for DOS" },
  { "simtel",    "SimTel",                 "The great collection of DOS and Windows shareware" },
  { "vogons",    "VOGONS Driver Library",  "Drivers for old cards and boards" }
};

const CategoryInfo CATEGORIES[9] = {
  { "games",     "Games",                 "Shareware, demos and free games",           true },
  { "apps",      "Applications",          "Word processors, databases, graphics",      true },
  { "win3",      "Windows 3.x Software",  "For the first Windows that everybody had",  false },
  { "utils",     "Utilities & System",    "Archivers, disk tools, memory managers",    true },
  { "drivers",   "Device Drivers",        "Sound, video, network and more",            true },
  { "dev",       "Programming",           "Compilers, libraries and source code",      true },
  { "os",        "Operating Systems",     "DOS versions, OS/2 and others",             false },
  { "cdroms",    "Shareware CD-ROMs",     "Whole discs to browse",                     false },
  { "magazines", "Magazines & Manuals",   "To read, with pictures of the pages",       false }
};

/* ---------------------------------------------------------------- titles that only we know by number */

/*
 * The website numbers its titles. Single files inside of discs have no number there, so they get one here, with bit 30
 * set, and a place in a file of fixed size. An old one gives way when its place is needed again.
 */
#define OWN_NUMBER  0x40000000UL
#define OWN_PLACES  16384
#define OWN_LENGTH  512

static const char OWN_FILE[] = ROOT "/FOUND.DAT";

static bool rememberItem(Item &item) {

  static const char separator[] = "\t";
  uint32_t id = OWN_NUMBER | (checksum(item.key.c_str(), item.key.length(), checksum(item.provider.c_str(), item.provider.length())) & 0x3FFFFFFF);
  char record[OWN_LENGTH] = {};
  String text = String(id) + separator + item.provider + separator + item.key + separator + clean(item.title) + separator + item.year + separator
    + clean(item.platform) + separator + item.size + separator + item.source + separator;

  if (text.length() + 5 > OWN_LENGTH)
    return false;

  text += clean(item.summary).substring(0, OWN_LENGTH - 5 - text.length());

  uint32_t sum = checksum(text.c_str(), text.length());

  memcpy(record, &sum, 4);
  memcpy(record + 4, text.c_str(), text.length());

  DiskFile file;
  uint32_t place = id % OWN_PLACES * OWN_LENGTH;
  char known[4];

  if (!file.open(OWN_FILE, O_RDWR | O_CREAT))
    return false;

  item.id = id;

  /* Most lists are looked at more than once */
  if (file.size() > place && file.seek(place) && file.read(known, 4) == 4 && memcmp(known, record, 4) == 0)
    return true;

  return file.seek(place) && file.write(record, OWN_LENGTH);
}

static bool recallItem(uint32_t id, Item &item) {

  DiskFile file;
  char record[OWN_LENGTH + 1] = {};
  uint32_t sum;

  if (!file.open(OWN_FILE, O_RDONLY) || !file.seek(id % OWN_PLACES * OWN_LENGTH) || file.read(record, OWN_LENGTH) != OWN_LENGTH)
    return false;

  String text = record + 4;

  memcpy(&sum, record, 4);

  if (checksum(text.c_str(), text.length()) != sum || strtoul(fieldAt(text, 0).c_str(), NULL, 10) != id)
    return false;

  item.id = id;
  item.provider = fieldAt(text, 1);
  item.key = fieldAt(text, 2);
  item.title = fieldAt(text, 3);
  item.year = fieldAt(text, 4).toInt();
  item.platform = fieldAt(text, 5);
  item.size = strtoul(fieldAt(text, 6).c_str(), NULL, 10);
  item.source = fieldAt(text, 7);
  item.summary = fieldAt(text, 8);

  return true;
}

/* ---------------------------------------------------------------- the website */

static String address(const char *call) {

  String site = g_settings.website;

  while (site.endsWith("/"))
    site.remove(site.length() - 1);

  return site + "/api/catalogue/" + call;
}

/* Reads a title, whose bracket has just been opened. Of several places, the first with a download counts. */
static bool readItem(JsonReader &json, Item &item) {

  int inside = json.depth;
  bool isChosen = false, isDownload = false;
  Item place;

  item = Item();

  while (true) {

    JsonReader::Kind kind = json.next();

    if (kind == JsonReader::END || kind == JsonReader::BROKEN)
      return false;

    if (json.depth < inside)
      return item.id != 0 || item.key.length() > 0;

    /* A place of the title begins or ends */
    if (kind == JsonReader::OPEN_OBJECT && json.depth == inside + 2) {

      place = Item();
      isDownload = false;
    }

    if (kind == JsonReader::CLOSE_OBJECT && json.depth == inside + 1 && isDownload && !isChosen) {

      isChosen = true;
      item.provider = place.provider;
      item.source = place.source;
      item.key = place.key;
      item.size = place.size;
    }

    if (!json.isValue(kind) || (kind == JsonReader::LITERAL && json.value == "null"))
      continue;

    const String &key = json.key();

    if (json.depth == inside) {

      if (key == "id")
        item.id = strtoul(json.value.c_str(), NULL, 10);
      else if (key == "title")
        item.title = clean(simplify(json.value));
      else if (key == "category")
        item.category = json.value;
      else if (key == "platform")
        item.platform = clean(simplify(json.value));
      else if (key == "year")
        item.year = json.value.toInt();
      else if (key == "description")
        item.summary = shorten(htmlToPlain(json.value), 2000);
    } else if (json.depth == inside + 1) {

      String &names = json.keyAt(inside) == "authors" ? item.maker : item.genre;

      if (names.length() < 100)
        names += (names.length() > 0 ? ", " : "") + clean(simplify(json.value));
    } else if (json.depth == inside + 2) {

      if (key == "providerId")
        place.provider = json.value;
      else if (key == "sourceName")
        place.source = clean(simplify(json.value));
      else if (key == "key")
        place.key = json.value;
      else if (key == "sizeBytes")
        place.size = strtoul(json.value.c_str(), NULL, 10);
      else if (key == "access")
        isDownload = json.value == "Download";
    }
  }
}

/* A shelf is an object with a list of titles in it */
static bool readShelf(const String &url, const std::function<void(bool, const String &)> &head, const std::function<void(const Item &)> &found) {

  WebReader reader;
  String error, notice;
  bool hasMore = false, hasHead = false;

  if (!reader.open(url, 0, false, error))
    return false;

  JsonReader json(reader);

  while (true) {

    JsonReader::Kind kind = json.next();

    if (kind == JsonReader::END || kind == JsonReader::BROKEN)
      return kind == JsonReader::END;

    if (json.isValue(kind) && json.depth == 1 && json.key() == "hasMore")
      hasMore = json.value == "true";

    if (kind == JsonReader::TEXT && json.depth == 1 && json.key() == "notice")
      notice = clean(simplify(json.value));

    if (kind == JsonReader::OPEN_ARRAY && json.depth == 2 && !hasHead) {

      hasHead = true;
      head(hasMore, notice);
    }

    if (kind == JsonReader::OPEN_OBJECT && json.depth == 3) {

      Item item;

      if (!readItem(json, item))
        return json.depth == 2;

      /* Without a download there is nothing to do with it here */
      if (item.key.length() > 0 && item.year <= LAST_YEAR && (item.id != 0 || rememberItem(item)))
        found(item);
    }
  }
}

bool listTitles(const Query &query, const std::function<void(bool, const String &)> &head, const std::function<void(const Item &)> &item) {

  if (query.isAnywhere)
    return readShelf(address("random?size=") + query.size, head, item);

  String url = address("search?downloadable=true");
  bool hasMore = false;

  auto add = [&url](const char *name, const String &value) {

    if (value.length() > 0)
      url += String("&") + name + "=" + escapeUrl(value);
  };

  url += "&page=" + String(query.page) + "&size=" + String(query.size);
  add("q", query.text);
  add("category", query.category);
  add("platform", query.platform);
  add("source", query.source);
  add("node", query.node);
  add("sort", query.sort);
  add("from", query.letter);

  /* Whoever looks for a driver by name must find it, even if nobody wrote down which system it is for */
  if (query.text.length() > 0)
    url += "&unstated=true";

  if (!readShelf(url, [&](bool more, const String &notice) {

    hasMore = more;
    head(more, notice);
  }, item))
    return false;

  /* After the last title come single files from inside old discs. If they cannot be had, the titles still count. */
  if (query.text.length() > 0 && query.source.length() == 0 && query.category.length() == 0 && !hasMore)
    readShelf(address("files?q=") + escapeUrl(query.text), [](bool, const String &) {}, item);

  return true;
}

bool listSections(const String &source, const String &parent, const std::function<void(const String &, const String &, const String &, bool)> &section) {

  WebReader reader;
  String error, id, name, text;
  bool hasChildren = false;
  String url = address("nodes?source=") + escapeUrl(source);

  if (parent.length() > 0)
    url += "&parent=" + escapeUrl(parent);

  if (!reader.open(url, 0, false, error))
    return false;

  JsonReader json(reader);

  while (true) {

    JsonReader::Kind kind = json.next();

    if (kind == JsonReader::END || kind == JsonReader::BROKEN)
      return kind == JsonReader::END;

    if (kind == JsonReader::OPEN_OBJECT) {

      id = name = text = "";
      hasChildren = false;
    } else if (kind == JsonReader::CLOSE_OBJECT) {

      section(id, name, text, hasChildren);
    } else if (json.isValue(kind)) {

      if (json.key() == "id")
        id = json.value;
      else if (json.key() == "name")
        name = clean(simplify(json.value));
      else if (json.key() == "description" && kind == JsonReader::TEXT)
        text = clean(simplify(json.value));
      else if (json.key() == "hasChildren")
        hasChildren = json.value == "true";
    }
  }
}

bool countTitles(uint32_t &titles, uint32_t &places) {

  static uint32_t keptTitles, keptPlaces, keptAt;

  if (keptTitles == 0 || millis() - keptAt > 3600000UL) {

    WebReader reader;
    String error;

    if (!reader.open(address("stats"), 0, false, error))
      return false;

    JsonReader json(reader);

    for (JsonReader::Kind kind = json.next(); kind != JsonReader::END && kind != JsonReader::BROKEN; kind = json.next()) {

      if (kind == JsonReader::NUMBER && json.key() == "titles")
        keptTitles = strtoul(json.value.c_str(), NULL, 10);
      else if (kind == JsonReader::NUMBER && json.key() == "places")
        keptPlaces = strtoul(json.value.c_str(), NULL, 10);
    }

    keptAt = millis();
  }

  titles = keptTitles;
  places = keptPlaces;

  return true;
}

static bool getItem(uint32_t id, Item &item, String &error) {

  if (id & OWN_NUMBER) {

    error = "That file is no longer known here. Search for it again.";
    return recallItem(id, item);
  }

  WebReader reader;

  if (!reader.open(address("") + id, 0, false, error)) {

    if (reader.status == 404)
      error = "That title is not in the catalogue.";

    return false;
  }

  JsonReader json(reader);

  error = "The website sent something else than a title.";

  return json.next() == JsonReader::OPEN_OBJECT && readItem(json, item) && item.key.length() > 0;
}

String nameOf(const Item &item) {

  static const char marker[] = "from the folder ";
  String ending = extensionOf(item.title);

  if (item.summary.length() == 0 || !(ending == ".zip" || ending == ".arj" || ending == ".lzh" || ending == ".exe" || ending == ".zoo" || ending == ".arc"))
    return item.title;

  String name = upper(item.title.substring(0, item.title.length() - 4)), summary = clean(item.summary);
  int at = summary.indexOf(marker);

  if (at < 0)
    return name + ": " + summary;

  summary = summary.substring(at + sizeof(marker) - 1);

  while (summary.endsWith("."))
    summary.remove(summary.length() - 1);

  return name + " in " + summary;
}

/* ---------------------------------------------------------------- details */

static String escapePath(const String &path) {

  String result = escapeUrl(path);

  result.replace("%2F", "/");

  return result;
}

/* The parts of the details, until all of them are known */
struct Details {

  Spool  pictures, software, manuals;
  int    pictureCount = 0, softwareCount = 0, manualCount = 0;
  String description, requirements, licence, node;
  bool   isLocked = false;
};

static void addSource(Spool &to, int &count, uint64_t size, const String &name, const String &url, bool isLocked) {

  /* What does not fit is shown all the same, so that nobody wonders where it is */
  bool isAllowed = !isLocked && size <= (uint64_t)g_settings.largest * 1048576;

  if (count++ >= 200)
    return;

  to.line(String("S\t") + (isAllowed ? "1" : "0") + "\t" + (uint32_t)min(size, (uint64_t)0xFFFFFFFFUL) + "\t" + clean(name) + "\t" + url);
}

/* https://archive.org/metadata/ names the files first, and only then what kind of item it is */
static bool describeArchive(const Item &item, Details &details, String &error) {

  WebReader reader;
  String root = "https://archive.org/download/" + escapeUrl(item.key) + "/";
  String name, format, source, type;
  uint64_t size = 0;
  bool isPrivate = false, isScanned = false;

  if (!reader.open("https://archive.org/metadata/" + escapeUrl(item.key), 0, true, error))
    return false;

  JsonReader json(reader, 12000);

  while (true) {

    JsonReader::Kind kind = json.next();

    if (kind == JsonReader::BROKEN) {

      error = "The Internet Archive sent an incomplete answer.";
      return false;
    }

    if (kind == JsonReader::END)
      break;

    const String &part = json.keyAt(1);

    if (part == "files" && kind == JsonReader::OPEN_OBJECT && json.depth == 3) {

      name = format = source = "";
      size = 0;
      isPrivate = false;
    } else if (part == "files" && json.isValue(kind) && json.depth == 3) {

      if (json.key() == "name")
        name = json.value;
      else if (json.key() == "format")
        format = json.value;
      else if (json.key() == "source")
        source = json.value;
      else if (json.key() == "size")
        size = strtoull(json.value.c_str(), NULL, 10);
      else if (json.key() == "private")
        isPrivate = json.value == "true";
    } else if (part == "files" && kind == JsonReader::CLOSE_OBJECT && json.depth == 2) {

      String ending = extensionOf(name);
      bool isText = name.endsWith("_djvu.txt");
      bool isPicture = ending == ".jpg" || ending == ".jpeg" || ending == ".png" || ending == ".gif";

      if (format == "Metadata" || name.startsWith("__ia_thumb") || ending == ".torrent" || ending == ".sqlite" || (source != "original" && !isText))
        continue;

      if (isPicture) {

        if (details.pictureCount < 12) {

          details.pictures.line("P\t" + root + escapePath(name));
          details.pictureCount++;
        }

        continue;
      }

      bool isManual = ending == ".pdf" || ending == ".txt" || ending == ".doc" || ending == ".rtf" || ending == ".htm" || ending == ".html";

      addSource(isManual ? details.manuals : details.software, isManual ? details.manualCount : details.softwareCount, size, simplify(name), root + escapePath(name), isPrivate);
    } else if (part == "metadata" && json.isValue(kind)) {

      /* Values may stand alone or in a list */
      const String &field = json.keyAt(2);

      if (field == "mediatype")
        type = json.value;
      else if (field == "collection")
        details.isLocked |= json.value == "stream_only";
      else if (field == "access-restricted-item")
        details.isLocked |= json.value == "true";
      else if (field == "description")
        details.description += (details.description.length() > 0 ? "\n" : "") + htmlToPlain(json.value);
      else if (field == "licenseurl")
        details.licence = json.value;
    }
  }

  /* Pages of a scanned book instead of whatever pictures lie beside it */
  isScanned = type == "texts";

  if (isScanned)
    details.pictureCount = -12;

  return true;
}

/* Walks through a page from mark to mark. Pages are too large for the memory, so it reads them from the card. */
class PageScanner {
public:
  bool open(const String &path) { return _file.open(path); }

  bool find(const char *mark) {

    size_t length = strlen(mark), have = 0;
    int value;

    while (have < length && (value = _file.read()) >= 0) {

      /* The marks begin with a sign that does not come again in them, or not where it matters */
      if (value == mark[have])
        have++;
      else
        have = value == mark[0] ? 1 : 0;
    }

    return have == length;
  }

  String until(const char *mark, unsigned limit) {

    String text;
    int value;

    while (text.length() < limit && (value = _file.read()) >= 0) {

      text += (char)value;

      if (text.endsWith(mark))
        return text.substring(0, text.length() - strlen(mark));
    }

    return text;
  }
private:
  LineFile _file;
};

static const char GAMES_SITE[] = "https://www.dosgamesarchive.com";

static bool describeGame(const Item &item, Details &details, String &error) {

  String path = String(ROOT "/TMP/") + String(esp_random(), HEX) + ".HTM";

  if (!fetchFile(String(GAMES_SITE) + "/download/" + escapeUrl(item.key), path, 400000, true, error))
    return false;

  PageScanner page;

  page.open(path);

  /* A link to the page of the file, its name, and its size a little later */
  while (page.find("<a href=\"/file/")) {

    String link = page.until("\"", 200), rest = page.until(">", 100);

    if (rest.indexOf("strong") < 0)
      continue;

    String name = page.until("<", 100), size = page.until("kB", 400);
    int digits = size.length();

    while (digits > 0 && (isdigit((uint8_t)size[digits - 1]) || strchr(" ,.", size[digits - 1])))
      digits--;

    size = size.substring(digits);
    size.replace(",", "");
    size.replace(".", "");
    size.trim();
    addSource(details.software, details.softwareCount, size.toInt() * 1024ULL, simplify(name), String(GAMES_SITE) + "/file/" + link, false);
  }

  page.open(path);

  while (details.pictureCount < 12 && page.find("<a href=\"https://image.dosgamesarchive.com/screenshots/")) {

    details.pictures.line("P\thttps://image.dosgamesarchive.com/screenshots/" + page.until("\"", 200));
    details.pictureCount++;
  }

  page.open(path);

  if (page.find("Game description</h2>")) {

    details.description = page.until("<h2", 8000);

    int extra = details.description.indexOf("<div id=\"extra\"");

    if (extra >= 0)
      details.description.remove(extra);

    details.description = htmlToPlain(details.description);
  }

  page.open(path);

  if (page.find("Instruction/comment</h2>"))
    details.description += "\n\n" + htmlToPlain(page.until("<h2", 4000));

  unlink(path.c_str());

  return true;
}

/* The other repositories have one file for each title, and its address follows from the key */
static bool describeFile(const Item &item, Details &details, String &error) {

  String url;

  error = "That title has an unusual name.";

  if (item.key.indexOf("..") >= 0 || item.key.indexOf('\\') >= 0)
    return false;

  if (item.provider == "textfiles") {

    if (item.key.startsWith("disc:")) {

      details.node = "textfiles:" + item.key.substring(5) + "/";
      return true;
    }

    url = "http://cd.textfiles.com/" + escapePath(item.key);
    details.node = "textfiles:" + item.key.substring(0, item.key.lastIndexOf('/') + 1);
  } else if (item.provider == "discmaster") {

    url = "https://discmaster.textfiles.com/file/" + escapePath(item.key);
  } else if (item.provider == "simtel") {

    url = "https://archive.org/download/simtelnet_bu_mirror_2013_04/simtelnet.bu.mirror.2013.04.zip/" + escapeUrl(item.key);
  } else if (item.provider == "vogons") {

    url = "https://archive.org/download/vogons-drivers-snapshot-20260526/vogonsdrivers_mirror_2026.tar/"
      + escapeUrl("vogonsdrivers_mirror_2026/files/" + leafOf(item.key));
  } else {

    error = "This server does not know the repository " + item.provider + ".";
    return false;
  }

  addSource(details.software, details.softwareCount, item.size, simplify(leafOf(item.key)), url, false);

  return true;
}

static String detailsPath(uint32_t id) {

  return String(ROOT "/INFO/") + String(id, HEX) + ".TXT";
}

static void copyLines(Spool &from, DiskFile &to) {

  uint8_t buffer[256];
  int count;

  from.rewind();

  while ((count = from.read(buffer, sizeof(buffer))) > 0)
    to.write(buffer, count);
}

static bool makeDetails(uint32_t id, String &error) {

  Item item;

  if (!getItem(id, item, error))
    return false;

  Details *details = new Details();
  bool isGood = item.provider == "archive" ? describeArchive(item, *details, error)
    : item.provider == "dosgames" ? describeGame(item, *details, error)
    : describeFile(item, *details, error);

  if (isGood) {

    DiskFile file;
    String path = detailsPath(id), part = path + ".PRT";

    error = "The SD card cannot be written.";
    isGood = file.open(part, O_WRONLY | O_CREAT | O_TRUNC);

    auto write = [&](const String &line) {

      isGood = isGood && file.write(line.c_str(), line.length()) && file.write("\n", 1);
    };

    auto fact = [&](const char *name, const String &value) {

      if (value.length() > 0)
        write(String("F\t") + name + "\t" + shorten(clean(value), 160));
    };

    bool isScanned = details->pictureCount < 0;

    fact("Title", item.title);
    fact("Released", item.year > 0 ? String(item.year) : String());
    fact("Publisher", item.maker);
    fact("Platform", item.platform);
    fact("Genre", item.genre);
    fact("Licence", details->licence);
    fact("Source", item.source);
    fact("Pictures", String(abs(details->pictureCount)));
    fact("Browse", details->node);

    if (details->isLocked)
      fact("Requires", "The Internet Archive only lends this title, so it cannot be downloaded.");

    if (isScanned) {

      for (int i = 0; i < 12; i++)
        write("P\thttps://archive.org/download/" + escapeUrl(item.key) + "/page/n" + i + "_w800.jpg");
    } else {

      copyLines(details->pictures, file);
    }

    /* Nothing of an item that is only lent can be fetched, so its files are not offered */
    if (!details->isLocked) {

      copyLines(details->software, file);
      copyLines(details->manuals, file);
    }

    String text = details->description.length() > 0 ? details->description : item.summary.length() > 0 ? item.summary : String("No description is available.");
    int at = 0;

    while (at <= (int)text.length()) {

      int end = text.indexOf('\n', at);

      if (end < 0)
        end = text.length();

      write("D\t" + text.substring(at, end));
      at = end + 1;
    }

    file.close();
    unlink(path.c_str());
    isGood = isGood && rename(part.c_str(), path.c_str()) == 0;
  }

  delete details;

  return isGood;
}

bool openDetails(uint32_t id, LineFile &file, String &error) {

  static int added;
  String path = detailsPath(id);

  if (id == 0 || id > 0x7FFFFFFF) {

    error = "That title is not in the catalogue.";
    return false;
  }

  if (!fileExists(path)) {

    /* They are quickly made again, so all of them go when there are too many */
    if (added++ % 50 == 49 && countFiles(ROOT "/INFO") > 1000) {

      deleteTree(ROOT "/INFO");
      makeFolder(ROOT "/INFO");
    }

    if (!makeDetails(id, error))
      return false;
  }

  error = "The SD card cannot be read.";

  return file.open(path);
}

bool findPicture(uint32_t id, int number, String &address, int &count, String &error) {

  LineFile file;
  String line;

  address = "";
  count = 0;

  if (!openDetails(id, file, error))
    return false;

  while (file.next(line)) {

    if (line.startsWith("P\t") && count++ == number)
      address = line.substring(2);
  }

  error = "There is no such picture.";

  return address.length() > 0;
}

bool findSource(uint32_t id, int number, String &title, String &name, String &address, String &error) {

  LineFile file;
  String line;
  int count = 0;

  if (!openDetails(id, file, error))
    return false;

  while (file.next(line)) {

    if (line.startsWith("F\tTitle\t"))
      title = line.substring(8);

    if (!line.startsWith("S\t") || count++ != number)
      continue;

    if (fieldAt(line, 1) != "1") {

      error = "This file is larger than this server accepts, or it is not open to the public.";
      return false;
    }

    name = fieldAt(line, 3);
    address = fieldAt(line, 4);

    /* The games site has a page between the title and the file, whose address changes */
    if (address.startsWith(String(GAMES_SITE) + "/file/")) {

      String path = String(ROOT "/TMP/") + String(esp_random(), HEX) + ".HTM";
      PageScanner page;
      bool isFound;

      file.close();

      if (!fetchFile(address, path, 400000, true, error))
        return false;

      isFound = page.open(path) && page.find("id=\"button_download\"") && page.find("href=\"");
      address = isFound ? page.until("\"", 300) : String();
      address.replace("&amp;", "&");
      page.open(String());
      unlink(path.c_str());

      if (address.startsWith("/"))
        address = GAMES_SITE + address;
    }

    error = "The address of the file was not found.";

    return address.length() > 0;
  }

  error = "There is no such file.";

  return false;
}
