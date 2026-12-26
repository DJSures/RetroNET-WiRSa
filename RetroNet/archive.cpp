#include "archive.h"
#include "text.h"
#include "web.h"
#include <esp_rom_crc.h>
#include <fcntl.h>
#include <miniz.h>
#include <unistd.h>

#define MOST_FILES 20000
#define MOST_BYTES 1000000000ULL

static uint32_t number16(const uint8_t *data) { return data[0] | data[1] << 8; }
static uint32_t number32(const uint8_t *data) { return number16(data) | number16(data + 2) << 16; }

/* ---------------------------------------------------------------- what a file is */

char kindOf(const uint8_t *data, int length) {

  if (length > 30 && memcmp(data, "PK\3\4", 4) == 0)
    return 'A';

  const uint8_t *end = (const uint8_t *)memchr(data, 0x1A, length);
  int strange = 0;

  /* Only a mark that follows some text ends it */
  if (end != NULL && end > data)
    length = end - data;

  if (length == 0)
    return 'B';

  for (int i = 0; i < length; i++) {

    uint8_t c = data[i];

    if (c == 0)
      return 'B';

    if (c < 32 && c != 9 && c != 10 && c != 12 && c != 13 && c != 27)
      strange++;
  }

  return strange * 20 <= length ? 'T' : 'B';
}

char kindOf(const Range &range) {

  DiskFile file;
  uint8_t sample[1024];

  if (!file.open(range.path, O_RDONLY) || !file.seek(range.start))
    return 'B';

  int length = file.read(sample, min((uint32_t)sizeof(sample), range.length));

  return kindOf(sample, max(length, 0));
}

/* ---------------------------------------------------------------- inflating */

Inflater::~Inflater() {

  free(_state);
  freeLarge(_window);
}

bool Inflater::begin(bool hasHeader) {

  if (_state == NULL)
    _state = malloc(sizeof(tinfl_decompressor));

  if (_window == NULL)
    _window = (uint8_t *)takeLarge(TINFL_LZ_DICT_SIZE);

  if (_state == NULL || _window == NULL)
    return false;

  tinfl_init((tinfl_decompressor *)_state);
  _flags = hasHeader ? TINFL_FLAG_PARSE_ZLIB_HEADER : 0;
  _have = _at = _place = 0;
  _isEnd = _isDone = false;

  return true;
}

int Inflater::read(const uint8_t **data) {

  while (!_isDone) {

    if (_at == _have && !_isEnd) {

      _have = _source(_input, sizeof(_input));
      _at = 0;

      if (_have <= 0) {

        _have = 0;
        _isEnd = true;
      }
    }

    size_t in = _have - _at, out = TINFL_LZ_DICT_SIZE - _place;
    tinfl_status status = tinfl_decompress((tinfl_decompressor *)_state, _input + _at, &in, _window, _window + _place, &out,
      _flags | (_isEnd ? 0 : TINFL_FLAG_HAS_MORE_INPUT));

    _at += in;
    *data = _window + _place;
    _place = (_place + out) & (TINFL_LZ_DICT_SIZE - 1);

    if (status < TINFL_STATUS_DONE)
      return -1;

    if (status == TINFL_STATUS_DONE)
      _isDone = true;

    if (out > 0)
      return out;

    if (_isEnd && !_isDone)
      return -1;
  }

  return 0;
}

/* ---------------------------------------------------------------- ZIP */

struct ZipEntry {

  uint32_t method, flags, sum, packed, size, header;
  String   path;
};

/* Reads the directory at the end of a ZIP file, piece by piece */
class ZipDirectory {
public:
  bool open(const Range &range) {

    uint8_t tail[1024];

    _range = range;

    if (range.length < 22 || !_file.open(range.path, O_RDONLY))
      return false;

    /* A comment of up to 64 KB may follow the last record, so the search goes back in overlapping steps */
    for (uint32_t back = 0; back < 66000 && back < range.length; back += sizeof(tail) - 22) {

      uint32_t end = range.length - back;
      int part = min(end, (uint32_t)sizeof(tail));

      if (!_file.seek(range.start + end - part) || _file.read(tail, part) != part)
        return false;

      for (int i = part - 22; i >= 0; i--) {

        if (number32(tail + i) != 0x06054B50)
          continue;

        uint32_t place = end - part + i, size = number32(tail + i + 12), offset = number32(tail + i + 16);

        count = number16(tail + i + 10);

        /* Something in front of the archive, such as a program that unpacks it, moves everything */
        if (size > place || count == 0 || count == 0xFFFF)
          return false;

        shift = place - size >= offset ? place - size - offset : 0;
        _first = place - size;
        rewind();

        return true;
      }
    }

    return false;
  }

