/*
 Game Categories Light v 1.3
 Copyright (C) 2011, Bubbletune

 This program is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <pspsdk.h>
#include <pspkernel.h>
#include <psprtc.h>
#include "psppaf.h"
#include <string.h>
#include "categories_lite.h"
#include "vshitem.h"
#include "utils.h"
#include "logger.h"
#include "config.h"
#include "pspdefs.h"

typedef struct {
    u32 addr;
    u32 opcode;
} ToggleCategoryPatch;

/* Function pointers */
static int (*CategorizeGame)(void *unk, int folder, int unk2);

/* Global variables */
extern char currfw[5];
int by_category_mode;
extern u32 text_addr_game, text_size_game, text_addr_paf;
//static void *GetSelectionArg;
static void *class_buffer = NULL;
extern char user_buffer[256];

Category *folder_list[2] = { NULL, NULL };

#ifdef BENCHMARK
extern u64 start_mtime;
u64 now_mtime;
double benchmark_result;
extern int display_flag;
#endif

static int (*scePafAddGameItems)(void *unk, int count, void *unk2);

/* How many per-folder lists game_plugin's game list has. Folder mode hands each
   category one list, so this is the hard limit on categories: a ninth category
   on a stock 6.3x/6.6x game_plugin writes past the last list, into whatever
   global follows the object, and the XMB crashes. HijackGameClass raises it
   where it can, to as many as the storage could have categories (see
   CountFolderLists); everything else must stay below it (FolderSlotsLeft). */
#define FOLDER_LISTS_NATIVE 8
#define FOLDER_LISTS_LEAST 32   // never fewer, should the count come up short
static int folder_lists_max = FOLDER_LISTS_NATIVE;

/* Functions */

/* Folder mode: is there room for another category (plus `reserve` more) on the
   storage being read? */
int FolderSlotsLeft(int reserve) {
    return CountCategories(folder_list, global_pos) + reserve <
            folder_lists_max - (int)patches.index[patch_index];
}

/* Last line of defence for the limit above: never hand game_plugin a list
   index it does not have. */
static int CategorizeGameChecked(void *unk, int folder, int unk2) {
    if (folder >= folder_lists_max) {
        kprintf("folder %i is past the %i lists, clamping\n", folder, folder_lists_max);
        folder = folder_lists_max - 1;
    }
    return CategorizeGame(unk, folder, unk2);
}

int CategorizeGamePatched(void *unk, int folder, int unk2) {
    int i;
    u32 folder_table;
    u32 array_addr;
    u32 *array;
    char *title;

    kprintf("FOLDER-FD-9: categorize entry folder=%i loc=%i list=%08X\n",
            folder, global_pos, (u32)folder_list[global_pos]);
    folder_table = *(u32 *) (text_addr_game + patches.struct_addr[patch_index]);
    array_addr = *(u32 *) (folder_table + ((u32) folder << 2));
    array = (u32 *)array_addr;
    kprintf("FOLDER-FD-9: categorize table=%08X array=%08X\n",
            folder_table, array_addr);
    title = (char *) array[68 / 4];
    kprintf("called\n");
    Category *p = GetNextCategory(folder_list, NULL, global_pos);

    for (i = patches.index[patch_index]; p; i++) {
        char *name = &p->name;
        kprintf("name: %s\n", name);
        int len = sce_paf_private_strlen(name);

        if (sce_paf_private_strncmp(name, title, len) == 0) {
            if (title[len] == '/') {
                return CategorizeGameChecked(unk, i, unk2);
            }
        }

        /* Continue walking the list for the storage currently open. The
           original hardcoded Memory Stick location crosses from an ef0 node
           into folder_list[0], so System Storage either miscategorizes after
           its first folder or dereferences a node from the wrong list. */
        p = GetNextCategory(folder_list, p, global_pos);
    }

    /* uncategorized */
    return CategorizeGameChecked(unk, i - 1, unk2);
}

int scePafAddGameItemsPatched(void *unk, int count, void *unk2) {
    kprintf("called, count: %i\n", count);
    if(count == 3) {
        count = CountCategories(folder_list, global_pos);
        kprintf("FOLDER-FD-9: replacing folder count with %i for loc=%i\n",
                count, global_pos);
    }
    return scePafAddGameItems(unk, count, unk2);
}

wchar_t* GetGameSubtitle(void *arg0 UNUSED, SfoInfo *sfo) {
    const char *game_type;
    char subtitle[128];
    char firmware[5];
    char *sfofirm, *sfocat, *sfocode;

    sfofirm = patch_index ? sfo->sfo630.firmware : sfo->sfo620.firmware;
    sfocat = patch_index ? sfo->sfo630.category : sfo->sfo620.category;
    sfocode = patch_index ? sfo->sfo630.gamecode: sfo->sfo620.gamecode;

    kprintf("called\n");

    /* With the games' media, no text over it (see "Media" below) */
    if (patch_index == FW_660 && config.mode >= MODE_FOLDER_MEDIA) {
        ((wchar_t *)user_buffer)[0] = 0;
        return (wchar_t *)user_buffer;
    }

    sce_paf_private_strcpy(firmware, sfofirm);

    if (sce_paf_private_strcmp(sfocat, "EG") == 0) {
        game_type = "PSN Game";

        if (sfofirm[0] == 0) {
            sce_paf_private_strcpy(firmware, "5.00");
        }
    } else if (sce_paf_private_strcmp(sfocat, "ME") == 0) {
        game_type = "PS1 Game";

        if (sfofirm[0] == 0) {
            sce_paf_private_strcpy(firmware, "3.03");
        }
    } else {
        if (sfocode[0] == 0 || sce_paf_private_strcmp(sfocode, "UCJS10041") == 0) {
            game_type = "Homebrew Game";
            sce_paf_private_strcpy(firmware, "2.71");
        } else {
            game_type = "Game";

            if (sfofirm[0] == 0) {
                sce_paf_private_strcpy(firmware, "1.00");
            }
        }
    }

    if (firmware[0] >= currfw[0] && firmware[2] >= currfw[2] && firmware[3] >= currfw[3]) {
        sce_paf_private_snprintf(subtitle, 128, "%s (requires %s)", game_type, firmware);
    } else {
        sce_paf_private_snprintf(subtitle, 128, "%s (for %s - %s)", game_type, firmware, currfw);
    }

#ifdef BENCHMARK
    sce_paf_private_snprintf(subtitle, 128, "Benchmark result: %.4f seconds", benchmark_result);
#endif

    kprintf("Returning %s\n", subtitle);
    gc_utf8_to_unicode((wchar_t*)user_buffer, subtitle);
    return (wchar_t*)user_buffer;
}

wchar_t *GetCategoryTitle(int number) {
    char *name;

#ifdef BENCHMARK
    if(!display_flag) {
        sceRtcGetCurrentTick(&now_mtime);
        benchmark_result = (double)(now_mtime - start_mtime) / sceRtcGetTickResolution();
        display_flag = 1;
    }
#endif

    kprintf("called, number: %i\n", number);
    Category *p = GetNextCategory(folder_list, NULL, global_pos);

    for (int i = patches.index[patch_index]; p; i++) {
        if (i == number) {
            name = &p->name;
            kprintf("Found category: %s\n", name);
            if(sce_paf_private_strncmp(&p->name, "CAT_", 4) == 0) {
                name += 4;
            }
            if(config.catsort && p->mtime != 1) {
                gc_utf8_to_unicode((wchar_t *) user_buffer, name+2);
            } else {
                gc_utf8_to_unicode((wchar_t *) user_buffer, name);
            }
            return (wchar_t *) user_buffer;
        }

        p = GetNextCategory(folder_list, p, global_pos);
    }
    kprintf("Cannot find title\n");
    return NULL;
}

/*
 * 6.60/6.61: more than 8 folders.
 *
 * game_plugin keeps its games in one static object, at data+192 (0x2E990 from
 * the text base), laid out as
 *     +0    vtable, three words of state, 800 bytes of scratch
 *     +816  list of every game
 *     +828  8 lists of 12 bytes each, one per folder
 * and 924 bytes long, with other globals right behind it. Expire-date mode
 * uses lists 0-2 and format mode 3-7; "by category" borrows the expire-date
 * code, so category N lands in list N and the ninth one is out of bounds.
 *
 * The object cannot grow where it is, so move it: build it in a buffer of our
 * own with room for more lists. game_plugin only ever names the object's
 * first 20 bytes (everything else goes through a register holding its
 * address), in the lui/lo16 instruction pairs listed below. They are the
 * module's own relocation entries for that range (72 HI16 + 91 LO16, decoded
 * from the 6.61 game_plugin.prx); the top byte of each entry is the offset
 * into the object that the instruction addresses. Re-pointing all of them is
 * the same as having linked the object somewhere else.
 *
 * Then the seven places that spell out "8 lists" get the new count.
 *
 * Everything is checked against the expected instructions first. If a single
 * word differs (another game_plugin build), nothing is touched and the limit
 * stays 8.
 */
