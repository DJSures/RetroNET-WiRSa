#include "picture.h"
#include "archive.h"
#include "text.h"
#include "web.h"
#include <fcntl.h>
#include <rom/tjpgd.h>
#include <unistd.h>

#define PICTURE_LIMIT 6000000UL
#define WIDEST        4096

/* ---------------------------------------------------------------- colours */

static const uint8_t VGA[16][3] = {
  { 0, 0, 0 }, { 128, 0, 0 }, { 0, 128, 0 }, { 128, 128, 0 }, { 0, 0, 128 }, { 128, 0, 128 }, { 0, 128, 128 }, { 192, 192, 192 },
  { 128, 128, 128 }, { 255, 0, 0 }, { 0, 255, 0 }, { 255, 255, 0 }, { 0, 0, 255 }, { 255, 0, 255 }, { 0, 255, 255 }, { 255, 255, 255 }
};

/* 256 colours: a cube of 6 x 6 x 6, then 20 more shades of grey. Windows keeps the other 20 for itself. */
static void colourOf(int colours, int index, uint8_t *rgb) {

  if (colours == 2) {

    rgb[0] = rgb[1] = rgb[2] = index ? 255 : 0;
  } else if (colours == 16) {

    memcpy(rgb, VGA[index & 15], 3);
  } else if (index < 216) {

    rgb[0] = index / 36 * 51;
    rgb[1] = index / 6 % 6 * 51;
    rgb[2] = index % 6 * 51;
  } else {

    rgb[0] = rgb[1] = rgb[2] = index < 236 ? 12 + (index - 216) * 12 : 0;
  }
}

