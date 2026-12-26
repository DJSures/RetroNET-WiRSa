#include "disk.h"
#include <dirent.h>
#include <fcntl.h>
#include <ff.h>
#include <sys/stat.h>
#include <unistd.h>
#include <atomic>

#ifdef RETRONET_EMULATOR
#include <SD_MMC.h>
#define CARD SD_MMC
#else
#include <SD.h>
#include <SPI.h>
#define CARD SD
#endif

/* Nothing opens files through the core, see disk.h */
#define OPEN_FILES 1
#define MOUNTED    "/sd"

/* What a FIL needs for a card, whose sectors have 512 bytes. The library was built for sectors of up to 4096. */
#define SECTOR    512
#define FILE_SIZE (offsetof(FIL, buf) + SECTOR)

static_assert(sizeof(FIL) - offsetof(FIL, buf) < FF_MAX_SS + 8, "The buffer is no longer at the end of a FIL.");

static std::atomic<uint32_t> g_spools { 0 };
static SemaphoreHandle_t     g_openGate;

bool openDisk() {

  g_openGate = xSemaphoreCreateMutex();

#ifdef RETRONET_EMULATOR
  if (!SD_MMC.begin("/sd", true, true, SDMMC_FREQ_DEFAULT, OPEN_FILES))
    return false;
#else
  SPI.begin(18, 19, 23, PIN_SD_SELECT);

  /* Long tracks to the socket do not carry every speed */
  if (!SD.begin(PIN_SD_SELECT, SPI, 20000000, "/sd", OPEN_FILES) && !SD.begin(PIN_SD_SELECT, SPI, 4000000, "/sd", OPEN_FILES))
    return false;
#endif

  mkdir(ROOT, 0777);

  /* What an interrupted answer has left behind */
  deleteTree(ROOT "/TMP");

  for (const char *name : { "TMP", "INFO", "JOBS", "PICS", "CLIENTS" })
    makeFolder(String(ROOT "/") + name);

  /* Pictures can be fetched again at any time */
  if (countFiles(ROOT "/PICS") > 400) {

    deleteTree(ROOT "/PICS");
    makeFolder(ROOT "/PICS");
  }

  return fileExists(ROOT "/TMP");
}

uint32_t freeMegabytes() {

  return (CARD.totalBytes() - CARD.usedBytes()) / 1048576;
}

bool fileExists(const String &path) {

  struct stat info;

  return stat(path.c_str(), &info) == 0;
}

uint32_t fileSize(const String &path) {

  struct stat info;

  return stat(path.c_str(), &info) == 0 ? info.st_size : 0;
}

void makeFolder(const String &path) {

  mkdir(path.c_str(), 0777);
}

int countFiles(const String &folder) {

  DIR *list = opendir(folder.c_str());
  int count = 0;

  if (list == NULL)
    return 0;

  while (readdir(list) != NULL)
    count++;

  closedir(list);

  return count;
}

void deleteTree(const String &path) {

  if (!path.startsWith(ROOT "/") || path.indexOf("..") >= 0)
    return;

  /* One name at a time, because a folder must not change while it is being read */
  while (true) {

    DIR *list = opendir(path.c_str());

    if (list == NULL)
      break;

    struct dirent *entry = readdir(list);
    String name = entry ? entry->d_name : "";
    bool isFolder = entry && entry->d_type == DT_DIR;

    closedir(list);

    if (name.length() == 0)
      break;

    String full = path + "/" + name;

    if (isFolder)
      deleteTree(full);
    else if (unlink(full.c_str()) != 0)
      return;
  }

  rmdir(path.c_str());
}

/* ---------------------------------------------------------------- files */

/*
 * The library clears the whole buffer of a file when it opens it, and afterwards only touches as much of it as a sector
 * has. So every file is opened in the same large structure, and moves into a small one.
 */
