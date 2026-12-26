#pragma once
#include "caller.h"

/* The native client, over the network or the cable. docs/PROTOCOL.md describes it. */
void serveClient(Caller &caller);

/* Sends a part of a file on the card */
struct Range;
bool sendRange(Caller &caller, const Range &range, uint32_t offset);
