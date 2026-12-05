// tracker.h - allocation tracker interface (see tracker.cpp).
#ifndef PT_TRACKER_H
#define PT_TRACKER_H

void trackerStart();
void trackerStop();
unsigned long long trackerMade();
unsigned long long trackerFreed();

#endif