/* Dots of two colours beside each other look like one in between. The pattern has no direction. */
static const int8_t PATTERN[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

static uint8_t nearest(int r, int g, int b, int x, int y, int colours) {

  int shift = PATTERN[y & 3][x & 3] * 2 - 15;       /* -15 to 15 */

  if (colours == 2)
    return (r * 30 + g * 59 + b * 11) / 100 + shift * 8 > 127;

  if (colours == 16) {

    int best = 0, least = INT_MAX;

    r += shift * 4;
    g += shift * 4;
    b += shift * 4;

    for (int i = 0; i < 16; i++) {

      int dr = r - VGA[i][0], dg = g - VGA[i][1], db = b - VGA[i][2];
      int distance = dr * dr * 3 + dg * dg * 6 + db * db;

      if (distance < least) {

        least = distance;
        best = i;
      }
    }

    return best;
  }

  /* Greys have more shades than the cube */
  if (abs(r - g) < 6 && abs(g - b) < 6 && abs(r - b) < 6 && g > 6 && g < 246) {

    int grey = (r + g + b) / 3 + shift * 6 / 15;

    return 216 + constrain((grey - 12 + 6) / 12, 0, 19);
  }

  auto level = [shift](int value) { return constrain((value + shift * 25 / 15 + 25) / 51, 0, 5); };

  return level(r) * 36 + level(g) * 6 + level(b);
}

/* ---------------------------------------------------------------- making it smaller */

/* Takes the rows of a picture from top to bottom, and writes the smaller one */
class Reducer {
public:
  ~Reducer() {

    free(_sums);
    free(_row);
  }

  bool begin(const String &path, int fromWidth, int fromHeight, Picture &picture, int width, int height) {

    if (fromWidth < 1 || fromHeight < 1 || fromWidth > WIDEST || fromHeight > 20000)
      return false;

    /* Never larger than it is, and always in proportion */
    if (fromWidth <= width && fromHeight <= height) {

      width = fromWidth;
      height = fromHeight;
    } else if ((int64_t)fromWidth * height > (int64_t)fromHeight * width) {

      height = max(1, (int)((int64_t)fromHeight * width / fromWidth));
    } else {

      width = max(1, (int)((int64_t)fromWidth * height / fromHeight));
    }

    _fromWidth = fromWidth;
    _fromHeight = fromHeight;
    _width = picture.width = width;
    _height = picture.height = height;
    _colours = picture.colours;
    _sums = (uint32_t *)calloc(width * 4, sizeof(uint32_t));
    _row = (uint8_t *)malloc(width);

    return _sums != NULL && _row != NULL && _file.open(path, O_WRONLY | O_CREAT | O_TRUNC);
  }

  /* The next row, three bytes for each point */
  bool row(const uint8_t *rgb) {

    int target = (int64_t)_y * _height / _fromHeight, error = 0;
    uint32_t *sum = _sums;

    if (target != _target && !flush())
      return false;

    _target = target;

    for (int x = 0; x < _fromWidth; x++) {

      sum[0] += *rgb++;
      sum[1] += *rgb++;
      sum[2] += *rgb++;
      sum[3]++;
      error += _width;

      if (error >= _fromWidth) {

        error -= _fromWidth;
        sum += 4;
      }
    }

    _y++;

    return true;
  }

  /* Whatever is missing at the end stays white */
  bool end() {

    while (_y < _fromHeight && _written < _height) {

      if (!flush())
        return false;

      memset(_sums, 0, _width * 16);
    }

    if (_written < _height)
      flush();

    _file.close();

    return _written >= _height;
  }
  int height() const { return _y; }
private:
  bool flush() {

    for (int x = 0; x < _width; x++) {

      uint32_t *sum = _sums + x * 4, count = sum[3];

      _row[x] = count ? nearest(sum[0] / count, sum[1] / count, sum[2] / count, x, _written, _colours) : nearest(255, 255, 255, x, _written, _colours);
    }

    memset(_sums, 0, _width * 16);
    _written++;

    return _file.write(_row, _width);
  }

  DiskFile  _file;
  uint32_t *_sums = NULL;
  uint8_t  *_row = NULL;
  int       _fromWidth = 0, _fromHeight = 0, _width = 0, _height = 0, _colours = 256;
  int       _y = 0, _target = 0, _written = 0;
};

/* ---------------------------------------------------------------- JPEG, with the decoder in the ROM of the chip */

struct JpegWork {

  DiskFile *file;
  Reducer  *reducer;
  uint16_t *band;                 /* Rows that are not complete yet, five or six bits for each colour */
  uint8_t  *row;
  int       width, top;
  int       rows;
};

static UINT jpegInput(JDEC *decoder, BYTE *data, UINT length) {

  JpegWork *work = (JpegWork *)decoder->device;
  uint8_t waste[64];

  if (data != NULL)
    return max(work->file->read(data, length), 0);

  for (UINT left = length; left > 0;) {

    int got = work->file->read(waste, min(left, (UINT)sizeof(waste)));

    if (got <= 0)
      return 0;

    left -= got;
  }

  return length;
}

static bool flushBand(JpegWork *work) {

  for (int y = 0; y < work->rows; y++) {

    for (int x = 0; x < work->width; x++) {

      uint16_t value = work->band[y * work->width + x];

      work->row[x * 3] = (value >> 11) * 255 / 31;
      work->row[x * 3 + 1] = (value >> 5 & 63) * 255 / 63;
      work->row[x * 3 + 2] = (value & 31) * 255 / 31;
    }

    if (!work->reducer->row(work->row))
      return false;
  }

  work->rows = 0;

  return true;
}

static UINT jpegOutput(JDEC *decoder, void *bitmap, JRECT *area) {

  JpegWork *work = (JpegWork *)decoder->device;
  const uint8_t *from = (const uint8_t *)bitmap;

  if (area->top != work->top) {

    if (!flushBand(work))
      return 0;

    work->top = area->top;
  }

  for (int y = area->top; y <= area->bottom; y++) {

    for (int x = area->left; x <= area->right; x++, from += 3) {

      if (x < work->width && y - work->top < 16)
        work->band[(y - work->top) * work->width + x] = from[0] >> 3 << 11 | from[1] >> 2 << 5 | from[2] >> 3;
    }
  }

  work->rows = max(work->rows, min(area->bottom - work->top + 1, 16));

  return 1;
}

static bool readJpeg(DiskFile &file, const String &path, Picture &picture, int width, int height, String &error) {

  JDEC decoder;
  JpegWork work = {};
  Reducer reducer;
  uint8_t *pool = (uint8_t *)malloc(4096);
  int scale = 0;
  bool isGood = false;

  work.file = &file;
  work.reducer = &reducer;
  error = "This kind of JPEG picture cannot be shown.";

  if (pool != NULL && jd_prepare(&decoder, jpegInput, pool, 4096, &work) == JDR_OK) {

    /* The decoder can halve a picture up to three times by itself, which saves most of the work */
    while (scale < 3 && (decoder.width >> (scale + 1)) >= width && (decoder.height >> (scale + 1)) >= height)
      scale++;

    while (scale < 3 && (decoder.width >> scale) > 1024)
      scale++;

    work.width = decoder.width >> scale;
    work.band = (uint16_t *)takeLarge(work.width * 16 * 2);
    work.row = (uint8_t *)malloc(work.width * 3);

    if (work.band != NULL && work.row != NULL && reducer.begin(path, work.width, decoder.height >> scale, picture, width, height)) {

      /* The rest of a picture that ends early stays white, and what there is can be seen */
      jd_decomp(&decoder, jpegOutput, scale);
      isGood = flushBand(&work) && reducer.height() > 0 && reducer.end();
    }
  }

  freeLarge(work.band, work.width * 16 * 2 > 16896);
  free(work.row);
  free(pool);

  return isGood;
}

/* ---------------------------------------------------------------- PNG */

static uint32_t big32(const uint8_t *data) { return (uint32_t)data[0] << 24 | data[1] << 16 | data[2] << 8 | data[3]; }

static bool readPng(DiskFile &file, const String &path, Picture &picture, int width, int height, String &error) {

  uint8_t head[33], palette[256][4];
  uint32_t left = 0;
  bool isLast = false;

  error = "This kind of PNG picture cannot be shown.";
  memset(palette, 255, sizeof(palette));
  file.seek(0);

  if (file.read(head, 33) != 33)
    return false;

  int w = big32(head + 16), h = big32(head + 20), depth = head[24], type = head[25];
  int channels = type == 2 ? 3 : type == 4 ? 2 : type == 6 ? 4 : 1;
  int step = max(1, channels * depth / 8);
  int64_t length = ((int64_t)w * channels * depth + 7) / 8;

  /* Interlaced ones would have to be in memory as a whole */
  if (head[28] != 0 || w < 1 || w > WIDEST || length > 16384)
    return false;

  /* The data is in pieces. What stands before the first one may have the colours. */
  auto pull = [&](uint8_t *data, int size) {

    while (left == 0 && !isLast) {

      uint8_t mark[8];

      if (file.read(mark, 8) != 8)
        return 0;

      uint32_t part = big32(mark);

      if (memcmp(mark + 4, "IDAT", 4) == 0) {

        left = part;

        if (part == 0)
          file.read(mark, 4);

        continue;
      }

      if (memcmp(mark + 4, "IEND", 4) == 0) {

        isLast = true;
        break;
      }

      for (uint32_t i = 0; i < part; i++) {

        uint8_t value;

        if (file.read(&value, 1) != 1)
          return 0;

        if (memcmp(mark + 4, "PLTE", 4) == 0 && i < 768)
          palette[i / 3][i % 3] = value;
        else if (memcmp(mark + 4, "tRNS", 4) == 0 && type == 3 && i < 256)
          palette[i][3] = value;
      }

      file.read(mark, 4);
    }

    int got = isLast ? 0 : file.read(data, min(left, (uint32_t)size));

    if (got > 0) {

      left -= got;

      /* The checksum of the piece */
      if (left == 0) {

        uint8_t sum[4];

        file.read(sum, 4);
      }
    }

    return max(got, 0);
  };

  Inflater *inflater = new Inflater();
  Reducer reducer;
  uint8_t *now = (uint8_t *)calloc(length + 1, 1), *before = (uint8_t *)calloc(length + 1, 1), *rgb = (uint8_t *)malloc(w * 3);
  bool isGood = now != NULL && before != NULL && rgb != NULL && inflater->begin(true) && reducer.begin(path, w, h, picture, width, height);
  int filled = 0, y = 0, got = 0;
  const uint8_t *data;

  inflater->setSource(pull);

  /* Mixes with white, for points that are partly transparent */
  auto mix = [](int value, int alpha) { return 255 + (value - 255) * alpha / 255; };

  while (isGood && y < h && (got = inflater->read(&data)) > 0) {

    while (got > 0 && y < h && isGood) {

      int part = min(got, (int)length + 1 - filled);

      memcpy(now + filled, data, part);
      filled += part;
      data += part;
      got -= part;

      if (filled <= length)
        break;

      /* Every row says how it was predicted from its neighbours */
      uint8_t *row = now + 1, *up = before + 1;

      for (int i = 0; i < length; i++) {

        int a = i >= step ? row[i - step] : 0, b = up[i], c = i >= step ? up[i - step] : 0;

        switch (now[0]) {

          case 1: row[i] += a; break;
          case 2: row[i] += b; break;
          case 3: row[i] += (a + b) / 2; break;

          case 4: {
            int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);

            row[i] += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
            break;
          }
        }
      }

      for (int x = 0; x < w; x++) {

        uint8_t *to = rgb + x * 3;
        int r, g, b, alpha = 255;

        if (depth < 8) {

          int value = row[x * depth / 8] >> (8 - depth - x * depth % 8) & ((1 << depth) - 1);

          if (type == 3) {

            r = palette[value][0];
            g = palette[value][1];
            b = palette[value][2];
            alpha = palette[value][3];
          } else {

            r = g = b = value * 255 / ((1 << depth) - 1);
          }
        } else {

          const uint8_t *point = row + x * step;
          int wide = depth / 8;

          if (type == 3) {

            r = palette[point[0]][0];
            g = palette[point[0]][1];
            b = palette[point[0]][2];
            alpha = palette[point[0]][3];
          } else if (channels < 3) {

            r = g = b = point[0];
            alpha = channels == 2 ? point[wide] : 255;
          } else {

            r = point[0];
            g = point[wide];
            b = point[wide * 2];
            alpha = channels == 4 ? point[wide * 3] : 255;
          }
        }

        to[0] = mix(r, alpha);
        to[1] = mix(g, alpha);
        to[2] = mix(b, alpha);
      }

      isGood = reducer.row(rgb);
      std::swap(now, before);
      filled = 0;
      y++;
    }
  }

  isGood = isGood && y > 0 && reducer.end();
  delete inflater;
  free(now);
  free(before);
  free(rgb);

  return isGood;
}

