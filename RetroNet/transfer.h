#pragma once
#include "clients.h"

/* File transfers to terminal programs, through the serial port. True when everything has arrived. */
bool sendXmodem(const ClientFile &file, bool isLarge);
bool sendYmodem(const ClientFile *const *files, int count);
bool sendZmodem(const ClientFile *const *files, int count);