  void rewind() {

    _at = _first;
    _left = count;
  }

  bool next(ZipEntry &entry) {

    uint8_t head[46];

    if (_left-- <= 0 || !_file.seek(_range.start + _at) || _file.read(head, 46) != 46 || number32(head) != 0x02014B50)
      return false;

    int length = number16(head + 28);
    char name[256];
    int kept = min(length, 255);

    entry.flags = number16(head + 8);
    entry.method = number16(head + 10);
    entry.sum = number32(head + 16);
    entry.packed = number32(head + 20);
    entry.size = number32(head + 24);
    entry.header = number32(head + 42) + shift;
    entry.path = "";

    if (_file.read(name, kept) != kept)
      return false;

    /* Bit 11 says that the name is UTF-8. Otherwise it is in the character set of DOS. */
    for (int i = 0; i < kept; i++) {

      char c = name[i] == '\\' ? '/' : name[i];

      entry.path += entry.flags & 0x800 ? c : fromOem(c);
    }

    if (entry.flags & 0x800)
      entry.path = simplify(entry.path);

    _at += 46 + length + number16(head + 30) + number16(head + 32);

    return true;
  }

  /* Where the data of an entry begins */
  uint32_t dataOf(const ZipEntry &entry) {

    uint8_t head[30];

    if (!_file.seek(_range.start + entry.header) || _file.read(head, 30) != 30 || number32(head) != 0x04034B50)
      return 0;

    uint32_t place = entry.header + 30 + number16(head + 26) + number16(head + 28);

    return place <= _range.length && entry.packed <= _range.length - place ? _range.start + place : 0;
  }

  DiskFile &file() { return _file; }
  int       count = 0;
  uint32_t  shift = 0;
private:
  Range    _range;
  DiskFile _file;
  uint32_t _first = 0, _at = 0;
  int      _left = 0;
};

/* Takes away what leads out of the folder, such as C: or a leading slash. Empty when nothing useful is left. */
static String safePath(String path) {

  int colon = path.indexOf(':');

  if (colon >= 0)
    path = path.substring(colon + 1);

  while (path.startsWith("/") || path.startsWith("./"))
    path = path.substring(path.indexOf('/') + 1);

  path.replace("//", "/");

  if (path.startsWith("../") || path.indexOf("/../") >= 0 || path.endsWith("/..") || path == "..")
    return "";

  return clean(path);
}

/* Unpacks one file to the end of the container. False when it is damaged. */
static bool unpackEntry(ZipDirectory &zip, const ZipEntry &entry, DiskFile &to, Inflater &inflater, uint8_t *buffer, char &kind) {

  uint32_t left = entry.packed, sum = 0, total = 0;
  uint32_t place = zip.dataOf(entry);
  uint8_t sample[1024];
  int sampled = 0;

  if (place == 0 || !zip.file().seek(place))
    return false;

  auto store = [&](const uint8_t *data, int length) {

    int part = min(length, (int)sizeof(sample) - sampled);

    memcpy(sample + sampled, data, part);
    sampled += part;
    total += length;
    sum = esp_rom_crc32_le(sum, data, length);

    return total <= entry.size && to.write(data, length);
  };

  auto pull = [&](uint8_t *data, int length) {

    int got = zip.file().read(data, min(left, (uint32_t)length));

    if (got > 0)
      left -= got;

    return got;
  };

  if (entry.method == 0) {

    int got;

    while ((got = pull(buffer, 4096)) > 0) {

      if (!store(buffer, got))
        return false;
    }
  } else {

    const uint8_t *data;
    int got;

    if (!inflater.begin(false))
      return false;

    inflater.setSource(pull);

    while ((got = inflater.read(&data)) > 0) {

      if (!store(data, got))
        return false;
    }

    if (got < 0)
      return false;
  }

  kind = kindOf(sample, sampled);

  return total == entry.size && sum == entry.sum;
}

