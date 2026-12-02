/*
    Copyright (C) 2024 lifehackerhansol
    Additional modifications Copyright (C) 2026 coderkei

    SPDX-License-Identifier: GPL-3.0-or-later
*/

#include "Unlaunch.h"

#include <cstring>
#include <nds.h>
#include "fifotool.h"

namespace {
static bool appendUtf8Codepoint(const std::string& text, size_t& offset, u16* output,
                                size_t capacity, size_t& outputLength) {
    const u8 first = (u8)text[offset++];
    u32 codepoint;
    u32 minimum;
    size_t continuationCount;
    if (first < 0x80) {
        codepoint = first;
        minimum = 0;
        continuationCount = 0;
    } else if ((first & 0xE0) == 0xC0) {
        codepoint = first & 0x1F;
        minimum = 0x80;
        continuationCount = 1;
    } else if ((first & 0xF0) == 0xE0) {
        codepoint = first & 0x0F;
        minimum = 0x800;
        continuationCount = 2;
    } else if ((first & 0xF8) == 0xF0) {
        codepoint = first & 0x07;
        minimum = 0x10000;
        continuationCount = 3;
    } else {
        return false;
    }

    if (offset + continuationCount > text.size()) return false;
    for (size_t ii = 0; ii < continuationCount; ++ii) {
        const u8 next = (u8)text[offset++];
        if ((next & 0xC0) != 0x80) return false;
        codepoint = (codepoint << 6) | (next & 0x3F);
    }
    if (codepoint < minimum || codepoint > 0x10FFFF ||
        (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
        return false;
    }

    const size_t needed = codepoint > 0xFFFF ? 2 : 1;
    if (outputLength + needed > capacity) return false;
    if (needed == 1) {
        output[outputLength++] = (u16)codepoint;
    } else {
        codepoint -= 0x10000;
        output[outputLength++] = (u16)(0xD800 | (codepoint >> 10));
        output[outputLength++] = (u16)(0xDC00 | (codepoint & 0x3FF));
    }
    return true;
}

static bool makeUnlaunchPath(const std::string& romPath, u16* output, size_t capacity) {
    std::string path = romPath;
    if (path.compare(0, 4, "sd:/") == 0) path.replace(0, 4, "sdmc:/");

    size_t inputOffset = 0;
    size_t outputLength = 0;
    while (inputOffset < path.size()) {
        if (!appendUtf8Codepoint(path, inputOffset, output, capacity, outputLength)) return false;
    }
    output[outputLength] = 0;
    return true;
}
}  // namespace

bool bootUnlaunchPath(const std::string& romPath) {
    u16 unlaunchPath[0x104] = {0};
    if (!makeUnlaunchPath(romPath, unlaunchPath, 0x103)) return false;

    memcpy((void*)0x02000800, "AutoLoadInfo", 12);
    *(vu16*)0x0200080C = 0x3F0;
    *(vu16*)0x0200080E = 0;
    *(vu32*)0x02000810 = BIT(0) | BIT(1);
    *(vu16*)0x02000814 = 0x7FFF;
    *(vu16*)0x02000816 = 0x7FFF;
    memset((void*)0x02000818, 0, 0x20 + 0x208 + 0x1C0);
    memcpy((void*)0x02000838, unlaunchPath, sizeof(unlaunchPath));
    *(vu16*)0x0200080E = swiCRC16(0xFFFF, (void*)0x02000810, 0x3F0);

    DC_FlushAll();
    fifoSendValue32(FIFO_USER_01, MENU_MSG_UNLAUNCH_BOOT);
    while (true) swiWaitForVBlank();
}
