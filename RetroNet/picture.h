#pragma once
#include "disk.h"

/*
 * Pictures for old displays. JPEG, PNG and GIF files are made small enough, reduced to 256, 16 or 2 fixed colours, and
 * kept on the card, one byte for each point.
 */
struct Picture {

  String path;
  int    width = 0, height = 0, colours = 256;
};

bool     makePicture(const String &address, int width, int height, int colours, Picture &picture, String &error);

/* A Windows bitmap without compression */
uint32_t bitmapSize(const Picture &picture);
bool     sendBitmap(const Picture &picture, const std::function<bool(const uint8_t *data, int length)> &write);

/* A GIF file */
bool     sendGif(const Picture &picture, const std::function<bool(const uint8_t *data, int length)> &write);
