#pragma once
#include "config.h"

/*
 * Inside the server every text for people is Latin-1, one byte for each character. Keys and addresses stay as the
 * website sent them, because they have to go back unchanged.
 */

/* UTF-8 to Latin-1. Typographic signs become plain ones, and accents Latin-1 does not have are dropped. */
String simplify(const String &text, bool keepsLines = false);

/* The IBM PC character set of the board */
char   toOem(char letter);
char   fromOem(char letter);

String shorten(const String &text, unsigned length);
String upper(String text);
String clean(String text);                          /* No tabs or line ends, so it is safe as a field */
String htmlToPlain(const String &html);             /* UTF-8 markup to Latin-1 text with paragraphs */
String oneLine(const String &html);
String encodeHtml(const String &text);
String escapeUrl(const String &text);
String unescapeUrl(const String &text, bool isForm);
String sizeText(uint32_t bytes);                    /* Empty for zero */
String extensionOf(const String &name);             /* With the dot, in lower case */
String leafOf(const String &path);
int    findYear(const String &text);

uint32_t checksum(const void *data, size_t length, uint32_t start = 0);   /* CRC-32 */
uint32_t otherHash(const String &text);

/* Breaks text into lines for displays of a fixed width */
void wrapText(const String &text, unsigned width, const std::function<void(const String &)> &line);

/* The part with a number, counted from zero, of a line of fields */
String fieldAt(const String &line, int index, char separator = '\t');

/* A sorted set of hashes, small enough for the names of thousands of files */
class HashSet {
public:
  void reserve(size_t count) { _items.reserve(count); }
  bool add(uint32_t hash);                          /* False when it was there already */
  bool has(uint32_t hash) const;
private:
  std::vector<uint32_t> _items;
};

/*
 * Maps the paths of an archive to names DOS accepts. Every path is claimed first, so that good names stay what they are,
 * and those that had to be changed never collide with them.
 */
class DosNames {
public:
  static bool isValid(const String &name);
  void   reserve(size_t count) { _taken.reserve(count); }
  void   claim(const String &path);
  String map(const String &path);                   /* Forward slashes in, backslashes out */
private:
  String unique(const String &parent, const String &name);
  HashSet _taken, _claimed;
  std::vector<std::pair<uint32_t, String>> _folders;
};

/* A single name on its own */
String dosName(const String &name);
