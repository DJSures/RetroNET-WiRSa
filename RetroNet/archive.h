#pragma once
#include "disk.h"

/*
 * A prepared folder on the card. Whatever is in an archive is unpacked once, checked, and put into one large file, because
 * thousands of small ones would be slow on a card.
 *
 *   FILES.BIN     the unpacked files, one after the other
 *   FILES.TXT     a line for each: number, size, kind, offset, name for DOS, name in the archive
 *   FILES.IDX     where each line begins, four bytes each
 *   FOLDERS.TXT   the folders in the archive, whose numbers are those of the lines
 */
struct Entry {

  int      number = 0;
  uint32_t size = 0, offset = 0;
  char     kind = 'B';                              /* A archive, T text, B anything else */
  String   dos, path;
};

/* A part of a file on the card */
struct Range {

  String   path;
  uint32_t start = 0, length = 0;
};

/* A for a ZIP file, T for text, or B */
char kindOf(const uint8_t *data, int length);
char kindOf(const Range &range);

/*
 * Unpacks a ZIP file. False when it is none, or packed in a way this server does not know: then it stays as it is.
 * Damaged files in it are left out and counted.
 */
bool unpackArchive(const Range &from, const String &folder, int &files, int &damaged, const std::function<void(int percent)> &progress, String &error);

/* Inflates into a callback. Used by the archives and by the pictures. */
class Inflater {
public:
  ~Inflater();
  bool begin(bool hasHeader);                       /* With the two bytes zlib puts in front, or without */
  void setSource(const std::function<int(uint8_t *data, int length)> &source) { _source = source; }
  int  read(const uint8_t **data);                  /* The next piece, 0 at the end, -1 when it is damaged */
private:
  std::function<int(uint8_t *, int)> _source;
  void    *_state = NULL;
  uint8_t *_window = NULL;
  uint8_t  _input[1024];
  int      _have = 0, _at = 0, _place = 0, _flags = 0;
  bool     _isEnd = false, _isDone = false;
};
