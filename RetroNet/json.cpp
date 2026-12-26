#include "json.h"

int JsonReader::peek() {

  if (_held == -2)
    _held = _source.read();

  return _held;
}

int JsonReader::take() {

  int value = peek();

  _held = -2;

  return value;
}

int JsonReader::skipSpace() {

  while (peek() == ' ' || peek() == '\n' || peek() == '\r' || peek() == '\t' || peek() == ',')
    take();

  return peek();
}

static void appendUtf8(String &to, uint32_t code) {

  if (code == 0)
    return;

  if (code < 0x80) {

    to += (char)code;
  } else if (code < 0x800) {

    to += (char)(0xC0 | code >> 6);
    to += (char)(0x80 | (code & 0x3F));
  } else if (code < 0x10000) {

    to += (char)(0xE0 | code >> 12);
    to += (char)(0x80 | (code >> 6 & 0x3F));
    to += (char)(0x80 | (code & 0x3F));
  } else {

    to += (char)(0xF0 | code >> 18);
    to += (char)(0x80 | (code >> 12 & 0x3F));
    to += (char)(0x80 | (code >> 6 & 0x3F));
    to += (char)(0x80 | (code & 0x3F));
  }
}

bool JsonReader::readText(String &to) {

  uint32_t high = 0;

  to = "";
  take();

  while (true) {

    int c = take();

    if (c < 0)
      return false;

    if (c == '"')
      return true;

    uint32_t code = c;
    bool isCode = false;

    if (c == '\\') {

      c = take();

      switch (c) {

        case 'n': code = '\n'; break;
        case 't': code = '\t'; break;
        case 'r': code = '\r'; break;
        case 'b':
        case 'f': code = ' '; break;

        case 'u':
          code = 0;
          isCode = true;

          for (int i = 0; i < 4; i++) {

            char digit[2] = { (char)take(), 0 };

            code = code << 4 | strtoul(digit, NULL, 16);
          }

          break;

        default: code = c; break;
      }
    }

    /* Signs outside the first 65,536 come in two halves */
    if (isCode && code >= 0xD800 && code < 0xDC00) {

      high = code;
      continue;
    }

    if (isCode && code >= 0xDC00 && code < 0xE000)
      code = high ? 0x10000 + ((high - 0xD800) << 10) + (code - 0xDC00) : 0;

    high = 0;

    if (to.length() + 4 > _limit)
      continue;

    if (isCode)
      appendUtf8(to, code);
    else
      to += (char)code;
  }
}

JsonReader::Kind JsonReader::next() {

  int c = skipSpace();

  if (c < 0)
    return depth == 0 ? END : BROKEN;

  int level = depth < DEEPEST ? depth : DEEPEST - 1;

  if (c == '}' || c == ']') {

    take();
    depth--;

    return depth < 0 ? BROKEN : c == '}' ? CLOSE_OBJECT : CLOSE_ARRAY;
  }

  /* Inside an object the name comes first */
  if (depth > 0 && _open[level] == '{') {

    if (c != '"' || !readText(_keys[level]) || skipSpace() != ':')
      return BROKEN;

    take();
    c = skipSpace();
  }

  if (c == '{' || c == '[') {

    take();
    depth++;

    if (depth < DEEPEST) {

      _open[depth] = (char)c;
      _keys[depth] = "";
    }

    return c == '{' ? OPEN_OBJECT : OPEN_ARRAY;
  }

  if (c == '"')
    return readText(value) ? TEXT : BROKEN;

  value = "";

  while ((c = peek()) >= 0 && (isalnum(c) || c == '-' || c == '+' || c == '.')) {

    if (value.length() < 40)
      value += (char)c;

    take();
  }

  if (value.length() == 0)
    return BROKEN;

  return isalpha((uint8_t)value[0]) ? LITERAL : NUMBER;
}