/* ---------------------------------------------------------------- GIF */

static bool readGif(DiskFile &file, const String &path, Picture &picture, int width, int height, String &error) {

  uint8_t head[13], palette[256][3] = {}, buffer[256];
  int length = 0, at = 0;
  int clear = -1;                 /* The colour that lets the background through */

  error = "This kind of GIF picture cannot be shown.";
  file.seek(0);

  auto get = [&]() -> int {

    if (at == length) {

      length = file.read(buffer, sizeof(buffer));
      at = 0;

      if (length <= 0) {

        length = 0;
        return -1;
      }
    }

    return buffer[at++];
  };

  auto readPalette = [&](int count) {

    for (int i = 0; i < count * 3; i++)
      palette[i / 3][i % 3] = max(get(), 0);
  };

  for (int i = 0; i < 13; i++)
    head[i] = max(get(), 0);

  if (head[10] & 0x80)
    readPalette(2 << (head[10] & 7));

  /* Only the first picture of an animation is of interest */
  while (true) {

    int kind = get();

    if (kind == 0x21) {

      int label = get(), size;

      while ((size = get()) > 0) {

        for (int i = 0; i < size; i++) {

          int value = get();

          if (label == 0xF9 && i == 0 && !(value & 1))
            label = 0;

          if (label == 0xF9 && i == 3)
            clear = value;
        }
      }

      continue;
    }

    if (kind != 0x2C)
      return false;

    break;
  }

  uint8_t place[9];

  for (uint8_t &value : place)
    value = max(get(), 0);

  int w = place[4] | place[5] << 8, h = place[6] | place[7] << 8;

  if (place[8] & 0x80)
    readPalette(2 << (place[8] & 7));

  bool isMixed = place[8] & 0x40;
  int bits = get();

  if (w < 1 || h < 1 || w > WIDEST || bits < 2 || bits > 8)
    return false;

  if (clear >= 0 && clear < 256)
    memset(palette[clear], 255, 3);

  Reducer reducer;
  uint16_t *prefix = (uint16_t *)malloc(4096 * 2);
  uint8_t *suffix = (uint8_t *)malloc(4096), *stack = (uint8_t *)malloc(4097), *row = (uint8_t *)malloc(w * 3);
  bool isGood = prefix != NULL && suffix != NULL && stack != NULL && row != NULL;
  DiskFile mixed;
  String mixedPath = path + ".MIX";

  /* The rows of an interlaced picture come in another order, and go through a file */
  if (isGood)
    isGood = isMixed ? mixed.open(mixedPath, O_RDWR | O_CREAT | O_TRUNC) : reducer.begin(path, w, h, picture, width, height);

  int first = 1 << bits, size = bits + 1, next = first + 2, previous = -1, held = 0, have = 0, x = 0, y = 0, block = 0, last = 0;
  bool isOver = !isGood;

  auto point = [&](uint8_t value) {

    row[isMixed ? x : x * 3] = isMixed ? value : palette[value][0];

    if (!isMixed) {

      row[x * 3 + 1] = palette[value][1];
      row[x * 3 + 2] = palette[value][2];
    }

    if (++x < w)
      return;

    x = 0;
    isOver = !(isMixed ? mixed.write(row, w) : reducer.row(row));

    if (++y >= h)
      isOver = true;
  };

  while (!isOver) {

    while (have < size) {

      if (block == 0 && (block = get()) <= 0) {

        isOver = true;
        break;
      }

      int value = get();

      if (value < 0) {

        isOver = true;
        break;
      }

      block--;
      held |= value << have;
      have += 8;
    }

    if (isOver)
      break;

    int code = held & ((1 << size) - 1);

    held >>= size;
    have -= size;

    if (code == first) {

      size = bits + 1;
      next = first + 2;
      previous = -1;
      continue;
    }

    if (code == first + 1 || code > next || (previous < 0 && code >= first))
      break;

    int walk = code, count = 0;

    if (code == next) {

      stack[count++] = last;
      walk = previous;
    }

    while (walk >= first && count < 4096) {

      stack[count++] = suffix[walk];
      walk = prefix[walk];
    }

    stack[count++] = last = walk;

    while (count > 0 && !isOver)
      point(stack[--count]);

    if (previous >= 0 && next < 4096) {

      prefix[next] = previous;
      suffix[next++] = last;

      if (next == 1 << size && size < 12)
        size++;
    }

    previous = code;
  }

  isGood = isGood && y > 0;

  if (isGood && isMixed) {

    static const int start[4] = { 0, 4, 2, 1 }, step[4] = { 8, 8, 4, 2 };
    uint8_t *line = (uint8_t *)malloc(w);

    isGood = line != NULL && reducer.begin(path, w, h, picture, width, height);

    for (int i = 0; i < h && isGood; i++) {

      int from = 0;

      /* In which of the four passes this row came, and as which one */
      for (int pass = 0; pass < 4; pass++) {

        if (i >= start[pass] && (i - start[pass]) % step[pass] == 0) {

          from += (i - start[pass]) / step[pass];
          break;
        }

        from += (h - start[pass] + step[pass] - 1) / step[pass];
      }

      if (from >= y || !mixed.seek(from * w) || mixed.read(line, w) != w)
        break;

      for (int n = 0; n < w; n++)
        memcpy(row + n * 3, palette[line[n]], 3);

      isGood = reducer.row(row);
    }

    free(line);
  }

  if (isMixed) {

    mixed.close();
    unlink(mixedPath.c_str());
  }

  isGood = isGood && reducer.end();
  free(prefix);
  free(suffix);
  free(stack);
  free(row);

  return isGood;
}

