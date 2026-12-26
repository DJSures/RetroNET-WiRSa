#include "text.h"
#include <esp_rom_crc.h>
#include <algorithm>

/* ---------------------------------------------------------------- character sets */

/* Latin Extended-A, U+0100 to U+017F, without the accents */
static const char LATIN_EXTENDED[] =
  "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";

static_assert(sizeof(LATIN_EXTENDED) == 129, "One letter for each code");

/* Latin-1 from 0xA0 on as code page 437. What it lacks becomes the nearest letter. */
static const uint8_t OEM[96] = {
  0xFF, 0xAD, 0x9B, 0x9C, '?',  0x9D, '|',  '?',  '?',  'c',  0xA6, 0xAE, 0xAA, '-',  'r',  '-',
  0xF8, 0xF1, 0xFD, '3',  '\'', 0xE6, '?',  0xFA, ',',  '1',  0xA7, 0xAF, 0xAC, 0xAB, '?',  0xA8,
  'A',  'A',  'A',  'A',  0x8E, 0x8F, 0x92, 0x80, 'E',  0x90, 'E',  'E',  'I',  'I',  'I',  'I',
  'D',  0xA5, 'O',  'O',  'O',  'O',  0x99, 'x',  'O',  'U',  'U',  'U',  0x9A, 'Y',  '?',  0xE1,
  0x85, 0xA0, 0x83, 'a',  0x84, 0x86, 0x91, 0x87, 0x8A, 0x82, 0x88, 0x89, 0x8D, 0xA1, 0x8C, 0x8B,
  'd',  0xA4, 0x95, 0xA2, 0x93, 'o',  0x94, 0xF6, 'o',  0x97, 0xA3, 0x96, 0x81, 'y',  '?',  0x98
};

char toOem(char letter) {

  uint8_t value = letter;

  if (value < 0x80)
    return letter;

  return value < 0xA0 ? '?' : (char)OEM[value - 0xA0];
}

char fromOem(char letter) {

  uint8_t value = letter;

  if (value < 0x80)
    return letter;

  for (int i = 0; i < 96; i++) {

    if (OEM[i] == value)
      return (char)(0xA0 + i);
  }

  return '_';
}

static void appendCode(String &result, uint32_t code, bool keepsLines) {

  if (code == '\n' || code == '\t') {

    result += keepsLines ? (char)code : ' ';
    return;
  }

  /* Control characters would break protocols made of lines */
  if (code < 0x20 || (code >= 0x7F && code < 0xA0))
    return;

  if (code == 0xA0)
    result += ' ';
  else if (code < 0x100)
    result += (char)code;
  else if (code < 0x180)
    result += LATIN_EXTENDED[code - 0x100];
  else if (code >= 0x300 && code < 0x370)
    return;                       /* An accent that stands alone */
  else if (code == 0x2018 || code == 0x2019)
    result += '\'';
  else if (code == 0x201C || code == 0x201D)
    result += '"';
  else if (code >= 0x2010 && code <= 0x2015)
    result += '-';
  else if (code == 0x2022)
    result += '*';
  else if (code == 0x2026)
    result += "...";
  else if (code == 0x2122)
    result += "(TM)";
  else if (code != 0x200B && code != 0xFEFF)
    result += '?';
}

String simplify(const String &text, bool keepsLines) {

  String result;
  const uint8_t *from = (const uint8_t *)text.c_str(), *end = from + text.length();

  result.reserve(text.length());

  while (from < end) {

    uint32_t code = *from++;
    int more = code >= 0xF0 ? 3 : code >= 0xE0 ? 2 : code >= 0xC0 ? 1 : 0;

    if (more > 0) {

      const uint8_t *next = from;
      uint32_t value = code & (0x3F >> more);

      while (more > 0 && next < end && (*next & 0xC0) == 0x80) {

        value = value << 6 | (*next++ & 0x3F);
        more--;
      }

      /* Text that is not UTF-8 is taken as Latin-1 already */
      if (more == 0) {

        code = value;
        from = next;
      }
    }

    appendCode(result, code, keepsLines);
  }

  return result;
}

/* ---------------------------------------------------------------- small helpers */

