#ifndef T605_DRIVER_H
#define T605_DRIVER_H

/* Relay the open tablet's reports until it disconnects or input fails. */
int driver_run(int source, const char *config);

#endif
