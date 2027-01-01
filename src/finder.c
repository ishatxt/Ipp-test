#ifndef _WIN32
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include "finder.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

static int str_ends_with_ci(const char *s, const char *suf) {
    size_t sl = strlen(s);
    size_t su = strlen(suf);
    if (sl < su) return 0;
    s += sl - su;
    for (size_t i = 0; i < su; i++) {
        if (tolower((unsigned char)s[i]) != tolower((unsigned char)suf[i])) {
            return 0;
        }
    }
    return 1;
}

static int should_skip_dir(const char *name) {
    return strcmp(name, ".") == 0 ||
           strcmp(name, "..") == 0 ||
           strcmp(name, ".git") == 0 ||
           strcmp(name, "node_modules") == 0 ||
           strcmp(name, "build") == 0 ||
           strcmp(name, "dist") == 0 ||
           strcmp(name, "__pycache__") == 0;
}

static int should_skip_file(const char *name) {
    return str_ends_with_ci(name, ".o") ||
           str_ends_with_ci(name, ".obj") ||
           str_ends_with_ci(name, ".a") ||
           str_ends_with_ci(name, ".so");
}

int fuzzy_score(const char *pattern, const char *candidate,
                int *pos_out, int max_pos, int *pos_count_out) {
    if (pos_count_out) *pos_count_out = 0;
    if (!pattern || !candidate) return -1;
    size_t plen = strlen(pattern);
    size_t clen = strlen(candidate);
    if (plen == 0) {
        return 0;
    }

    int last_slash = -1;
    for (size_t i = 0; i < clen; i++) {
        if (candidate[i] == '/' || candidate[i] == '\\') last_slash = (int)i;
    }

    /* Greedy-best subsequence scan with boundary, consecutive, and basename bonuses. */
    int score = 0;
    int prev_match = -2;
    int pcount = 0;
    size_t ci = 0;

    for (size_t pi = 0; pi < plen; pi++) {
        unsigned char pch = (unsigned char)tolower((unsigned char)pattern[pi]);
        int best_idx = -1;
        int best_bonus = -10000;

        /* Look ahead for the best matching position that still leaves room for remaining pattern. */
        for (size_t j = ci; j < clen; j++) {
            unsigned char cch = (unsigned char)tolower((unsigned char)candidate[j]);
            if (cch != pch) continue;
            if (clen - j < plen - pi) break;

            int bonus = 0;
            if ((int)j == prev_match + 1) bonus += 24;
            if (j == 0) bonus += 18;
            else {
                char prev = candidate[j - 1];
                if (prev == '/' || prev == '\\') bonus += 20;
                else if (prev == '_' || prev == '-' || prev == '.') bonus += 14;
                else if (islower((unsigned char)prev) && isupper((unsigned char)candidate[j])) bonus += 12;
            }
            if ((int)j > last_slash) bonus += 8;
            if (pattern[pi] == candidate[j]) bonus += 2;
            bonus -= (int)(j - ci);

            if (bonus > best_bonus) {
                best_bonus = bonus;
                best_idx = (int)j;
                /* Take immediately if consecutive match. */
                if ((int)j == prev_match + 1) break;
            }
        }
        if (best_idx < 0) {
            return -1;
        }
        score += 10 + best_bonus;
        prev_match = best_idx;
        ci = (size_t)best_idx + 1;
        if (pos_out && pcount < max_pos) {
            pos_out[pcount++] = best_idx;
        }
    }

    /* Favor shorter paths slightly on ties. */
    score -= (int)(clen / 6);
    if (pos_count_out) *pos_count_out = pcount;
    return score;
}

#ifdef _WIN32
static void walk_dir(Finder *f, const char *dir_rel, int depth) {
    if (f->file_count >= FINDER_MAX_FILES || depth > 8) return;
    char pattern[FINDER_MAX_PATH + 8];
    if (dir_rel[0]) {
        snprintf(pattern, sizeof(pattern), "%s\\*", dir_rel);
    } else {
        snprintf(pattern, sizeof(pattern), "*");
    }
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (f->file_count >= FINDER_MAX_FILES) break;
        const char *name = fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (should_skip_dir(name)) continue;
            char sub[FINDER_MAX_PATH];
            int sw = dir_rel[0] ? snprintf(sub, sizeof(sub), "%s/%s", dir_rel, name)
                                : snprintf(sub, sizeof(sub), "%s", name);
            if (sw < 0 || (size_t)sw >= sizeof(sub)) continue;
            walk_dir(f, sub, depth + 1);
        } else {
            if (should_skip_file(name)) continue;
            char path[FINDER_MAX_PATH];
            int pw = dir_rel[0] ? snprintf(path, sizeof(path), "%s/%s", dir_rel, name)
                                : snprintf(path, sizeof(path), "%s", name);
            if (pw < 0 || (size_t)pw >= sizeof(path)) continue;
            snprintf(f->files[f->file_count++], FINDER_MAX_PATH, "%s", path);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}