String shorten(const String &text, unsigned length) {

  if (text.length() <= length)
    return text;

  int cut = text.lastIndexOf(' ', length - 3);

  return text.substring(0, cut > (int)length / 2 ? cut : length - 3) + "...";
}

String upper(String text) {

  text.toUpperCase();

  return text;
}

String clean(String text) {

  text.replace('\t', ' ');
  text.replace('\n', ' ');
  text.replace('\r', ' ');
  text.trim();

  return text;
}

String encodeHtml(const String &text) {

  String result;

  result.reserve(text.length() + 16);

  for (unsigned i = 0; i < text.length(); i++) {

    switch (text[i]) {

      case '&': result += "&amp;"; break;
      case '<': result += "&lt;"; break;
      case '>': result += "&gt;"; break;
      case '"': result += "&quot;"; break;
      default:  result += text[i]; break;
    }
  }

  return result;
}

String escapeUrl(const String &text) {

  static const char digits[] = "0123456789ABCDEF";
  String result;

  result.reserve(text.length() + 16);

  for (unsigned i = 0; i < text.length(); i++) {

    uint8_t c = text[i];

    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {

      result += (char)c;
    } else {

      result += '%';
      result += digits[c >> 4];
      result += digits[c & 15];
    }
  }

  return result;
}

String unescapeUrl(const String &text, bool isForm) {

  String result;

  result.reserve(text.length());

  for (unsigned i = 0; i < text.length(); i++) {

    char c = text[i];

    if (c == '+' && isForm) {

      result += ' ';
    } else if (c == '%' && i + 2 < text.length() && isxdigit((uint8_t)text[i + 1]) && isxdigit((uint8_t)text[i + 2])) {

      char value = (char)strtoul(text.substring(i + 1, i + 3).c_str(), NULL, 16);

      if (value)
        result += value;

      i += 2;
    } else {

      result += c;
    }
  }

  return result;
}

String sizeText(uint32_t bytes) {

  if (bytes == 0)
    return "";

  if (bytes < 1024)
    return String(bytes) + " bytes";

  if (bytes < 1048576)
    return String((bytes + 512) / 1024) + " KB";

  return String(bytes / 1048576.0, 1) + " MB";
}

String extensionOf(const String &name) {

  int dot = name.lastIndexOf('.');
  String result = dot > name.lastIndexOf('/') ? name.substring(dot) : String();

  result.toLowerCase();

  return result;
}

String leafOf(const String &path) {

  int slash = max(path.lastIndexOf('/'), path.lastIndexOf('\\'));

  return path.substring(slash + 1);
}

int findYear(const String &text) {

  int digits = 0;

  for (unsigned i = 0; i <= text.length(); i++) {

    if (i < text.length() && isdigit((uint8_t)text[i])) {

      digits++;
      continue;
    }

    if (digits == 4) {

      int year = text.substring(i - 4, i).toInt();

      if (year >= 1950 && year < 2030)
        return year;
    }

    digits = 0;
  }

  return 0;
}

uint32_t checksum(const void *data, size_t length, uint32_t start) {

  return esp_rom_crc32_le(start, (const uint8_t *)data, length);
}

uint32_t otherHash(const String &text) {

  uint32_t hash = 2166136261u;

  for (unsigned i = 0; i < text.length(); i++)
    hash = (hash ^ (uint8_t)text[i]) * 16777619u;

  return hash;
}

void wrapText(const String &text, unsigned width, const std::function<void(const String &)> &line) {

  String current;
  unsigned at = 0;

  while (at <= text.length()) {

    int found = text.indexOf('\n', at);
    unsigned end = found < 0 ? text.length() : found;

    current = "";

    while (at < end) {

      if (text[at] == ' ') {

        at++;
        continue;
      }

      unsigned stop = at;

      while (stop < end && text[stop] != ' ')
        stop++;

      if (current.length() > 0 && current.length() + 1 + (stop - at) > width) {

        line(current);
        current = "";
      }

      if (current.length() > 0)
        current += ' ';

      current += text.substring(at, stop);
      at = stop;

      /* A word longer than the display has to be broken */
      while (current.length() > width) {

        line(current.substring(0, width));
        current = current.substring(width);
      }
    }

    line(current);
    at = end + 1;
  }
}

