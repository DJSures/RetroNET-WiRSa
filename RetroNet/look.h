#pragma once
#include "jobs.h"

/*
 * Shows what is inside a download. A place is a chain of file numbers, one for each archive, and the number of a folder if
 * there is one: "5.3" is file 3 in the archive that is file 5, and "5.3/2" the second folder in it.
 */
#define LOOK_ROWS  198
#define LOOK_LINES 300

struct LookPage {

  String title, parent;
  bool   hasParent = false, hasMore = false;
  int    count = 0;
};

struct LookText {

  String   name;
  uint32_t size = 0;
  bool     isText = false, hasMore = false;
};

/* Rows are kind, place, size and name. The page is complete before the first row is asked for. */
bool lookInside(uint32_t job, const String &place, int page, LookPage &found, Spool &rows, String &error);

/* Lines are in the character set of DOS */
bool readInside(uint32_t job, const String &place, int page, LookText &found, Spool &lines, String &error);

/* Finds a file wherever it is */
bool findInside(uint32_t job, const String &place, Entry &entry, Range &range, String &error);