/* ---------------------------------------------------------------- finding and making */

bool makePicture(const String &address, int width, int height, int colours, Picture &picture, String &error) {

  static SemaphoreHandle_t gate = xSemaphoreCreateMutex();
  String base = String(ROOT "/PICS/") + String(checksum(address.c_str(), address.length()), HEX);
  String source = base + ".SRC", sizes;
  LineFile known;
  bool isGood = false;

  picture.colours = colours <= 2 ? 2 : colours <= 16 ? 16 : 256;
  picture.path = base + "." + width + "x" + height + "." + picture.colours;
  sizes = picture.path + ".TXT";

  xSemaphoreTake(gate, portMAX_DELAY);

  if (known.open(sizes) && known.next(error)) {

    picture.width = fieldAt(error, 0).toInt();
    picture.height = fieldAt(error, 1).toInt();
    xSemaphoreGive(gate);

    return picture.width > 0;
  }

  if (fileExists(source) || fetchFile(address, source, PICTURE_LIMIT, true, error)) {

    LargeTask place;
    DiskFile file;
    uint8_t mark[4] = {};

    error = "The server is busy. Try again in a minute.";

    if (place.take(32768, 26000, 12000) && file.open(source, O_RDONLY) && file.read(mark, 4) == 4) {

      file.seek(0);

      if (mark[0] == 0xFF && mark[1] == 0xD8)
        isGood = readJpeg(file, picture.path, picture, width, height, error);
      else if (memcmp(mark, "\x89PNG", 4) == 0)
        isGood = readPng(file, picture.path, picture, width, height, error);
      else if (memcmp(mark, "GIF8", 4) == 0)
        isGood = readGif(file, picture.path, picture, width, height, error);
      else
        error = "The repository sent something that is no picture.";
    }

    file.close();

    if (isGood) {

      DiskFile text;
      String line = String(picture.width) + "\t" + picture.height + "\n";

      isGood = text.open(sizes, O_WRONLY | O_CREAT | O_TRUNC) && text.write(line.c_str(), line.length());
    }
  }

  xSemaphoreGive(gate);

  return isGood;
}

