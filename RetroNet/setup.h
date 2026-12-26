#pragma once

/* The setup runs instead of the server: after a restart that asked for it, or when no network is known */
bool wantsSetup();
void requestSetup();                                /* Restarts into it */
void runSetup();                                    /* Ends with a restart */