String fieldAt(const String &line, int index, char separator) {

  int start = 0;

  while (index-- > 0) {

    int next = line.indexOf(separator, start);

    if (next < 0)
      return "";

    start = next + 1;
  }

  int end = line.indexOf(separator, start);

  return end < 0 ? line.substring(start) : line.substring(start, end);
}

/* ---------------------------------------------------------------- markup */

static uint32_t entity(const String &name) {

  static const struct { const char *name; uint32_t code; } known[] = {
    { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", ' ' }, { "copy", 0xA9 },
    { "reg", 0xAE }, { "ndash", '-' }, { "mdash", '-' }, { "hellip", 0x2026 }, { "rsquo", '\'' }, { "lsquo", '\'' },
    { "rdquo", '"' }, { "ldquo", '"' }, { "trade", 0x2122 }, { "eacute", 0xE9 }, { "uuml", 0xFC }, { "ouml", 0xF6 }, { "auml", 0xE4 }
  };

  if (name.length() > 1 && name[0] == '#')
    return name[1] == 'x' || name[1] == 'X' ? strtoul(name.c_str() + 2, NULL, 16) : strtoul(name.c_str() + 1, NULL, 10);

  for (auto &one : known) {

    if (name == one.name)
      return one.code;
  }

  return 0;
}

/* Tags that end a line */
static bool isBlock(const String &tag) {

  static const char *const names[] = { "p", "div", "br", "li", "tr", "h1", "h2", "h3", "h4", "h5", "h6", "ul", "ol", "table", "dt", "dd", "blockquote" };

  for (const char *name : names) {

    if (tag == name)
      return true;
  }

  return false;
}

String htmlToPlain(const String &html) {

  String text;

  text.reserve(html.length());

  for (unsigned i = 0; i < html.length(); i++) {

    char c = html[i];

    if (c == '<') {

      int end = html.indexOf('>', i);

      if (end < 0)
        break;

      unsigned from = i + 1;
      String tag;

      if (html[from] == '/')
        from++;

      while (from < (unsigned)end && isalnum((uint8_t)html[from]))
        tag += (char)tolower(html[from++]);

      i = end;

      /* What is between these is not for reading */
      if ((tag == "script" || tag == "style") && html[end - 1] != '/') {

        int close = html.indexOf("</" + tag, end);

        if (close > end)
          i = html.indexOf('>', close) < 0 ? html.length() : html.indexOf('>', close);
      } else if (isBlock(tag)) {

        text += '\n';
      }

      continue;
    }

    if (c == '&') {

      int end = html.indexOf(';', i);
      uint32_t code = end > 0 && end - (int)i < 10 ? entity(html.substring(i + 1, end)) : 0;

      if (code > 0) {

        appendCode(text, code, true);
        i = end;
        continue;
      }
    }

    text += c;
  }

  text = simplify(text, true);

  /* Single spaces, no spaces at the ends of lines, and never more than one empty line */
  String result;
  int lines = 2;
  bool hasSpace = false;

  result.reserve(text.length());

  for (unsigned i = 0; i < text.length(); i++) {

    char c = text[i];

    if (c == '\n') {

      if (lines < 2)
        result += '\n';

      lines++;
      hasSpace = false;
    } else if (c == ' ' || c == '\t') {

      hasSpace = true;
    } else {

      if (hasSpace && lines == 0)
        result += ' ';

      result += c;
      lines = 0;
      hasSpace = false;
    }
  }

  result.trim();

  return result;
}

String oneLine(const String &html) {

  return clean(htmlToPlain(html));
}

/* ---------------------------------------------------------------- names for DOS */

bool HashSet::add(uint32_t hash) {

  auto place = std::lower_bound(_items.begin(), _items.end(), hash);

  if (place != _items.end() && *place == hash)
    return false;

  _items.insert(place, hash);

  return true;
}

bool HashSet::has(uint32_t hash) const {

  return std::binary_search(_items.begin(), _items.end(), hash);
}

static uint32_t hashOf(const String &text) {

  return checksum(text.c_str(), text.length());
}

static bool isAllowed(char c) {

  return isalnum((uint8_t)c) ? (uint8_t)c < 0x80 : c != 0 && strchr("_^$~!#%&-{}()@'`", c) != NULL;
}

static bool isDevice(const String &name) {

  static const char *const names[] = { "CON", "PRN", "AUX", "NUL", "CLOCK$" };
  String text = upper(name);

  for (const char *one : names) {

    if (text == one)
      return true;
  }

  return text.length() == 4 && (text.startsWith("COM") || text.startsWith("LPT")) && text[3] >= '1' && text[3] <= '9';
}

bool DosNames::isValid(const String &name) {

  int dot = name.indexOf('.');
  int stem = dot < 0 ? name.length() : dot;

  if (stem < 1 || stem > 8)
    return false;

  if (dot >= 0 && (name.length() - dot < 2 || name.length() - dot > 4))
    return false;

  for (int i = 0; i < (int)name.length(); i++) {

    if (i != dot && !isAllowed(name[i]))
      return false;
  }

  return !isDevice(name.substring(0, stem));
}

/* Good names are claimed under the folder they had. Folders with good names keep them, so that is where they end up. */
void DosNames::claim(const String &path) {

  int at = 0;

  while (true) {

    int slash = path.indexOf('/', at);
    String full = slash < 0 ? path : path.substring(0, slash);

    if (isValid(full.substring(at)) && _claimed.add(hashOf(full)))
      _taken.add(hashOf(upper(full)));

    if (slash < 0)
      return;

    at = slash + 1;
  }
}

static String cleaned(const String &text) {

  String result;

  for (unsigned i = 0; i < text.length(); i++) {

    char c = toupper(text[i]);

    if (isAllowed(c))
      result += c;
    else if (c != ' ' && c != '.')
      result += '_';
  }

  return result;
}

String DosNames::unique(const String &parent, const String &name) {

  int dot = name.lastIndexOf('.');
  String stem = cleaned(dot > 0 ? name.substring(0, dot) : name);
  String ending = dot > 0 ? cleaned(name.substring(dot + 1)).substring(0, 3) : String();
  String prefix = parent.length() > 0 ? parent + "/" : String();

  if (stem.length() == 0)
    stem = "FILE";

  if (ending.length() > 0)
    ending = "." + ending;

  /* A name that was only odd, and not too long, may do without a number */
  if (stem.length() <= 8 && !isDevice(stem) && _taken.add(hashOf(prefix + stem + ending)))
    return stem + ending;

  for (int n = 1; ; n++) {

    String tail = "~" + String(n);
    String candidate = stem.substring(0, 8 - tail.length()) + tail + ending;

    if (_taken.add(hashOf(prefix + candidate)))
      return candidate;
  }
}

String DosNames::map(const String &path) {

  String result, original;
  int at = 0;

  while (true) {

    int slash = path.indexOf('/', at);
    String name = slash < 0 ? path.substring(at) : path.substring(at, slash);
    String mapped;

    original = slash < 0 ? path : path.substring(0, slash);

    if (slash >= 0) {

      /* A folder has the same name for all its files */
      uint32_t hash = hashOf(original);

      for (auto &known : _folders) {

        if (known.first == hash)
          mapped = known.second;
      }

      if (mapped.length() == 0) {

        mapped = isValid(name) ? upper(name) : unique(result, name);
        _folders.push_back({ hash, mapped });
      }
    } else {

      /* "Readme" and "README" are the same file for DOS. The first one keeps the name. */
      mapped = isValid(name) && _claimed.has(hashOf(path)) && _taken.has(hashOf(upper(path))) && _claimed.add(hashOf("/" + upper(path)))
        ? upper(name)
        : unique(result, name);
    }

    result += (result.length() > 0 ? "/" : "") + mapped;

    if (slash < 0)
      break;

    at = slash + 1;
  }

  result.replace('/', '\\');

  return result;
}

String dosName(const String &name) {

  DosNames names;
  String leaf = leafOf(name);

  names.claim(leaf);

  return names.map(leaf);
}
