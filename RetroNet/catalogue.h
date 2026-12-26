#pragma once
#include "disk.h"

/*
 * The titles. The website keeps the lists, so this server only asks for one page at a time. Details come from the
 * repository that has the title, and stay on the card.
 */
struct Item {

  uint32_t id = 0;
  String   title, category, platform, maker, genre, summary;    /* Latin-1 */
  String   provider, source;
  String   key;                                                 /* As the repository wants it, in UTF-8 */
  int      year = 0;
  uint32_t size = 0;
};

struct SourceInfo {

  const char *id, *name, *text;
};

struct CategoryInfo {

  const char *id, *name, *text;
  bool        isMixed;                                          /* Programs for several systems */
};

extern const SourceInfo   SOURCES[5];
extern const CategoryInfo CATEGORIES[9];

/* What a caller wants to see */
struct Query {

  String text, category, platform, source, node, sort, letter;
  int    page = 1, size = 25;
  bool   isAnywhere = false;                                    /* Random titles from everywhere */
};

/* Asks the website. head is called once before the first item. False when it does not answer. */
bool listTitles(const Query &query, const std::function<void(bool hasMore, const String &notice)> &head,
  const std::function<void(const Item &)> &item);

bool listSections(const String &source, const String &parent,
  const std::function<void(const String &id, const String &name, const String &text, bool hasChildren)> &section);

bool countTitles(uint32_t &titles, uint32_t &places);

/* Names such as SONL.ZIP say little without the description */
String nameOf(const Item &item);

/*
 * The details of a title, as lines of a file. The first field says what a line is:
 *   F name value              a fact
 *   P address                 a picture
 *   S allowed size name address   a file that can be downloaded
 *   D text                    a line of the description
 */
bool openDetails(uint32_t id, LineFile &file, String &error);
bool findPicture(uint32_t id, int number, String &address, int &count, String &error);
bool findSource(uint32_t id, int number, String &title, String &name, String &address, String &error);
