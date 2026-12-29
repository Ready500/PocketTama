// SPDX-License-Identifier: GPL-3.0-or-later
#define CAP 0x40025000u
#define CSC 0x40026000u
#define IMAGE_SIZE (640*480*2)
#define JPEG_SIZE (1024*1024)
struct camera {
    uint8_t frames[2][IMAGE_SIZE],scaled[IMAGE_SIZE],fifo[65536],sensor[512];
    unsigned page,id,active,bank,width,height,rows,row,sw,sh,offset,used,photo;
    uint64_t next,delay;
};
struct codec {
    uint8_t input[JPEG_SIZE],table[128];
    unsigned ctrl,pos,used,busy,dst,size,offset;
    const uint8_t *output;
    unsigned length;
};
