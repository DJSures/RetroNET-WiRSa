/* Written by assets.mjs. Do not change it here. */
#pragma once
#include <stdint.h>

#define CLIENT_VERSION "2026.12.24.02"

struct ClientFile {

  const char    *name;
  const uint8_t *data;
  uint32_t       size;
};

extern const ClientFile CLIENT_WIN16;
extern const ClientFile CLIENT_WIN32;
extern const ClientFile CLIENT_DOS;
extern const ClientFile CLIENT_BATCH;
extern const ClientFile *const CLIENT_FILES[4];
