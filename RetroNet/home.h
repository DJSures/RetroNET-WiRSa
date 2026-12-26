#pragma once
#include "config.h"

/* Connects to the network of the settings, and again whenever it is lost */
void startNetwork();

/* A network of its own for the setup. Returns its name and password. */
void openSetupNetwork(String &name, String &password);
String listNetworks();                              /* Lines with the names of networks nearby */
