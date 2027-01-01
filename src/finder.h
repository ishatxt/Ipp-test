#ifndef IPP_FINDER_H
#define IPP_FINDER_H

#include <stddef.h>

#define FINDER_MAX_FILES 2048
#define FINDER_MAX_PATH  256
#define FINDER_MAX_POS   64

typedef struct {
    int file_idx;
    int score;
    int match_pos[FINDER_MAX_POS];
    int match_count;
} FinderMatch;

typedef struct {
    int open;
    char (*files)[FINDER_MAX_PATH];
    int file_count;

    char query[128];
    size_t query_len;

    FinderMatch *matches;
    int match_count;
    int selected;
    int scroll;
} Finder;

/* Pure fuzzy matcher (also unit-tested directly). Returns score >= 0 on match, -1 on miss. */
int fuzzy_score(const char *pattern, const char *candidate,
                int *pos_out, int max_pos, int *pos_count_out);

void finder_open(Finder *f, const char *root_dir);
void finder_close(Finder *f);
void finder_free(Finder *f);
void finder_refresh(Finder *f);
void finder_move(Finder *f, int delta);
const char *finder_selected_path(const Finder *f);

#endif