#define GAMELIST_66X_OBJECT 0x2E990
#define GAMELIST_66X_LISTS 828
#define GAMELIST_66X_TEXT_END 0x2E8C8

static const u32 gamelist_hi16_66x[] = {
    0x000012BC, 0x000017A8, 0x0400184C, 0x00001F88, 0x000020A4, 0x000020DC,
    0x00003CB8, 0x000056B8, 0x00005804, 0x000064DC, 0x00006618, 0x000067A8,
    0x00006AC8, 0x00006C84, 0x00007274, 0x000076D4, 0x000077E8, 0x00007948,
    0x00008AD8, 0x0C0098D8, 0x00009B88, 0x1000B610, 0x0000B904, 0x0000BBC8,
    0x0000CF0C, 0x0000D014, 0x0000D0E8, 0x0000D508, 0x0000DCB8, 0x0000E454,
    0x0000ED28, 0x0000EE10, 0x0000F0B8, 0x0000F21C, 0x0000F404, 0x0000F904,
    0x0000F960, 0x0000FE64, 0x0000FE98, 0x0000FEC0, 0x0000FEE8, 0x0000FF10,
    0x0000FF90, 0x0000FFBC, 0x0000FFE0, 0x0001052C, 0x00010B1C, 0x00012948,
    0x0001297C, 0x000129A4, 0x000129CC, 0x000129F4, 0x00012A98, 0x00012AC8,
    0x00012AF0, 0x00012CF0, 0x00012FEC, 0x00012FF4, 0x00013474, 0x00013564,
    0x000136BC, 0x1001445C, 0x000144FC, 0x00014A7C, 0x00015934, 0x00015F9C,
    0x00016AA8, 0x00017568, 0x00018374, 0x00018474, 0x0001847C, 0x00019110,
};

static const u32 gamelist_lo16_66x[] = {
    0x000012C4, 0x0000134C, 0x000014C0, 0x00001508, 0x0000155C, 0x000015C4,
    0x000015D4, 0x000015EC, 0x0000162C, 0x00001678, 0x00001690, 0x000016B4,
    0x000016F8, 0x000017B0, 0x04001854, 0x00001F90, 0x000020AC, 0x000020E4,
    0x00003CBC, 0x00005808, 0x00005C10, 0x000064E0, 0x0000661C, 0x000067AC,
    0x00006AD4, 0x00006C8C, 0x00007278, 0x000076D8, 0x000077EC, 0x0000794C,
    0x00008ADC, 0x0C0098DC, 0x00009B8C, 0x1000B614, 0x0000B908, 0x0000BBCC,
    0x0000CF10, 0x0000D01C, 0x0000D0EC, 0x0000D118, 0x0000D50C, 0x0000D538,
    0x0000DCBC, 0x0000E458, 0x0000E5B0, 0x0000E67C, 0x0000ED2C, 0x0000ED58,
    0x0000EE14, 0x0000EF30, 0x0000F0BC, 0x0000F220, 0x0000F428, 0x0000F468,
    0x0000F908, 0x0000F934, 0x0000F9B0, 0x0000F9BC, 0x0000FE6C, 0x0000FEA0,
    0x0000FEC8, 0x0000FEF0, 0x0000FF18, 0x0000FF98, 0x0000FFC4, 0x0000FFE8,
    0x00010530, 0x00010B24, 0x00012950, 0x00012984, 0x000129AC, 0x000129D4,
    0x000129FC, 0x00012AA0, 0x00012AD0, 0x00012AF8, 0x00012CF4, 0x00012FF8,
    0x00013478, 0x00013568, 0x000136C0, 0x10014460, 0x00014504, 0x00014A8C,
    0x00015938, 0x00015FA0, 0x00016AAC, 0x0001756C, 0x00018378, 0x00018480,
    0x00019118,
};

enum { GAMELIST_LAST, GAMELIST_COUNT, GAMELIST_END };

/* The instructions that spell out the number of folder lists. `opcode` is the
   instruction without its immediate. */
static const struct {
    u32 addr;
    u32 opcode;
    int kind;
} gamelist_count_66x[] = {
    { 0x0001AAC4, 0x24110000, GAMELIST_LAST },  // li $s1, 7: constructor, construct each list
    { 0x0001AAFC, 0x24110000, GAMELIST_LAST },  // li $s1, 7: constructor, empty each list
    { 0x0001B174, 0x24110000, GAMELIST_LAST },  // li $s1, 7: clear
    { 0x0001AF4C, 0x2A420000, GAMELIST_COUNT }, // slti $v0, $s2, 8: remove a game from each list
    { 0x0001AFEC, 0x2A420000, GAMELIST_COUNT }, // slti $v0, $s2, 8: renumber each list after it
    { 0x0001AB68, 0x26500000, GAMELIST_END },   // addiu $s0, $s2, 924: destructor
    { 0x0001ABD8, 0x26500000, GAMELIST_END },   // addiu $s0, $s2, 924: deleting destructor
};

/* The largest count the instructions above can hold: the destructor's addiu
   takes the end of the lists as a signed 16-bit immediate. */
#define GAMELIST_66X_MOST ((0x7FFF - GAMELIST_66X_LISTS) / 12)

/* The moved object, allocated for each game_plugin (HijackGameClass66x) */
static void *gamelist_66x_alloc;

static u32 GameListHi16(u32 addr) {
    return ((addr + 0x8000) >> 16) & 0xFFFF;
}

static u32 GameListCountOpcode(int i, int lists) {
    int imm = lists;

    if (gamelist_count_66x[i].kind == GAMELIST_LAST) {
        imm = lists - 1;
    } else if (gamelist_count_66x[i].kind == GAMELIST_END) {
        imm = GAMELIST_66X_LISTS + lists * 12;
    }
    return gamelist_count_66x[i].opcode | (u32)imm;
}

/* Check (apply == 0) or rewrite (apply == 1) every instruction that refers to
   the game list object at `from` so that it refers to `to`, with `lists`
   folder lists instead of the native 8. Returns 0 on the first instruction
   that is not what it should be. */
static int MoveGameList66x(u32 from, u32 to, int lists, int apply) {
    u32 text_addr = text_addr_game;
    u32 i;

    for (i = 0; i < sizeof(gamelist_hi16_66x) / sizeof(u32); i++) {
        u32 addr = text_addr + (gamelist_hi16_66x[i] & 0x00FFFFFF);
        u32 member = gamelist_hi16_66x[i] >> 24;
        u32 opcode = _lw(addr);

        // lui
        if ((opcode >> 26) != 0x0F || (opcode & 0xFFFF) != GameListHi16(from + member)) {
            kprintf("game list: unexpected hi16 %08X at %08X\n", opcode, addr - text_addr);
            return 0;
        }
        if (apply) {
            _sw((opcode & 0xFFFF0000) | GameListHi16(to + member), addr);
        }
    }

    for (i = 0; i < sizeof(gamelist_lo16_66x) / sizeof(u32); i++) {
        u32 addr = text_addr + (gamelist_lo16_66x[i] & 0x00FFFFFF);
        u32 member = gamelist_lo16_66x[i] >> 24;
        u32 opcode = _lw(addr);
        u32 op = opcode >> 26;

        // addiu, lw, sw
        if ((op != 0x09 && op != 0x23 && op != 0x2B) || (opcode & 0xFFFF) != ((from + member) & 0xFFFF)) {
            kprintf("game list: unexpected lo16 %08X at %08X\n", opcode, addr - text_addr);
            return 0;
        }
        if (apply) {
            _sw((opcode & 0xFFFF0000) | ((to + member) & 0xFFFF), addr);
        }
    }

    for (i = 0; i < sizeof(gamelist_count_66x) / sizeof(gamelist_count_66x[0]); i++) {
        u32 addr = text_addr + gamelist_count_66x[i].addr;

        if (_lw(addr) != GameListCountOpcode(i, FOLDER_LISTS_NATIVE)) {
            kprintf("game list: unexpected count %08X at %08X\n", _lw(addr), addr - text_addr);
            return 0;
        }
        if (apply) {
            _sw(GameListCountOpcode(i, lists), addr);
        }
    }
    return 1;
}