/* ---------------------------------------------------------------- formats of the time */

static int bitsOf(const Picture &picture) { return picture.colours == 2 ? 1 : picture.colours == 16 ? 4 : 8; }
static int rowLength(const Picture &picture) { return (picture.width * bitsOf(picture) + 31) / 32 * 4; }

uint32_t bitmapSize(const Picture &picture) {

  return 54 + picture.colours * 4 + rowLength(picture) * picture.height;
}

static void put32(uint8_t *to, uint32_t value) { memcpy(to, &value, 4); }

bool sendBitmap(const Picture &picture, const std::function<bool(const uint8_t *, int)> &write) {

  uint8_t head[54] = { 'B', 'M' };
  int bits = bitsOf(picture), length = rowLength(picture);
  std::vector<uint8_t> row(picture.width), packed(length);
  DiskFile file;

  put32(head + 2, bitmapSize(picture));
  put32(head + 10, 54 + picture.colours * 4);
  put32(head + 14, 40);
  put32(head + 18, picture.width);
  put32(head + 22, picture.height);
  head[26] = 1;
  head[28] = bits;
  put32(head + 34, length * picture.height);
  put32(head + 46, picture.colours);

  if (!file.open(picture.path, O_RDONLY) || !write(head, sizeof(head)))
    return false;

  for (int i = 0; i < picture.colours; i++) {

    uint8_t rgb[3];

    colourOf(picture.colours, i, rgb);

    uint8_t entry[4] = { rgb[2], rgb[1], rgb[0], 0 };

    if (!write(entry, 4))
      return false;
  }

  /* From bottom to top */
  for (int y = picture.height - 1; y >= 0; y--) {

    if (!file.seek(y * picture.width) || file.read(row.data(), picture.width) != picture.width)
      return false;

    std::fill(packed.begin(), packed.end(), 0);

    for (int x = 0; x < picture.width; x++)
      packed[x * bits / 8] |= row[x] << (8 - bits - x * bits % 8);

    if (!write(packed.data(), length))
      return false;
  }

  return true;
}