bool DiskFile::open(const String &path, int flags) {

  static FIL whole;
  int access = flags & O_ACCMODE;
  BYTE mode = access == O_RDONLY ? FA_READ : access == O_WRONLY ? FA_WRITE : FA_READ | FA_WRITE;

  close();

  if (flags & O_APPEND)
    mode |= FA_OPEN_APPEND;
  else if (flags & O_TRUNC)
    mode |= FA_CREATE_ALWAYS;
  else if (flags & O_CREAT)
    mode |= FA_OPEN_ALWAYS;

  if (g_openGate == NULL || !path.startsWith(MOUNTED "/"))
    return false;

  /* Others give memory back all the time, so a shortage does not last */
  for (int i = 0; i < 50 && (_file = malloc(FILE_SIZE)) == NULL; i++)
    delay(100);

  if (_file == NULL)
    return false;

  xSemaphoreTake(g_openGate, portMAX_DELAY);

  /* The card is the first drive of the FAT library */
  bool isGood = f_open(&whole, ("0:" + path.substring(strlen(MOUNTED))).c_str(), mode) == FR_OK;

  if (isGood && whole.obj.fs->ssize != SECTOR) {

    f_close(&whole);
    isGood = false;
  }

  if (isGood)
    memcpy(_file, &whole, FILE_SIZE);

  xSemaphoreGive(g_openGate);

  if (!isGood) {

    free(_file);
    _file = NULL;
  }

  return isGood;
}

void DiskFile::close() {

  if (_file != NULL) {

    f_close((FIL *)_file);
    free(_file);
  }

  _file = NULL;
}

int DiskFile::read(void *data, size_t length) {

  UINT got = 0;

  return _file != NULL && f_read((FIL *)_file, data, length, &got) == FR_OK ? (int)got : -1;
}

bool DiskFile::write(const void *data, size_t length) {

  UINT written = 0;

  return _file != NULL && f_write((FIL *)_file, data, length, &written) == FR_OK && written == length;
}

bool DiskFile::seek(uint32_t position) {

  return _file != NULL && f_lseek((FIL *)_file, position) == FR_OK && f_tell((FIL *)_file) == position;
}

uint32_t DiskFile::size() {

  return _file != NULL ? f_size((FIL *)_file) : 0;
}

bool LineFile::open(const String &path, uint32_t position) {

  _length = _at = 0;

  return _file.open(path, O_RDONLY) && (position == 0 || _file.seek(position));
}

int LineFile::read() {

  if (_at == _length) {

    _length = _file.read(_buffer, sizeof(_buffer));
    _at = 0;

    if (_length <= 0) {

      _length = 0;
      return -1;
    }
  }

  return _buffer[_at++];
}

bool LineFile::next(String &line, unsigned limit) {

  int value = read();

  line = "";

  if (value < 0)
    return false;

  for (; value >= 0 && value != '\n'; value = read()) {

    if (value != '\r' && line.length() < limit)
      line += (char)value;
  }

  return true;
}

/* ---------------------------------------------------------------- answers */

Spool::~Spool() {

  free(_buffer);
  _file.close();

  if (_path.length() > 0)
    unlink(_path.c_str());
}

bool Spool::spill() {

  if (_path.length() == 0) {

    _path = String(ROOT "/TMP/") + String(g_spools++) + ".TMP";

    if (!_file.open(_path, O_RDWR | O_CREAT | O_TRUNC))
      return false;
  }

  bool isWritten = _file.write(_buffer, _used);

  _used = 0;

  return isWritten;
}

size_t Spool::write(const uint8_t *data, size_t length) {

  size_t left = length;

  if (_buffer == NULL)
    _buffer = (uint8_t *)malloc(KEPT);

  if (_buffer == NULL)
    return 0;

  while (left > 0) {

    size_t part = min(left, (size_t)(KEPT - _used));

    memcpy(_buffer + _used, data, part);
    _used += part;
    _total += part;
    data += part;
    left -= part;

    if (_used == KEPT && !spill())
      return length - left;
  }

  return length;
}

void Spool::line(const String &text) {

  print(text);
  write((uint8_t)'\n');
}

void Spool::rewind() {

  if (_path.length() > 0) {

    if (!_isReading)
      spill();

    _file.seek(0);
    _used = 0;
  }

  _isReading = true;
  _at = 0;
}

int Spool::read(uint8_t *data, size_t length) {

  if (_at == _used && _path.length() > 0) {

    int got = _file.read(_buffer, KEPT);

    _used = got > 0 ? got : 0;
    _at = 0;
  }

  size_t part = min(length, (size_t)(_used - _at));

  if (part > 0)
    memcpy(data, _buffer + _at, part);

  _at += part;

  return part;
}

bool Spool::next(String &line) {

  uint8_t value;

  line = "";

  if (read(&value, 1) != 1)
    return false;

  do {

    if (value == '\n')
      break;

    line += (char)value;
  } while (read(&value, 1) == 1);

  return true;
}