static void HijackGameClass66x(int items) {
    u32 from = text_addr_game + GAMELIST_66X_OBJECT;
    int size = GAMELIST_66X_LISTS + items * 12;
    u32 to;

    if (items > GAMELIST_66X_MOST) {
        items = GAMELIST_66X_MOST;
        size = GAMELIST_66X_LISTS + items * 12;
    }

    /* The last game_plugin, and its game list, are gone. */
    if (gamelist_66x_alloc) {
        sce_paf_private_free(gamelist_66x_alloc);
        gamelist_66x_alloc = NULL;
    }

    if (text_size_game < GAMELIST_66X_TEXT_END || !MoveGameList66x(from, from, items, 0)) {
        kprintf("game list: not hijacked, staying at %i folders\n", folder_lists_max);
        return;
    }

    /* +16 to align it as the original was, +32 for the step below */
    if (!(gamelist_66x_alloc = sce_paf_private_malloc(size + 16 + 32))) {
        kprintf("game list: no memory for %i folders, staying at %i\n", items, folder_lists_max);
        return;
    }
    to = ((u32)gamelist_66x_alloc + 15) & ~15;

    /* An instruction pair is free to load the high half for one member and
       add the low half of another, so all the members that get named (the
       first 20 bytes) must share a high half. */
    if (GameListHi16(to) != GameListHi16(to + 31)) {
        to += 32;
    }

    /* game_plugin has just been loaded: its constructor has not run yet, and
       it expects the zeroed memory the original had. */
    sce_paf_private_memset((void *)to, 0, size);
    MoveGameList66x(from, to, items, 1);
    folder_lists_max = items;
    kprintf("game list: moved to %08X with %i folders\n", to, items);
}

/* Count the directories in `path` on the storage at `location`. */
static int CountFolders(const char *path, int location) {
    static SceIoDirent dir;
    char full_path[16];
    SceUID fd;
    int count = 0;

    sce_paf_private_strcpy(full_path, path);
    SET_DEVICENAME(full_path, location);
    if ((fd = sceIoDopen(full_path)) < 0) {
        return 0;
    }
    sce_paf_private_memset(&dir, 0, sizeof(dir));
    while (sceIoDread(fd, &dir) > 0) {
        if (FIO_S_ISDIR(dir.d_stat.st_mode) && dir.d_name[0] != '.') {
            count++;
        }
    }
    sceIoDclose(fd);
    return count;
}

/* As many folder lists as there could be categories: every folder in /PSP/GAME
   and /ISO might be one, plus Uncategorized, on the storage with the most. Categories that
   appear while this game_plugin is loaded and don't fit are left out
   (FolderSlotsLeft) and are there the next time the Game column loads it. */
static int CountFolderLists(void) {
    int location, most = 0;

    for (location = MEMORY_STICK; location <= INTERNAL_STORAGE; location++) {
        int count = CountFolders("xxx:/PSP/GAME", location) + CountFolders("xxx:/ISO", location);

        if (count > most) {
            most = count;
        }
    }
    most += 1 + patches.index[patch_index];
    kprintf("game list: %i folders could be categories\n", most);
    return most < FOLDER_LISTS_LEAST ? FOLDER_LISTS_LEAST : most;
}

static int AllocCategoryExtras(int slots);

void HijackGameClass(void) {
    int items;

    /* a freshly loaded game_plugin has its own lists again */
    folder_lists_max = FOLDER_LISTS_NATIVE;

    if (patch_index == FW_660) {
        HijackGameClass66x(CountFolderLists());
        AllocCategoryExtras(folder_lists_max);
        return;
    }

    if (patch_index) {
        // 6.3x: SCE gave the class 8 lists of its own, and nobody has moved it yet
        return;
    }
    items = CountFolderLists();

    /* There's a class inside game_plugin_module that is way to small for
     all the crap we want to do. We need to take control of it to supply
     a buffer of the size we really want. */

    u32 text_addr = text_addr_game;
    u32 text_end = text_addr + text_size_game;
    int size = 816 + (items * 12);

    /* Allocate the buffer */
    if (class_buffer) {
        sce_paf_private_free(class_buffer);
    }

    if (!(class_buffer = sce_paf_private_malloc(size))) {
        kprintf("game list: no memory for %i folders, staying at %i\n", items, folder_lists_max);
        return;
    }

    void *original = (void *) (text_addr + 0x2C8E8);

    /* Copy the original to the buffer */
    sce_paf_private_memset(class_buffer, 0, size);

    /* Set a pointer to the buffer */
    *(void **) original = class_buffer;

    /* Patch the size */
    _sh(items - 1, text_addr + 0x197D4);
    _sh(items - 1, text_addr + 0x19ECC);

    /* Hijack the opcodes */
    u32 code = 0x24000000 | ((u32) original & 0xFFFF);

    for (; text_addr < text_end; text_addr += 4) {
        u32 read = _lw(text_addr);

        /* Check for addiu */
        if ((read & 0xFC00FFFF) == code) {
            /* Check if the registers are not $zero */
            if ((read & 0x03E00000) && (read & 0x001F0000)) {
                /* addiu -> lw */
                _sw((read & 0x03FFFFFF) | 0x8C000000, text_addr);
            }
        }
    }

    folder_lists_max = items;
}

ToggleCategoryPatch ToggleCategoryPatches_620[] = {
        /* Force the branch to "msgvideoms_info_expired" */
        { 0x0000EBF0, 0x100000C7 }, // beq $s2, $v0, loc_EF10 -> b loc_EF10
        { 0x00011EA4, 0x10000065 }, // beq $v1, $v0, loc_1203C -> b loc_1203C

        /* Move a value we need later to a callee-saved register */
        { 0x00012040, 0x00608821 }, // lw $a0, 4($v0) -> move $s1, $v1

        /* Patch the call of scePafGetText to GetCategoryTitle */
        { 0x0000EF1C, (u32) GetCategoryTitle }, // jal scePaf_CB608DE5 -> jal GetCategoryTitle
        { 0x0000EF20, 0x26440001 }, // addiu $a1, $a1, -21896 -> addiu $a0, $s2, 1
        { 0x00012048, (u32) GetCategoryTitle }, // jal scePaf_CB608DE5 -> jal GetCategoryTitle
        { 0x0001204C, 0x26240001 }, // addiu $a1, $a1, -21896 -> addiu $a0, $s1, 1

        /* Patch a usually hardcoded value to a dynamic one from earlier in the code */
        { 0x0000EF34, 0x26450001 }, // li $a1, 2 -> addiu $a1, $s2, 1
        { 0x00012060, 0x26250001 }, // li $a1, 2 -> addiu $a1, $s1, 1

        /* Force a branch to be taken regardless of the timelimit situation */
        { 0x00001524, 0x10000012 }, // beqz $v0, loc_1570 -> b loc_1570

        /* Change a call for hardcoded organization to our own category-based one */
        { 0x0001570, (u32) CategorizeGamePatched }, // jal sub_19B5C -> jal CategorizeGamePatched
        { 0x0001528, 0x8E050004 }, // move $a1, $zr -> lw $a1, 4($s0)

        /* Force a branch to be taken regardless of the timelimit situation */
        { 0x0000A52C, 0x100000DC }, // beqz $v0, loc_A8A0 -> b loc_A8A0

        /* Patch the call of scePafGetText to GetGameSubtitle */
        { 0x0000A8AC, (u32) GetGameSubtitle }, // jal scePaf_CB608DE5 -> jal GetGameSubtitle
        { 0x0000A8B0, 0x02402821 }, // addiu $a1, $a1, -21952 -> move $a1, $s2

        /* Patch the call of scePafAddGameItems to change the number */
        { 0x0000DC38, (u32) scePafAddGameItemsPatched }, // jal scePaf_FBC4392D -> jal scePafAddGameItemsPatched

        /* Patch some checks regarding the number of folders */
        { 0x00019940, 0x00000000 }, { 0x00019A18, 0x00000000 }, { 0x00019AE8, 0x00000000 }, { 0x00019B94, 0x10000006 },
};

ToggleCategoryPatch ToggleCategoryPatches_63x[] = {
        /* Change the mode to 'All' in order to avoid all the mess and get to categorizing immediatly */
        { 0x000014C8, 0x10000027 }, // beqz $v1, loc_1568 -> b loc_1568

        /* Change a call for hardcoded organization to our own category-based one */
        { 0x00001568, (u32) CategorizeGamePatched }, // jal sub_1ABF4 -> jal CategorizeGamePatched
        { 0x000014CC, 0x8E050004 }, // li $a1, -1 -> lw $a1, 4($s0)

        /* Patch the call of scePafAddGameItems to change the number */
        { 0x0000E98C, (u32) scePafAddGameItemsPatched }, // jal scePaf_FBC4392D -> jal scePafAddGameItemsPatched

        /* Force the branch to "msgvideoms_info_expired" */
        { 0x0000FDE4, 0x10000019 }, // beq $s3, $v0, loc_FE4C -> b loc_FE4C
        { 0x0001288C, 0x1000001B }, // beq $a0, $v0, loc_128FC -> b loc_128FC

        /* Move a value we need later to a callee-saved register */
        { 0x00012900, 0x00809821 }, // lw $a0, 4($v0) -> move $s3, $a0

        /* Patch the call of scePafGetText to GetCategoryTitle */
        { 0x00012908, (u32) GetCategoryTitle }, // jal scePaf_70082F6F -> jal GetCategoryTitle
        { 0x0001290C, 0x02602021 }, // addiu $a1, $a1, -13004 -> move $a0, $s3
        { 0x0000FE54, (u32) GetCategoryTitle }, // jal scePaf_70082F6F -> jal GetCategoryTitle
        { 0x0000FE58, 0x02602021 }, // addiu $a1, $a1, -13716 -> move $a0, $s3

        /* Patch a usually hardcoded value to a dynamic one from earlier in the code */
        /* Where it gets subtitle from? ;-) */
        { 0x00012920, 0x02602821 }, // li $a1, 1 -> move $a1, $s3
        { 0x0000FE6C, 0x02602821 }, // li $a1, 1 -> move $a1, $s3

        /* Force a branch to be taken regardless of the timelimit situation */
        { 0x0000A0AC, 0x100000D8 }, // beqz $v0, loc_A410 -> b loc_A410

        /* Patch the call of scePafGetText to GetGameSubtitle */
        { 0x0000A420, (u32) GetGameSubtitle }, // jal scePaf_CB608DE5 -> jal GetGameSubtitle
        { 0x0000A424, 0x02602821 }, // addiu $a1, $a1, -21952 -> move $a1, $s3
};

