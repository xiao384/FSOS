#ifndef FSOS_CONNECTIVITY_H
#define FSOS_CONNECTIVITY_H

void connectivity_open(void);
void connectivity_draw(int bluetooth,int x,int y,int w,int h);
int connectivity_key(int bluetooth,int key);
int connectivity_mouse(int bluetooth,int x,int y);
// Drives nonblocking Bluetooth work and reports visible status changes.
int connectivity_tick(void);

#endif
