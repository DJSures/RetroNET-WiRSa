#pragma once
#include "config.h"

/* Where bytes come from: a web server, a file */
class ByteSource {
public:
  virtual ~ByteSource() {}
  virtual int read() = 0;                           /* -1 at the end */
};

/*
 * Reads JSON as it arrives, one value at a time, so an answer of a megabyte needs no more memory than its longest text.
 * depth counts the open brackets around a value, and keyAt(n) is the name under which bracket n + 1, or the value, stands.
 */
class JsonReader {
public:
  enum Kind { END, BROKEN, OPEN_OBJECT, CLOSE_OBJECT, OPEN_ARRAY, CLOSE_ARRAY, TEXT, NUMBER, LITERAL };

  JsonReader(ByteSource &source, unsigned limit = 6000) : _source(source), _limit(limit) {}

  Kind next();
  int  depth = 0;
  String value;                                     /* UTF-8. Texts over the limit are cut off. */

  const String &key() const { return keyAt(depth); }
  const String &keyAt(int level) const { return _keys[level < DEEPEST ? level : DEEPEST - 1]; }
  bool isValue(Kind kind) const { return kind >= TEXT; }
private:
  static const int DEEPEST = 10;
  int  peek();
  int  take();
  int  skipSpace();
  bool readText(String &to);
  ByteSource &_source;
  unsigned _limit;
  int      _held = -2;
  String   _keys[DEEPEST];
  char     _open[DEEPEST] = {};
};