ToggleCategoryPatch ToggleCategoryPatches_66x[] = {
        /* Change the mode to 'All' in order to avoid all the mess and get to categorizing immediatly */
        { 0x000014C8, 0x10000027 }, // beqz $v1, loc_1568 -> b loc_1568

        /* Change a call for hardcoded organization to our own category-based one */
        { 0x00001568, (u32) CategorizeGamePatched }, // jal sub_1AE10 -> jal CategorizeGamePatched
        { 0x000014CC, 0x8E050004 }, // li $a1, -1 -> lw $a1, 4($s0)

        /* Patch the call of scePafAddGameItems to change the number */
        { 0x0000EB10, (u32) scePafAddGameItemsPatched }, // jal scePaf_E219FD72 -> jal scePafAddGameItemsPatched

        /* Force the branch to "msgvideoms_info_expired" */
        { 0x0000FF68, 0x10000019 }, // beq $s3, $v0, loc_FE4C -> b loc_FFD0
        { 0x00012A6C, 0x1000001B }, // beq $a0, $v0, loc_128FC -> b loc_12ADC

        /* Move a value we need later to a callee-saved register */
        { 0x00012AE0, 0x00809821 }, // lw $a0, 4($v0) -> move $s3, $a0

        /* Patch the call of scePafGetText to GetCategoryTitle */
        { 0x00012AE8, (u32) GetCategoryTitle }, // jal scePaf_3874A5F8 -> jal GetCategoryTitle
        { 0x00012AEC, 0x02602021 }, // addiu $a1, $a1, -12268 ->  move $a0, $s3
        { 0x0000FFD8, (u32) GetCategoryTitle }, // jal scePaf_3874A5F8 -> jal GetCategoryTitle
        { 0x0000FFDC, 0x02602021 }, // addiu $a1, $a1, -13828 ->  move $a0, $s3

        /* Patch a usually hardcoded value to a dynamic one from earlier in the code */
        /* Where it gets subtitle from? ;-) */
        { 0x00012B00, 0x02602821 }, // li $a1, 1 -> move $a1, $s3
        { 0x0000FFF0, 0x02602821 }, // li $a1, 1 -> move $a1, $s3

        /* Force a branch to be taken regardless of the timelimit situation */
        { 0x0000A230, 0x100000D8 }, // beqz $v0, loc_A594 -> b loc_A594

        /* Patch the call of scePafGetText to GetGameSubtitle */
        { 0x0000A5A4, (u32) GetGameSubtitle }, // jal scePaf_3874A5F8 -> jal GetGameSubtitle
        { 0x0000A5A8, 0x02602821 }, // addiu $a1, $a1, -13876 -> move $a1, $s3
};

static u32 backup[sizeof(ToggleCategoryPatches_620) / sizeof(ToggleCategoryPatch)];

/*
 * 6.60/6.61: category pictures and game media in the folder view.
 *
 * A folder row of the Game list is made in the row callback at 0xFA0C, which
 * fetches its textures by name with the same scePaf call, four times: the
 * line under the title first, then the folder, its shadow and its focus. The
 * first call is redirected to switch the row of a category with a picture to
 * the Photo style (as photo_browser draws an album), whose second texture,
 * part 1, is the picture, in the middle of the folder's front. A category
 * without a picture gets the folder list's own style back, as its row may be
 * one a picture had. Every folder's name is flagged to scroll when it is too
 * long, as a game's title is.
 *
 * The picture is made by game_plugin's own PNG loader (0x1BDA0, the one that
 * turns ICON0 into a row icon). Called without a cache it returns a texture
 * that nothing else knows about, so it is kept here and released when
 * game_plugin empties its icon cache on the way out (0x1F38).
 *
 * scePaf draws a row's part 1 before its part 0, which would put the picture
 * under the folder, so while there are pictures the call that draws part 0
 * is redirected to draw a category's picture after it. When scePaf puts a row
 * back in place itself -- the folder zooming back in after a folder, a row
 * losing or taking the focus -- it moves a Photo-style row's part 1 3 to the
 * left of where it is set here, so that figure of scePaf's is changed while
 * there are pictures (picture_words_66x), with the state the Photo style puts
 * a row in, which hides its name without the focus.
 *
 * Media: the job that loads PIC1/PIC0/SND0/ICON1 for the focused game is tagged
 * with the list's grouping mode (0xCF64), and both the job and its completion
 * do nothing unless the tag is 0, "All". Tagging the job 0 is enough: it finds
 * the game by its id, not by its place in a folder.
 *
 * Taking the media away again is the game list's own cursor handler
 * (OnCursorMoveListMS, 0xF154) in "All": it fades the media out before the
 * next game's job puts new media in. Nothing of the kind runs when the cursor
 * goes back to the folders, so the handlers that do -- Circle out of a folder
 * (OnCancelListMS), moving between folders (OnCursorMoveListMSFolder) and
 * leaving them (OnFocusLeftListMSFolder) -- are made to clear it, the way
 * 0xF154 and the job's "clear" completion (tag 2) do. A job still on its way
 * when that happens completes as a clear, until a folder is opened again.
 *
 * In "All" the game list shows no text over the media; the folder's game list
 * does, so with media a game row gets no title, no line under it
 * (GetGameSubtitle) and no rule beside it ("tex_line"). As in "All", a game
 * with no PIC0 and no PIC1 gets its title from the job's completion, on the
 * focused row (media_words_66x), with row property 0x35 set: a row like that
 * shows its text only while it has the focus, fading it in and out as the
 * cursor comes and goes. A job for a game the cursor has already left
 * completes as a clear; that is, the cursor has moved since the job started
 * (0xCF80, 0xF194) and the focus is on another game.
 */
#define GP66X_TEXTURE_BY_NAME   0x2A9FC
#define GP66X_HOLDER_SET        0x27BB4
#define GP66X_PNG_TEXTURE       0x1BDA0
#define GP66X_CACHE_CLEAR       0x18FCC
#define GP66X_SURFACE_POOL      0x2EE98
#define GP66X_ICON_SIZE_MAX     0xFA000

/* The list's methods and properties photo_browser uses for an album */
#define LIST_SET_ROW            (112 / 4)
#define LIST_SET_FLAG           (124 / 4)
#define LIST_SET_INT            (128 / 4)
#define LIST_SET_VECTOR         (136 / 4)
#define LIST_SET_TEXTURE        (172 / 4)
#define LIST_ROW_STYLE          52
#define LIST_STYLE_PHOTO        5
#define LIST_STYLE_FOLDER       10      // the folder list's own (0xE3EC)
#define LIST_PART_ICON          0
#define LIST_PART_PICTURE       1
#define LIST_PART_TITLE         4
#define LIST_FLAG_SCROLL        64      // a title too long for its row scrolls with the focus
#define LIST_POSITION           16
#define LIST_SIZE               18
#define LIST_TEXTURE_AREA       23
#define LIST_ROTATION           24