bool unpackArchive(const Range &from, const String &folder, int &files, int &damaged, const std::function<void(int percent)> &progress, String &error) {

  ZipDirectory zip;
  ZipEntry entry;
  uint64_t total = 0;
  int found = 0;

  files = damaged = 0;
  error = "This file is no ZIP archive.";

  if (!zip.open(from))
    return false;

  /* Everything is looked at before anything is written */
  DosNames names;

  while (zip.next(entry)) {

    if (entry.path.endsWith("/") || safePath(entry.path).length() == 0)
      continue;

    if (entry.flags & 1) {

      error = "The archive has a password.";
      return false;
    }

    if (entry.method != 0 && entry.method != 8) {

      error = "The archive is packed in an old way that only PKUNZIP knows.";
      return false;
    }

    if (++found > MOST_FILES || (entry.size > 32000000 && entry.size / 250 > entry.packed)) {

      error = "The archive holds far more than its size allows.";
      return false;
    }

    total += entry.size;
  }

  if (found == 0)
    return false;

  if (total > MOST_BYTES || total / 1048576 + 2 > freeMegabytes()) {

    error = "The unpacked files do not fit on the SD card.";
    return false;
  }

  names.reserve(found * 5 / 4);
  zip.rewind();

  while (zip.next(entry)) {

    if (!entry.path.endsWith("/"))
      names.claim(safePath(entry.path));
  }

  LargeTask place;
  Inflater inflater;
  DiskFile data, index;
  Spool list;
  std::vector<uint32_t> folderHashes;
  String folderPath = folder + "/FOLDERS.TXT";
  uint8_t *buffer;
  uint32_t offset = 0;
  bool isGood = true;

  /*
   * The state of the unpacker is 11 KB in one piece, and the lists need some more. Nobody waits in front of a screen for this, so it
   * can be patient. The memory comes before the first file: without it every file would look damaged.
   */
  if (!place.take(TINFL_LZ_DICT_SIZE, 26000, 12000, 600000) || !inflater.begin(false)) {

    error = "The server was too busy to unpack it.";
    return false;
  }

  /* A whole number of sectors at a time makes the card several times faster */
  buffer = (uint8_t *)malloc(4096);
  makeFolder(folder);
  unlink(folderPath.c_str());
  error = "The SD card cannot be written.";

  if (buffer == NULL || !data.open(folder + "/FILES.BIN", O_WRONLY | O_CREAT | O_TRUNC)) {

    free(buffer);
    return false;
  }

  auto addFolders = [&](const String &path) {

    int slash = -1;

    while ((slash = path.indexOf('/', slash + 1)) > 0) {

      String name = path.substring(0, slash);
      uint32_t hash = checksum(name.c_str(), name.length());

      if (std::find(folderHashes.begin(), folderHashes.end(), hash) != folderHashes.end())
        continue;

      DiskFile folders;

      folderHashes.push_back(hash);
      name += '\n';
      isGood = isGood && folders.open(folderPath, O_WRONLY | O_CREAT | O_APPEND) && folders.write(name.c_str(), name.length());
    }
  };

  zip.rewind();

  while (isGood && zip.next(entry)) {

    String path = safePath(entry.path);
    char kind = 'B';

    if (entry.path.endsWith("/") || path.length() == 0)
      continue;

    if (!unpackEntry(zip, entry, data, inflater, buffer, kind)) {

      damaged++;
      isGood = data.seek(offset);
      continue;
    }

    files++;
    addFolders(path);
    list.line(String(files) + "\t" + entry.size + "\t" + kind + "\t" + offset + "\t" + names.map(path) + "\t" + path);
    offset += entry.size;

    if (total > 0)
      progress(offset * 100ULL / total);

    /* Whoever has less priority needs some time too */
    delay(1);
  }

  free(buffer);
  data.close();

  if (files == 0 && isGood) {

    error = "The archive is damaged.";
    return false;
  }

  /* The list is written last, so a folder without one is the rest of an interrupted attempt */
  DiskFile text;
  String line;
  uint32_t at = 0;

  list.rewind();
  isGood = isGood && index.open(folder + "/FILES.IDX", O_WRONLY | O_CREAT | O_TRUNC) && text.open(folder + "/FILES.PRT", O_WRONLY | O_CREAT | O_TRUNC);

  while (isGood && list.next(line)) {

    line += '\n';
    isGood = index.write(&at, 4) && text.write(line.c_str(), line.length());
    at += line.length();
  }

  index.close();
  text.close();
  unlink((folder + "/FILES.TXT").c_str());

  return isGood && rename((folder + "/FILES.PRT").c_str(), (folder + "/FILES.TXT").c_str()) == 0;
}
