#pragma once
#include "config.h"

/* The small display and the four buttons */
void startPanel();

/* Stays until the restart */
void showSetup(const String &name, const String &password);
void showProblem(const String &first, const String &second);