enum { ICON_PATCH_HI16, ICON_PATCH_LO16, ICON_PATCH_ROW, ICON_PATCH_CLEAR };
static const struct {
    u32 addr;
    u32 native;     // opcode expected there, and the offset it loads or calls
    u32 offset;
    int kind;
    u32 patched;    // word to write, but for a call
} icon_patches_66x[] = {
    { 0x0000FA8C, 0x3C060000, 0x2C990, ICON_PATCH_HI16, 0x02603021 },  // lui $a2, "tex_line" -> move $a2, $s3
    { 0x0000FA90, 0x24C60000, 0x2C990, ICON_PATCH_LO16, 0x02203821 },  // addiu $a2, $a2, "tex_line" -> move $a3, $s1
    { 0x0000FA94, 0x0C000000, GP66X_TEXTURE_BY_NAME, ICON_PATCH_ROW, 0 },
    { 0x00001F38, 0x0C000000, GP66X_CACHE_CLEAR, ICON_PATCH_CLEAR, 0 },
};
/* Words changed with the games' media */
static const struct {
    u32 addr;
    u32 native;
    u32 patched;
} media_words_66x[] = {
    /* the media job's tag: always "show" (0), as in "All" */
    { 0x0000CF64, 0xAC450000, 0xAC400000 },     // sw $a1, 0($v0) -> sw $zero, 0($v0)
    /* a game's media done, with no PIC0 or PIC1, its title
       goes up on the row of its place among all the games, in a folder the
       row of another game. Make it the focused row, whose game the job is for
       (MediaDonePatched). */
    { 0x0000C740, 0x8FA304E0, 0x8C83033C },     // lw $v1, 1248($sp) -> lw $v1, 828($a0): the focus
    /* the folder's game list made up as "All" makes up its list (0xE448):
       text on the focused row only */
    { 0x000104DC, 0x2405000B, 0x24050009 },     // li $a1, 11 -> li $a1, 9
};

/* game_plugin's data, from the text base */
#define GP66X_DATA              0x2E8D0
#define GP66X_MEDIA_SHOWS       (GP66X_DATA + 64)     // byte: put the media up once it is set
#define GP66X_VSH_IFACE         (GP66X_DATA + 140)    // vsh's table of functions for plugins
#define GP66X_MEDIA_CTX         (GP66X_DATA + 1964)   // vsh's media of the focused game
#define GP66X_MEDIA_XMB_HIDDEN  (GP66X_DATA + 1975)   // byte: the media hid the rest of the XMB
#define VSH_IFACE_SHOW_XMB      (72 / 4)

#define GP66X_MEDIA_DONE        0xB584      // completion of the media job
#define GP66X_MEDIA_DONE_HI     0x0000CF5C  // lui $t1, %hi(0xB584)
#define GP66X_MEDIA_DONE_LO     0x0000CF78  // addiu $t1, $t1, %lo(0xB584)
#define GP66X_MEDIA_FADE        0x2B154     // vsh_E4CC22EC
#define GP66X_MEDIA_SHOW        0x2B174     // vsh_F51D6775
#define GP66X_MEDIA_PICTURE     0x2B18C     // vsh_FE0BEDD0: 0 PIC1, 1 PIC0
#define GP66X_MEDIA_SOUND       0x2B114     // vsh_AAAB51B9
#define GP66X_MEDIA_MOVIE       0x2B02C     // vsh_1525CE79
#define GP66X_MEDIA_STOP        0x2AE3C     // sceVshBridge_D7D7E7B6
#define GP66X_MEDIA_TAG_SHOW    0
#define GP66X_MEDIA_TAG_CLEAR   2
#define GP66X_GAME_LIST         (GP66X_DATA + 1960)
#define GP66X_FOLDER_LIST       (GP66X_DATA + 1956)
#define GP66X_FOLDER_KIND       (GP66X_DATA + 180)
#define GP66X_FOLDER_GAMES      0x1C324     // as 0xCEB0, the media job's start,
#define GP66X_GAME_NUMBER       0x1ACE4     // finds the focused game
#define GP66X_GAME_ENTRY        0x1B0B4
#define GP66X_GAMES_HI          0xCF0C      // lui $s0, hi: its games (moved or not)
#define GP66X_GAMES_LO          0xCF10      // addiu $s0, $s0, lo
#define LIST_COUNT              816         // a list's rows
#define LIST_FOCUS              828         // its focused row

#define PAF66X_DRAW_PART        0xD9700     // draws a part of a row
#define PAF66X_DRAW_ICON        0x128D24    // the call that draws a row's icon (part 0)
#define DRAWER_PICTURE          224         // a row's part 1
#define DRAWER_STYLE            5544
#define PART_TEXTURE            100         // a part's texture

/* scePaf's words changed while there are pictures */
static const struct {
    u32 addr;
    u32 native;
    u32 patched;
} picture_words_66x[] = {
    /* Where scePaf puts a Photo-style row's picture back itself (the folder
       going back in place, a row losing or taking the focus) it adds
       (-3, -3, 0, 1), which is 3 to the left of photo_browser's own (0, -3).
       x and w get 0 added. */
    { 0x0012504C, 0xE7A10010, 0xAFA00010 },     // swc1 $f1, 16($sp): -3 -> sw $zero, 16($sp)
    { 0x0012505C, 0xE7A0001C, 0xAFA0001C },     // swc1 $f0, 28($sp): 1 -> sw $zero, 28($sp)
    /* A row is drawn picture (part 1) first, then its icon (part 0), which
       puts the picture under the folder. It is not drawn there, but after
       the folder (DrawIconPatched, in place of the call at PAF66X_DRAW_ICON). */
    { 0x001293B0, 0x0040F809, 0x00000000 },     // jalr $v0 -> nop
    /* Switching a row to the Photo style (0x11C4B8) puts it in the state of
       a Photo row (1), whose text shows only with the focus. Put it in the
       folder list's own state (3, as style 10 at 0x11F364): the name dimmed
       without the focus. The value also goes into the flags of the parts it
       sets, where it only marks one more of their figures to be worked out
       again. */
    { 0x0011C4EC, 0x3C130001, 0x3C130003 },     // lui $s3, 1 -> lui $s3, 3
};

/* Calls hooked with the games' media */
enum { CALL_FOLDER_MOVE, CALL_GAMES_CANCEL, CALL_FOLDERS_LEFT, CALL_PAGE_CANCEL,
        CALL_TITLE, CALL_LINE, CALL_LINE_SHADOW, CALL_FOLDER_OPEN, CALL_GAME_MOVE,
        CALL_JOB_START };
static const struct {
    u32 addr;       // a call to target
    u32 target;
    int media;
} list_calls_66x[] = {
    { 0x00010034, 0x09040, 1 }, // OnCursorMoveListMSFolder
    { 0x0000F8D8, 0x0CFC8, 1 }, // OnCancelListMS: back to the folders
    { 0x00010430, 0x0CFC8, 1 }, // OnFocusLeftListMSFolder
    { 0x0000ECFC, 0x0CFC8, 1 }, // OnCancelMS (Circle): back to the folders, or out of them
    { 0x0000A6E8, 0x2ACFC, 1 }, // game row: its title, to wide characters
    { 0x0000A5FC, 0x2A9FC, 1 }, // game row: "tex_line" by name, the line by the title
    { 0x0000A65C, 0x2A9FC, 1 }, // game row: the line's other texture
    { 0x000104C4, 0x2AC04, 1 }, // OnPushMenuListMSFolder: its sound, first thing
    { 0x0000F194, 0x2B154, 1 }, // OnCursorMoveListMS: the media's fade, first thing
    { 0x0000CF80, 0x2AAD4, 1 }, // 0xCEB0: the media job's start
};
static u32 media_done_native[2];


/* The front of the folder: the middle of it at (0, -3), 26 x 15. A picture
   of another shape is made as large as fits in that and stays in the
   middle. */
#define PICTURE_WIDTH           26.0f
#define PICTURE_HEIGHT          15.0f
static const float picture_position[4] = { 0.0f, -3.0f, 0.0f, 1.0f };
static const float picture_area[4] = { 0.0f, 0.0f, 1.0f, 1.0f };

/* One of each per folder list, allocated with them (AllocCategoryExtras).
   scePaf keeps the address of a row's category_icon entry, so they stay put
   until the game_plugin that drew them is gone. */
static void **category_icon;
static u8 *category_icon_tried;
static u16 *category_icon_width;
static u16 *category_icon_height;
static int category_icon_slots;
static void *category_extras;
static int category_icon_size;
static int icons_patched, media_patched, calls_patched;

static int picture_held;

/* scePaf's text, if it was there before this plugin: kuKernelFindModuleByName
   copies the kernel's own SceModule, larger than our SceModule2 */
static u32 FindPaf(void) {
    if (!text_addr_paf) {
        static u8 modbuf[1024];
        SceModule2 *mod = (SceModule2 *)modbuf;

        sce_paf_private_memset(modbuf, 0, sizeof(modbuf));
        if (kuKernelFindModuleByName("scePaf_Module", mod) >= 0) {
            text_addr_paf = mod->text_addr;
        }
    }
    return text_addr_paf;
}

/* In place of scePaf drawing a row's icon: on a row of the folders, the
   category's picture after it, over the folder. Any other row's picture where
   scePaf draws it, before (0x1293B0; not styles 9 and 11, which draw it their
   own way): this is also called for the Photo list's albums. */
