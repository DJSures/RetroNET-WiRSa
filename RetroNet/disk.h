#pragma once
#include "config.h"

/*
 * The SD card. Files are opened in the FAT library itself, because the file system of the core sets 4 KB aside for
 * every file that may ever be open. Here an open file takes 600 bytes, see DiskFile::open.
 */

/* Mounts the card and prepares the folders. False when there is none. */
bool     openDisk();
uint32_t freeMegabytes();

bool     fileExists(const String &path);
uint32_t fileSize(const String &path);
void     makeFolder(const String &path);
void     deleteTree(const String &path);            /* Refuses everything outside the folder of the server */
int      countFiles(const String &folder);

/* A file that is closed by itself */
class DiskFile {
public:
  DiskFile() {}
  ~DiskFile() { close(); }
  DiskFile(const DiskFile &) = delete;
  DiskFile &operator=(const DiskFile &) = delete;

  bool     open(const String &path, int flags);     /* O_RDONLY and its relatives */
  void     close();
  bool     isOpen() const { return _file != NULL; }
  int      read(void *data, size_t length);
  bool     write(const void *data, size_t length);
  bool     seek(uint32_t position);
  uint32_t size();
private:
  void *_file = NULL;                               /* The FIL of the FAT library, without the end */
};

/* Reads a text line by line */
class LineFile {
public:
  bool     open(const String &path, uint32_t position = 0);
  bool     next(String &line, unsigned limit = 8192);
  int      read();                                  /* One byte, or -1 at the end */
  void     close() { _file.close(); }
private:
  DiskFile _file;
  uint8_t  _buffer[256];
  int      _length = 0, _at = 0;
};

/*
 * An answer under construction. Its length has to be known, or something may still go wrong, before the first byte is
 * sent. Small ones stay in memory, the rest goes to the card.
 */
class Spool : public Print {
public:
  Spool() {}
  ~Spool();
  size_t   write(uint8_t value) override { return write(&value, 1); }
  size_t   write(const uint8_t *data, size_t length) override;
  using    Print::write;
  void     line(const String &text);                /* Ends with a line feed only */

  uint32_t length() const { return _total; }
  void     rewind();
  int      read(uint8_t *data, size_t length);
  bool     next(String &line);
private:
  bool     spill();
  static const unsigned KEPT = 3072;
  uint8_t *_buffer = NULL;
  unsigned _used = 0, _at = 0;
  uint32_t _total = 0;
  String   _path;
  DiskFile _file;
  bool     _isReading = false;
};
