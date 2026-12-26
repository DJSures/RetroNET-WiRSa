#pragma once
#include "config.h"

/*
 * Somebody on the cable has pressed ENTER in a terminal program. The cable is for the client, so all there is here is the
 * client itself, to take home and call back with. Returns when the caller leaves, or when the client calls.
 */
void runTerminal(int speed);