static void DrawIconPatched(void *icon, void *a1, void *a2) {
    void (*draw_part)(void *, void *, void *) = (void *)(text_addr_paf + PAF66X_DRAW_PART);
    u8 *drawer = (u8 *)icon - 32;
    void ***picture = *(void ****)(drawer + DRAWER_PICTURE);
    int style = *(int *)(drawer + DRAWER_STYLE);
    void (*draw)(void *, void *, void *) = picture ? (*picture)[8 / 4] : NULL;
    int after = 0;

    if (draw && style == LIST_STYLE_PHOTO) {
        void *texture = *(void **)((u8 *)picture + PART_TEXTURE);
        int i;

        for (i = 0; texture && i < category_icon_slots && !after; i++) {
            after = texture == category_icon[i];
        }
    }
    if (draw && !after && style != 9 && style != 11) {
        draw(picture, a1, a2);
    }
    draw_part(icon, a1, a2);
    if (after) {
        draw(picture, a1, a2);
    }
}

static u32 DrawIconWord(int patched) {
    u32 target = patched ? (u32)DrawIconPatched : text_addr_paf + PAF66X_DRAW_PART;

    return 0x0C000000 | ((target >> 2) & 0x03FFFFFF);   // jal
}

static void SetPafWord(u32 addr, u32 word) {
    _sw(word, addr);
    /* scePaf's code has run before, so by address, the firmware's way */
    sceKernelDcacheWritebackRange((void *)addr, 4);
    sceKernelIcacheInvalidateRange((void *)addr, 4);
}

/* picture_words_66x and the icon's draw: on while there are pictures, off
   again with them */
static void HoldPicturePlace(int hold) {
    int n = sizeof(picture_words_66x) / sizeof(picture_words_66x[0]);
    int i;

    if (hold == picture_held || !FindPaf()) {
        return;
    }
    if (_lw(text_addr_paf + PAF66X_DRAW_ICON) != DrawIconWord(!hold)) {
        return;
    }
    for (i = 0; i < n; i++) {
        if (_lw(text_addr_paf + picture_words_66x[i].addr) !=
                (hold ? picture_words_66x[i].native : picture_words_66x[i].patched)) {
            return;
        }
    }
    for (i = 0; i < n; i++) {
        SetPafWord(text_addr_paf + picture_words_66x[i].addr,
                hold ? picture_words_66x[i].patched : picture_words_66x[i].native);
    }
    SetPafWord(text_addr_paf + PAF66X_DRAW_ICON, DrawIconWord(hold));
    picture_held = hold;
}

static void ReleaseCategoryIcons(void) {
    void (*holder_set)(void **, void *) = (void *)(text_addr_game + GP66X_HOLDER_SET);
    int i;

    for (i = 0; i < category_icon_slots; i++) {
        if (category_icon[i]) {
            holder_set(&category_icon[i], NULL);
        }
        category_icon_tried[i] = 0;
        category_icon_width[i] = 0;
        category_icon_height[i] = 0;
    }
    HoldPicturePlace(0);
}

/* Read a whole file into a new buffer. */
static void *ReadIconData(const char *path) {
    void *data = NULL;
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    int size;

    if (fd >= 0) {
        size = sceIoLseek(fd, 0, PSP_SEEK_END);
        if (size > 0 && size <= GP66X_ICON_SIZE_MAX && (data = sce_paf_private_malloc(size))) {
            sceIoLseek(fd, 0, PSP_SEEK_SET);
            if (sceIoRead(fd, data, size) != size) {
                sce_paf_private_free(data);
                data = NULL;
            }
        }
        sceIoClose(fd);
    }
    if (data) {
        category_icon_size = size;
    }
    return data;
}

/* The picture of a category: ICON0.PNG in its folder. */
static void *ReadCategoryIcon(const char *name) {
    char path[192];

    sce_paf_private_snprintf(path, sizeof(path), "xx0:/PSP/GAME/%s/ICON0.PNG", name);
    SET_DEVICENAME(path, global_pos);
    return ReadIconData(path);
}

static void *GetCategoryIcon(int number) {
    int (*png_texture)(const char *name, void **out, void *pool, void *cache,
            void *data, int size, int kind) = (void *)(text_addr_game + GP66X_PNG_TEXTURE);
    void *pool = *(void **)(text_addr_game + GP66X_SURFACE_POOL);
    Category *p = GetNextCategory(folder_list, NULL, global_pos);
    void *data;
    int i;

    if (number < 0 || number >= category_icon_slots) {
        return NULL;
    }
    if (category_icon_tried[number]) {
        return category_icon[number];
    }
    category_icon_tried[number] = 1;

    for (i = patches.index[patch_index]; p && i != number; i++) {
        p = GetNextCategory(folder_list, p, global_pos);
    }
    /* mtime 1 is "Uncategorized", which has no folder of its own */
    if (!p || p->mtime == 1 || !pool) {
        return NULL;
    }
    if ((data = ReadCategoryIcon(&p->name))) {
        /* its size, from the PNG's header (IHDR) */
        u8 *png = data;
        if (category_icon_size >= 24 && png[12] == 'I' && png[13] == 'H' && png[14] == 'D' && png[15] == 'R') {
            u32 width = (png[16] << 24) | (png[17] << 16) | (png[18] << 8) | png[19];
            u32 height = (png[20] << 24) | (png[21] << 16) | (png[22] << 8) | png[23];
            if (width && height && width <= 0xFFFF && height <= 0xFFFF) {
                category_icon_width[number] = width;
                category_icon_height[number] = height;
            }
        }
        png_texture("gcl_icon", &category_icon[number], pool, NULL, data, category_icon_size, 1);
        sce_paf_private_free(data);
    }
    kprintf("category %i icon: %08X\n", number, (u32)category_icon[number]);
    return category_icon[number];
}

/* In place of scePaf "texture by name" for the first texture of a folder
   row: number is the folder's and list the list it is a row of. */
static void *StartFolderRowPatched(void **out, void *resource, int number, void ***list) {
    void *(*texture_by_name)(void **, void *, const char *) = (void *)(text_addr_game + GP66X_TEXTURE_BY_NAME);
    int (*set_flag)(void *, int, int, int) = (*list)[LIST_SET_FLAG];
    int (*set_row)(void *, int, int) = (*list)[LIST_SET_ROW];
    int part = (number << 16) | LIST_PART_PICTURE;

    /* a long name scrolls, as a game's title does (0xA6B4) */
    set_flag(list, (number << 16) | LIST_PART_TITLE, LIST_FLAG_SCROLL, 1);
    if (GetCategoryIcon(number)) {
        void (*set_texture)(void *, void **, int) = (*list)[LIST_SET_TEXTURE];
        void (*set_int)(void *, int, int, int) = (*list)[LIST_SET_INT];
        void (*set_vector)(void *, int, int, const void *) = (*list)[LIST_SET_VECTOR];
        float size[4] = { PICTURE_WIDTH, PICTURE_HEIGHT, 0.0f, 1.0f };
        int width = category_icon_width[number], height = category_icon_height[number];

        /* as large as fits, its shape kept */
        if (width && height) {
            if (width * PICTURE_HEIGHT > height * PICTURE_WIDTH) {
                size[1] = PICTURE_WIDTH * height / width;
            } else {
                size[0] = PICTURE_HEIGHT * width / height;
            }
        }
        HoldPicturePlace(1);
        set_row(list, (number << 16) | LIST_ROW_STYLE, LIST_STYLE_PHOTO);
        /* the list reads the texture from where it is kept, later */
        set_texture(list, &category_icon[number], part);
        set_int(list, part, LIST_ROTATION, 0);
        set_vector(list, part, LIST_TEXTURE_AREA, picture_area);
        set_vector(list, part, LIST_SIZE, size);
        set_vector(list, part, LIST_POSITION, picture_position);
    } else if (picture_held) {
        /* rows are used again for other folders: one a picture had */
        set_row(list, (number << 16) | LIST_ROW_STYLE, LIST_STYLE_FOLDER);
    }
    return texture_by_name(out, resource, (const char *)(text_addr_game + icon_patches_66x[0].offset));
}

static void ClearIconCachePatched(void *cache) {
    void (*cache_clear)(void *) = (void *)(text_addr_game + GP66X_CACHE_CLEAR);

    ReleaseCategoryIcons();
    cache_clear(cache);
}

static u32 IconPatchWord(int i, int patched) {
    u32 target = text_addr_game + icon_patches_66x[i].offset;

    switch (icon_patches_66x[i].kind) {
    case ICON_PATCH_HI16:
        return patched ? icon_patches_66x[i].patched : (icon_patches_66x[i].native | GameListHi16(target));
    case ICON_PATCH_LO16:
        return patched ? icon_patches_66x[i].patched : (icon_patches_66x[i].native | (target & 0xFFFF));
    case ICON_PATCH_ROW:
        if (patched) {
            target = (u32)StartFolderRowPatched;
        }
        break;
    default:
        if (patched) {
            target = (u32)ClearIconCachePatched;
        }
        break;
    }
    return icon_patches_66x[i].native | ((target >> 2) & 0x03FFFFFF);
}

/* While the folders are showing: a media job that completes then clears. */
static volatile int media_held;

