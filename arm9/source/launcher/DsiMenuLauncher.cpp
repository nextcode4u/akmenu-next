#include "DsiMenuLauncher.h"
#include "Unlaunch.h"

#include <cerrno>

#include <cstdio>
#include <cstring>
#include <cstdint>
#include <string>
#include <sys/stat.h>
#include <nds.h>
#include "../fsmngr.h"
#include "fifotool.h"

namespace {
constexpr char patchedMenuPath[] = "nand:/launcher.dsi";

enum class PatchedMenu { Missing, Valid, Invalid };
enum class MenuRoute { Unavailable, Stock, Patched };

bool isDsiConsole() {
    if (!isDSiMode()) return false;
    fifoSendValue32(FIFO_USER_01, MENU_MSG_IS_3DS);
    fifoWaitValue32(FIFO_USER_01);
    return !fifoGetValue32(FIFO_USER_01);
}

u32 readLe32(const unsigned char* bytes) {
    return u32(bytes[0]) | (u32(bytes[1]) << 8) | (u32(bytes[2]) << 16) | (u32(bytes[3]) << 24);
}

PatchedMenu probePatchedMenu() {
    struct stat st;
    if (stat(patchedMenuPath, &st) != 0)
        return errno == ENOENT ? PatchedMenu::Missing : PatchedMenu::Invalid;
    if (!S_ISREG(st.st_mode) || st.st_size < 0x1000) return PatchedMenu::Invalid;

    FILE* menu = fopen(patchedMenuPath, "rb");
    if (!menu) return PatchedMenu::Invalid;
    unsigned char header[0x238];
    bool valid = fread(header, 1, sizeof(header), menu) == sizeof(header) && !ferror(menu);
    if (fclose(menu) != 0) valid = false;
    if (!valid || (header[0x12] != 2 && header[0x12] != 3) ||
        readLe32(header + 0x234) != 0x00030017 ||
        (readLe32(header + 0x230) & 0xFFFFFF00) != 0x484E4100)
        return PatchedMenu::Invalid;

    // All four CPU sections must fit within the executable.
    for (unsigned offset : {0x20u, 0x30u, 0x1C0u, 0x1D0u}) {
        const u32 start = readLe32(header + offset);
        const u32 size = readLe32(header + offset + 12);
        const auto fileSize = static_cast<uint64_t>(st.st_size);
        if (start < 0x1000 || (start & 3) || size < 4 ||
            start > fileSize || size > fileSize - start)
            return PatchedMenu::Invalid;
    }
    return PatchedMenu::Valid;
}

bool hasStockMenu() {
    int region = EOF;
    FILE* hwinfo = fopen("nand:/sys/HWINFO_S.dat", "rb");
    if (hwinfo) {
        if (fseek(hwinfo, 0x90, SEEK_SET) == 0) region = fgetc(hwinfo);
        fclose(hwinfo);
    }

    const char regions[] = "JEPUCK";
    for (int i = 0; i < 6; ++i) {
        if (region >= 0 && region < 6 && region != i) continue;
        char directory[64];
        snprintf(directory, sizeof(directory), "nand:/title/00030017/484e41%02x/content/",
                 static_cast<unsigned int>(regions[i]));
        const std::string contentDir = directory;
        FILE* tmd = fopen((contentDir + "title.tmd").c_str(), "rb");
        if (!tmd) continue;

        unsigned char contentId[4];
        const bool haveContent = fseek(tmd, 0x1E4, SEEK_SET) == 0 &&
                                 fread(contentId, 1, sizeof(contentId), tmd) == sizeof(contentId);
        fclose(tmd);
        if (!haveContent) continue;

        char filename[13];
        snprintf(filename, sizeof(filename), "%02x%02x%02x%02x.app",
                 static_cast<unsigned int>(contentId[0]), static_cast<unsigned int>(contentId[1]),
                 static_cast<unsigned int>(contentId[2]), static_cast<unsigned int>(contentId[3]));
        const std::string path = contentDir + filename;
        struct stat st;
        if (stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) return true;
    }
    return false;
}

MenuRoute findMenuRoute() {
    if (!isDsiConsole()) return MenuRoute::Unavailable;
    const bool flashcart = fsManager().isFlashcart();
    struct stat st;
    // On a cart, require a readable console SD so we can rule out hiyaCFW.
    if (flashcart && (!fsManager().isSDInserted() ||
                      stat("sd:/", &st) != 0 || !S_ISDIR(st.st_mode)))
        return MenuRoute::Unavailable;

    const int hiyaStatus = stat("sd:/hiya/bootloader.nds", &st);
    const bool hiya = hiyaStatus == 0 && S_ISREG(st.st_mode);
    if (flashcart && (hiya || (hiyaStatus != 0 && errno != ENOENT)))
        return MenuRoute::Unavailable;
    if (!fsManager().mountNand()) return MenuRoute::Unavailable;

    const auto patched = hiya ? PatchedMenu::Missing : probePatchedMenu();
    if (patched == PatchedMenu::Valid) return MenuRoute::Patched;
    // The generic MENU request remains exclusive to the existing DSi SD route.
    if (!flashcart && patched == PatchedMenu::Missing && hasStockMenu())
        return MenuRoute::Stock;
    return MenuRoute::Unavailable;
}

}  // namespace

bool hasDsiMenuLauncher() {
    return findMenuRoute() != MenuRoute::Unavailable;
}

bool launchDsiMenu(bool (*prepare)(bool patched)) {
    const auto route = findMenuRoute();
    if (route == MenuRoute::Unavailable) return false;
    if (!prepare(route == MenuRoute::Patched)) return true;
    if (route == MenuRoute::Patched) {
        memset((void*)0x02000300, 0, 0x20);
        return bootUnlaunchPath(patchedMenuPath);
    }

    memset((void*)0x02000800, 0, 12);
    memset((void*)0x02000300, 0, 0x20);
    *(vu32*)0x02000300 = 0x434E4C54;
    *(vu16*)0x02000304 = 0x1801;
    *(vu32*)0x02000310 = 0x4D454E55;
    DC_FlushAll();
    fifoSendValue32(FIFO_USER_01, MENU_MSG_UNLAUNCH_BOOT);
    while (true) swiWaitForVBlank();
}