/*
 * The dictionary of the compression is cleared before it can grow, so every code has nine bits. That makes the file an
 * eighth larger than the points, and needs no memory.
 */
bool sendGif(const Picture &picture, const std::function<bool(const uint8_t *, int)> &write) {

  uint8_t head[13] = { 'G', 'I', 'F', '8', '7', 'a', (uint8_t)picture.width, (uint8_t)(picture.width >> 8), (uint8_t)picture.height, (uint8_t)(picture.height >> 8), 0xF7, 0, 0 };
  uint8_t colours[768], block[256];
  std::vector<uint8_t> row(picture.width);
  uint32_t held = 0;
  int have = 0, filled = 0, count = 0;
  bool isGood = true;
  DiskFile file;

  for (int i = 0; i < 256; i++)
    colourOf(picture.colours, i, colours + i * 3);

  uint8_t place[11] = { 0x2C, 0, 0, 0, 0, head[6], head[7], head[8], head[9], 0, 8 };

  if (!file.open(picture.path, O_RDONLY) || !write(head, 13) || !write(colours, 768) || !write(place, 11))
    return false;

  auto put = [&](int code, bool isLast) {

    held |= code << have;
    have += 9;

    while (have >= 8 || (isLast && have > 0)) {

      block[1 + filled++] = held;
      held >>= 8;
      have -= 8;

      if (filled == 255 || (isLast && have <= 0)) {

        block[0] = filled;
        isGood = isGood && write(block, filled + 1);
        filled = 0;
      }
    }
  };

  for (int y = 0; y < picture.height && isGood; y++) {

    if (file.read(row.data(), picture.width) != picture.width)
      return false;

    for (uint8_t value : row) {

      if (count++ % 250 == 0)
        put(256, false);

      put(value, false);
    }
  }

  put(257, true);

  return isGood && write((const uint8_t *)"\0;", 2);
}