/* Take the focused game's media off the screen, as the game list's cursor
   handler (0xF154) and the job's clear completion do. */
static void ClearGameMedia(void) {
    void (*fade)(void *, float, float) = (void *)(text_addr_game + GP66X_MEDIA_FADE);
    void (*show)(void *, float, float) = (void *)(text_addr_game + GP66X_MEDIA_SHOW);
    void (*picture)(void *, u32 *, int) = (void *)(text_addr_game + GP66X_MEDIA_PICTURE);
    void (*sound)(void *, u32 *, int) = (void *)(text_addr_game + GP66X_MEDIA_SOUND);
    void (*movie)(void *, u32 *) = (void *)(text_addr_game + GP66X_MEDIA_MOVIE);
    void (*stop)(int) = (void *)(text_addr_game + GP66X_MEDIA_STOP);
    void *ctx = *(void **)(text_addr_game + GP66X_MEDIA_CTX);
    u8 *xmb_hidden = (u8 *)(text_addr_game + GP66X_MEDIA_XMB_HIDDEN);
    u32 none;

    if (!ctx) {
        return;
    }
    fade(ctx, 200.0f, 0.0f);
    if (*xmb_hidden) {
        void **iface = *(void ***)(text_addr_game + GP66X_VSH_IFACE);
        void (*show_xmb)(int, float) = iface ? iface[VSH_IFACE_SHOW_XMB] : NULL;

        if (show_xmb) {
            show_xmb(1, 200.0f);
        }
        *xmb_hidden = 0;
    }
    stop(0);
    none = 0;
    picture(ctx, &none, 0);
    none = 0;
    picture(ctx, &none, 1);
    none = 0;
    sound(ctx, &none, 1);
    none = 0;
    movie(ctx, &none);
    if (*(u8 *)(text_addr_game + GP66X_MEDIA_SHOWS)) {
        show(ctx, 200.0f, 0.0f);
    }
}

/* The focused row of the folder's games, or -1 */
static int GameFocus(void) {
    u32 list = *(u32 *)(text_addr_game + GP66X_GAME_LIST);

    return list && _lw(list + LIST_COUNT) ? (int)_lw(list + LIST_FOCUS) : -1;
}

/* The game the cursor is on, found as 0xCEB0 finds it for its media job */
static void *FocusedGame(void) {
    int (*folder_games)(int, int) = (void *)(text_addr_game + GP66X_FOLDER_GAMES);
    int (*game_number)(void *, int, int) = (void *)(text_addr_game + GP66X_GAME_NUMBER);
    void *(*game_entry)(void *, int) = (void *)(text_addr_game + GP66X_GAME_ENTRY);
    void *games = (void *)(((_lw(text_addr_game + GP66X_GAMES_HI) & 0xFFFF) << 16) +
            (s16)(_lw(text_addr_game + GP66X_GAMES_LO) & 0xFFFF));
    u32 folders = *(u32 *)(text_addr_game + GP66X_FOLDER_LIST);
    int folder = folders && _lw(folders + LIST_COUNT) ? (int)_lw(folders + LIST_FOCUS) : -1;
    int number;

    if (!*(u32 *)(text_addr_game + GP66X_GAME_LIST)) {
        return NULL;
    }
    number = folder_games(*(int *)(text_addr_game + GP66X_FOLDER_KIND), folder);
    return game_entry(games, game_number(games, number, GameFocus()));
}

/* How often the cursor has moved (among the games, onto or among the
   folders), and the count each of the last jobs started at */
static volatile u32 cursor_moves;
#define JOBS_KEPT 8
static u32 *job_kept[JOBS_KEPT];
static u32 job_moves[JOBS_KEPT];
static int job_next;

/* In place of the call that starts the media job (0xCEB0) */
static int JobStartPatched(int a0, void *run, u32 *job, int a3, int t0, void *done) {
    int (*start)(int, void *, u32 *, int, int, void *) = (void *)(text_addr_game + list_calls_66x[CALL_JOB_START].target);

    job_kept[job_next] = job;
    job_moves[job_next] = cursor_moves;
    job_next = (job_next + 1) % JOBS_KEPT;
    return start(a0, run, job, a3, t0, done);
}

/* Has the cursor moved since the job started? Yes, for a job not kept. */
static int MovedSinceJob(u32 *job) {
    int i;

    for (i = 0; i < JOBS_KEPT; i++) {
        if (job_kept[i] == job) {
            job_kept[i] = NULL;
            return job_moves[i] != cursor_moves;
        }
    }
    return 1;
}

static int MediaDonePatched(int cancelled, u32 *job, int arg2, int arg3) {
    int (*done)(int, u32 *, int, int) = (void *)(text_addr_game + GP66X_MEDIA_DONE);
    int moved = job ? MovedSinceJob(job) : 0;

    /* a job for a game the cursor has left: take its media away. Not one the
       cursor has stayed on all along: the games found while it ran (ISOs take
       a while) can move the game in the table, so it is no longer where the
       focus says the game is. */
    if (job && (media_held || (job[0] == GP66X_MEDIA_TAG_SHOW && moved &&
            (void *)job[1] != FocusedGame()))) {
        job[0] = GP66X_MEDIA_TAG_CLEAR;
    }
    return done(cancelled, job, arg2, arg3);
}

/* OnCursorMoveListMS: the cursor moves among the games */
static void GameMovePatched(void *ctx, float time, float alpha) {
    void (*fade)(void *, float, float) = (void *)(text_addr_game + list_calls_66x[CALL_GAME_MOVE].target);

    cursor_moves++;
    fade(ctx, time, alpha);
}

/* In place of the call that makes a game row's title into wide characters:
   no title, until the media puts it up (media_words_66x) */
static int GameTitlePatched(u16 *out, int size UNUSED, const char *title UNUSED) {
    out[0] = 0;
    return 0;
}

/* In place of "texture by name" for a game row's line: no line */
static void *GameLinePatched(void **out, void *resource UNUSED, const char *name UNUSED) {
    *out = NULL;
    return out;
}

/* The cursor is back on the folders, or moves among them: take the game's
   media away. */
static void BackOnFolders(void) {
    cursor_moves++;
    media_held = 1;
    ClearGameMedia();
}

static int FolderMovePatched(void *list) {
    int (*native)(void *) = (void *)(text_addr_game + list_calls_66x[CALL_FOLDER_MOVE].target);
    int ret = native(list);

    BackOnFolders();
    return ret;
}

/* OnCancelListMS, OnFocusLeftListMSFolder, OnCancelMS: the cursor leaves the
   games, or the folders */
static int LeaveListPatched(void *page, void *name, int how) {
    int (*native)(void *, void *, int) = (void *)(text_addr_game + list_calls_66x[CALL_GAMES_CANCEL].target);
    int ret = native(page, name, how);

    BackOnFolders();
    return ret;
}

/* A folder opens: its first game's media is coming. Between games the game
   list's cursor handler (0xF154) fades the media out first, which is what
   makes the next game's fade in; do the same here. */
static int FolderOpenPatched(void *a0, void *a1) {
    int (*native)(void *, void *) = (void *)(text_addr_game + list_calls_66x[CALL_FOLDER_OPEN].target);
    void (*fade)(void *, float, float) = (void *)(text_addr_game + GP66X_MEDIA_FADE);
    void *ctx = *(void **)(text_addr_game + GP66X_MEDIA_CTX);

    cursor_moves++;
    media_held = 0;
    if (ctx) {
        fade(ctx, 200.0f, 0.0f);
    }
    return native(a0, a1);
}

static u32 ListCallWord(int i, int patched) {
    static void * const hooks[] = {
        FolderMovePatched, LeaveListPatched, LeaveListPatched, LeaveListPatched,
        GameTitlePatched, GameLinePatched, GameLinePatched, FolderOpenPatched,
        GameMovePatched, JobStartPatched
    };
    u32 target = patched ? (u32)hooks[i] : text_addr_game + list_calls_66x[i].target;

    return 0x0C000000 | ((target >> 2) & 0x03FFFFFF);
}

/* Hook the calls of the mode (and with media, the job's completion). All or
   nothing. Returns 2 with the media, 1 without. */