#else
static void walk_dir(Finder *f, const char *fs_dir, const char *rel_dir, int depth) {
    if (f->file_count >= FINDER_MAX_FILES || depth > 8) return;
    DIR *dp = opendir(fs_dir);
    if (!dp) return;

    struct dirent *de;
    while ((de = readdir(dp)) != NULL && f->file_count < FINDER_MAX_FILES) {
        const char *name = de->d_name;
        if (should_skip_dir(name)) continue;

        char fs_path[512];
        char rel_path[FINDER_MAX_PATH];
        if (snprintf(fs_path, sizeof(fs_path), "%s/%s", fs_dir, name) >= (int)sizeof(fs_path)) {
            continue;
        }
        if (rel_dir[0]) {
            if (snprintf(rel_path, sizeof(rel_path), "%s/%s", rel_dir, name) >= (int)sizeof(rel_path)) {
                continue;
            }
        } else {
            if (snprintf(rel_path, sizeof(rel_path), "%s", name) >= (int)sizeof(rel_path)) {
                continue;
            }
        }

        struct stat st;
        if (lstat(fs_path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            walk_dir(f, fs_path, rel_path, depth + 1);
        } else if (S_ISREG(st.st_mode)) {
            if (should_skip_file(name)) continue;
            snprintf(f->files[f->file_count++], FINDER_MAX_PATH, "%s", rel_path);
        }
    }
    closedir(dp);
}
#endif

static const Finder *g_sort_finder = NULL;

static int cmp_match(const void *a, const void *b) {
    const FinderMatch *ma = (const FinderMatch *)a;
    const FinderMatch *mb = (const FinderMatch *)b;
    if (ma->score != mb->score) return mb->score - ma->score;
    return strcmp(g_sort_finder->files[ma->file_idx], g_sort_finder->files[mb->file_idx]);
}

void finder_refresh(Finder *f) {
    f->match_count = 0;
    if (!f->files || !f->matches) return;
    for (int i = 0; i < f->file_count; i++) {
        int pos[FINDER_MAX_POS];
        int pc = 0;
        int sc = fuzzy_score(f->query, f->files[i], pos, FINDER_MAX_POS, &pc);
        if (sc >= 0) {
            FinderMatch *m = &f->matches[f->match_count++];
            m->file_idx = i;
            m->score = sc;
            m->match_count = pc;
            if (pc > 0) memcpy(m->match_pos, pos, (size_t)pc * sizeof(int));
        }
    }
    if (f->match_count > 1) {
        g_sort_finder = f;
        qsort(f->matches, (size_t)f->match_count, sizeof(FinderMatch), cmp_match);
    }
    if (f->selected >= f->match_count) {
        f->selected = (f->match_count > 0) ? (f->match_count - 1) : 0;
    }
    if (f->selected < 0) f->selected = 0;
    if (f->selected < f->scroll) f->scroll = f->selected;
}

void finder_free(Finder *f) {
    free(f->files);
    free(f->matches);
    f->files = NULL;
    f->matches = NULL;
    f->open = 0;
    f->file_count = 0;
    f->match_count = 0;
}

void finder_open(Finder *f, const char *root_dir) {
    if (!f->files) {
        f->files = (char (*)[FINDER_MAX_PATH])calloc(FINDER_MAX_FILES, sizeof(*f->files));
    }
    if (!f->matches) {
        f->matches = (FinderMatch *)calloc(FINDER_MAX_FILES, sizeof(FinderMatch));
    }
    if (!f->files || !f->matches) {
        finder_free(f);
        return;
    }
    f->open = 1;
    f->file_count = 0;
    f->query[0] = '\0';
    f->query_len = 0;
    f->selected = 0;
    f->scroll = 0;
    const char *root = (root_dir && root_dir[0]) ? root_dir : ".";
#ifdef _WIN32
    (void)root;
    walk_dir(f, "", 0);
#else
    walk_dir(f, root, "", 0);
#endif
    finder_refresh(f);
}

void finder_close(Finder *f) {
    f->open = 0;
}

void finder_move(Finder *f, int delta) {
    if (f->match_count <= 0) {
        f->selected = 0;
        return;
    }
    f->selected += delta;
    if (f->selected < 0) f->selected = 0;
    if (f->selected >= f->match_count) f->selected = f->match_count - 1;
}

const char *finder_selected_path(const Finder *f) {
    if (!f->open || f->match_count <= 0 || f->selected < 0 || f->selected >= f->match_count) {
        return NULL;
    }
    return f->files[f->matches[f->selected].file_idx];
}
