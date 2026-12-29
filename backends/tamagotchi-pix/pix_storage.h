// SPDX-License-Identifier: GPL-3.0-or-later
struct bus { unsigned pointer,first,awaiting,selected,reading; };
struct calendar {
    uint8_t regs[16];
    uint32_t active,revision,ms,pending;
};
struct nor {
    uint8_t *alias,open[2048],dirty[2048];
    unsigned start,erases,writes,used;
    struct { unsigned a; uint8_t byte; } pending[256];
};