static int PatchListCalls(int media) {
    u32 done = text_addr_game + GP66X_MEDIA_DONE;
    u32 hook = (u32)MediaDonePatched;
    u32 i;

    if (media && (_lw(text_addr_game + GP66X_MEDIA_DONE_HI) != (0x3C090000 | (((done + 0x8000) >> 16) & 0xFFFF)) ||
            _lw(text_addr_game + GP66X_MEDIA_DONE_LO) != (0x25290000 | (done & 0xFFFF)))) {
        kprintf("game media: unexpected word\n");
        media = 0;
    }
    for (i = 0; media && i < ITEMSOF(media_words_66x); i++) {
        if (_lw(text_addr_game + media_words_66x[i].addr) != media_words_66x[i].native) {
            kprintf("game media: unexpected word at %08X\n", media_words_66x[i].addr);
            media = 0;
        }
    }
    for (i = 0; i < ITEMSOF(list_calls_66x); i++) {
        if ((media || !list_calls_66x[i].media) &&
                _lw(text_addr_game + list_calls_66x[i].addr) != ListCallWord(i, 0)) {
            kprintf("folder list: unexpected word at %08X\n", list_calls_66x[i].addr);
            if (list_calls_66x[i].media) {
                media = 0;
            } else {
                return 0;
            }
        }
    }
    media_held = 0;
    for (i = 0; i < ITEMSOF(list_calls_66x); i++) {
        if (media || !list_calls_66x[i].media) {
            _sw(ListCallWord(i, 1), text_addr_game + list_calls_66x[i].addr);
        }
    }
    if (!media) {
        return 1;
    }
    media_done_native[0] = _lw(text_addr_game + GP66X_MEDIA_DONE_HI);
    media_done_native[1] = _lw(text_addr_game + GP66X_MEDIA_DONE_LO);
    _sw(0x3C090000 | (hook >> 16), text_addr_game + GP66X_MEDIA_DONE_HI);       // lui $t1, hi
    _sw(0x35290000 | (hook & 0xFFFF), text_addr_game + GP66X_MEDIA_DONE_LO);    // ori $t1, $t1, lo
    for (i = 0; i < ITEMSOF(media_words_66x); i++) {
        _sw(media_words_66x[i].patched, text_addr_game + media_words_66x[i].addr);
    }
    return 2;
}

static void UnpatchListCalls(int media) {
    u32 i;

    for (i = 0; i < ITEMSOF(list_calls_66x); i++) {
        if (media || !list_calls_66x[i].media) {
            _sw(ListCallWord(i, 0), text_addr_game + list_calls_66x[i].addr);
        }
    }
    if (media) {
        _sw(media_done_native[0], text_addr_game + GP66X_MEDIA_DONE_HI);
        _sw(media_done_native[1], text_addr_game + GP66X_MEDIA_DONE_LO);
        for (i = 0; i < ITEMSOF(media_words_66x); i++) {
            _sw(media_words_66x[i].native, text_addr_game + media_words_66x[i].addr);
        }
    }
    media_held = 0;
}

/* Called with the "By Category" patches: on puts the pictures (and, if the
   mode asks for it, the media) in, off takes them out again. Nothing is
   written unless every word is the one this was written against. */
static void ToggleCategoryExtras(int on) {
    u32 i;

    if (patch_index != FW_660) {
        return;
    }
    if (on) {
        for (i = 0; i < ITEMSOF(icon_patches_66x); i++) {
            if (_lw(text_addr_game + icon_patches_66x[i].addr) != IconPatchWord(i, 0)) {
                kprintf("category icons: unexpected word at %08X\n", icon_patches_66x[i].addr);
                break;
            }
        }
        if (i == ITEMSOF(icon_patches_66x)) {
            for (i = 0; i < ITEMSOF(icon_patches_66x); i++) {
                _sw(IconPatchWord(i, 1), text_addr_game + icon_patches_66x[i].addr);
            }
            icons_patched = 1;
        }
        calls_patched = PatchListCalls(config.mode >= MODE_FOLDER_MEDIA);
        media_patched = calls_patched == 2;
    } else {
        if (icons_patched) {
            ReleaseCategoryIcons();
            for (i = 0; i < ITEMSOF(icon_patches_66x); i++) {
                _sw(IconPatchWord(i, 0), text_addr_game + icon_patches_66x[i].addr);
            }
            icons_patched = 0;
        }
        if (calls_patched) {
            UnpatchListCalls(media_patched);
            calls_patched = 0;
            media_patched = 0;
        }
    }
}

/* A category's picture and its size, for `slots` folders. */
static int AllocCategoryExtras(int slots) {
    int size = slots * (sizeof(void *) + sizeof(u8) + 2 * sizeof(u16));

    if (!(category_extras = sce_paf_private_malloc(size))) {
        kprintf("category icons: no memory for %i\n", slots);
        return 0;
    }
    sce_paf_private_memset(category_extras, 0, size);
    category_icon = category_extras;
    category_icon_width = (u16 *)(category_icon + slots);
    category_icon_height = category_icon_width + slots;
    category_icon_tried = (u8 *)(category_icon_height + slots);
    category_icon_slots = slots;
    return 1;
}

/* A new game_plugin: whatever the last one held went with it. */
void ResetCategoryExtras(void) {
    HoldPicturePlace(0);
    if (category_extras) {
        sce_paf_private_free(category_extras);
        category_extras = NULL;
    }
    category_icon = NULL;
    category_icon_tried = NULL;
    category_icon_width = NULL;
    category_icon_height = NULL;
    category_icon_slots = 0;
    icons_patched = 0;
    media_patched = 0;
    calls_patched = 0;
    media_held = 0;
    sce_paf_private_memset(job_kept, 0, sizeof(job_kept));
}

/*
 * ToggleCategoryPatch::opcode is overloaded: literal MIPS instructions are
 * stored directly, while these four C callback addresses must be encoded as
 * JAL instructions. The original code guessed which kind it had by checking
 * whether the address began with 0x08. Adrenaline can load this PRX in the
 * 0x09xxxxxx range, so that guess turns a callback pointer into an invalid raw
 * instruction. Identify the callback entries by value instead.
 */
static int IsToggleCategoryCall(u32 opcode) {
    return opcode == (u32)CategorizeGamePatched ||
            opcode == (u32)scePafAddGameItemsPatched ||
            opcode == (u32)GetCategoryTitle ||
            opcode == (u32)GetGameSubtitle;
}

int ToggleCategoryMode(int mode) {
    int total;
    ToggleCategoryPatch *ToggleCategoryPatches;

    kprintf("called, mode: %i\n", mode);

    if (patch_index == 0) {
        ToggleCategoryPatches = ToggleCategoryPatches_620;
        total = sizeof(ToggleCategoryPatches_620) / sizeof(ToggleCategoryPatch);
    } else if (patch_index == 1) {
        ToggleCategoryPatches = ToggleCategoryPatches_63x;
        total = sizeof(ToggleCategoryPatches_63x) / sizeof(ToggleCategoryPatch);
    } else if (patch_index == 2) {
        ToggleCategoryPatches = ToggleCategoryPatches_66x;
        total = sizeof(ToggleCategoryPatches_66x) / sizeof(ToggleCategoryPatch);

    } else {
        return -1;
    }

    kprintf("text_addr: %08X\n", text_addr_game);
    if (by_category_mode == 0 && mode == 1) {
        by_category_mode = 1;
        for (int i = 0; i < total; i++) {
            u32 addr = text_addr_game + ToggleCategoryPatches[i].addr;
            u32 opcode = ToggleCategoryPatches[i].opcode;
            int is_call = IsToggleCategoryCall(opcode);
            backup[i] = _lw(addr);
            kprintf("FOLDER-JAL-FIX-13: patch[%i] addr=%08X old=%08X "
                    "spec=%08X kind=%s\n",
                    i, addr, backup[i], opcode,
                    is_call ? "call" : "word");
            if (is_call) {
                if(opcode == (u32)scePafAddGameItemsPatched) {
                    scePafAddGameItems = (void *)U_EXTRACT_CALL(addr);
                    kprintf("FOLDER-JAL-FIX-13: add-items source=%08X "
                            "is-jal=%i target=%08X\n",
                            backup[i], (backup[i] & 0xFC000000) == 0x0C000000,
                            (u32)scePafAddGameItems);
                } else if(opcode == (u32)CategorizeGamePatched) {
                    CategorizeGame = (void *)U_EXTRACT_CALL(addr);
                    kprintf("FOLDER-JAL-FIX-13: categorize source=%08X "
                            "is-jal=%i target=%08X\n",
                            backup[i], (backup[i] & 0xFC000000) == 0x0C000000,
                            (u32)CategorizeGame);
                }
                MAKE_CALL(addr, opcode);
            } else {
                _sw(opcode, addr);
            }
            kprintf("FOLDER-JAL-FIX-13: patch[%i] live=%08X\n",
                    i, _lw(addr));
        }
        ToggleCategoryExtras(1);
        ClearCachesForUser();
        kprintf("FOLDER-JAL-FIX-13: enabled %i patches\n", total);
        return 0;
    }

    else if (by_category_mode == 1 && mode == 0) {
        by_category_mode = 0;

        for (int i = 0; i < total; i++) {
            kprintf("restoring backup[%i] == %08X, to addr %08X\n", i, backup[i], text_addr_game + ToggleCategoryPatches[i].addr);
            _sw(backup[i], text_addr_game + ToggleCategoryPatches[i].addr);
        }
        ToggleCategoryExtras(0);
        ClearCachesForUser();

        return 0;
    }
    return -1;
}
