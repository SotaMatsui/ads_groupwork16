#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define STRING_LEN 15
#define MAX_STRINGS 1000000

#define L_LEN 7
#define R_LEN 8
#define KEY_L_LEN 6
#define KEY_R_LEN 7

#define SIZE_L 1000000
#define SIZE_R 10000000

typedef struct
{
  int key;
  int id;
} Entry;

static char (*db_strs)[STRING_LEN + 1];
static uint64_t *signatures; // 文字カウント情報を格納する配列
static int db_count = 0;

// Pack string to int (Base 10)
static inline int pack(const char *s, int start, int len, int skip_idx)
{
  int val = 0;
  int chars_processed = 0;
  for (int i = 0;; i++)
  {
    if (chars_processed == len)
      break;
    if (i == skip_idx)
      continue;
    val = val * 10 + (s[start + i] - 'A');
    chars_processed++;
  }
  return val;
}

// 文字列比較関数（qsort用）
int cmp_str(const void *a, const void *b)
{
  return strcmp((const char *)a, (const char *)b);
}

// Entry比較関数
int cmp_entry(const void *a, const void *b)
{
  int k = ((Entry *)a)->key - ((Entry *)b)->key;
  if (k != 0)
    return k;
  return ((Entry *)a)->id - ((Entry *)b)->id;
}

// 文字列からSignature（文字カウントパック）を生成
// A-J (10文字) なので、各文字4bit (0-15までカウント可) 割り当てれば 40bit で収まる
static inline uint64_t calc_signature(const char *s)
{
  uint64_t sig = 0;
  for (int i = 0; i < STRING_LEN; i++)
  {
    int char_idx = s[i] - 'A';
    // 各文字のカウンタ位置に 1 を加算 (1ULL << (4 * char_idx))
    sig += (1ULL << (4 * char_idx));
  }
  return sig;
}

// Global arrays
static Entry *entries_L;
static Entry *entries_R;

int main(int argc, char *argv[])
{
  if (argc < 2)
    return 1;
  FILE *fp = fopen(argv[1], "r");
  if (!fp)
    return 1;

  db_strs = malloc(MAX_STRINGS * (STRING_LEN + 1));
  signatures = malloc(MAX_STRINGS * sizeof(uint64_t)); // メモリ確保
  entries_L = malloc(MAX_STRINGS * L_LEN * sizeof(Entry));
  entries_R = malloc(MAX_STRINGS * R_LEN * sizeof(Entry));

  if (!db_strs || !signatures || !entries_L || !entries_R)
  {
    fprintf(stderr, "Memory alloc failed\n");
    return 1;
  }

  char line[64];
  while (fgets(line, sizeof(line), fp) && db_count < MAX_STRINGS)
  {
    int len = strlen(line);
    if (len > 0 && line[len - 1] == '\n')
      line[--len] = '\0';
    if (len == 0)
      continue;
    strcpy(db_strs[db_count], line);
    db_count++;
  }
  fclose(fp);

  // DBをソートして、類似文字列をメモリ上で隣接させる
  qsort(db_strs, db_count, STRING_LEN + 1, cmp_str);

  // ソート済みDBに対してSignatureを計算
  for (int i = 0; i < db_count; i++)
  {
    signatures[i] = calc_signature(db_strs[i]);
  }

  // 1. Generate Left Deletion Keys (len 6)
  long idx_L = 0;
  for (int i = 0; i < db_count; i++)
  {
    for (int k = 0; k < L_LEN; k++)
    {
      entries_L[idx_L].key = pack(db_strs[i], 0, KEY_L_LEN, k);
      entries_L[idx_L].id = i;
      idx_L++;
    }
  }

  // 2. Generate Right Deletion Keys (len 7)
  long idx_R = 0;
  for (int i = 0; i < db_count; i++)
  {
    for (int k = 0; k < R_LEN; k++)
    {
      entries_R[idx_R].key = pack(db_strs[i], 7, KEY_R_LEN, k);
      entries_R[idx_R].id = i;
      idx_R++;
    }
  }

  // 3. Sort Entries
  qsort(entries_L, idx_L, sizeof(Entry), cmp_entry);
  qsort(entries_R, idx_R, sizeof(Entry), cmp_entry);

  // 4. Write to disk
  // DB Count
  fwrite(&db_count, sizeof(int), 1, stdout);
  // DB Strings
  fwrite(db_strs, STRING_LEN + 1, db_count, stdout);

  // 【追加出力】 Signatures
  fwrite(signatures, sizeof(uint64_t), db_count, stdout);

  // Index L
  fwrite(&idx_L, sizeof(long), 1, stdout);
  fwrite(entries_L, sizeof(Entry), idx_L, stdout);

  // Index R
  fwrite(&idx_R, sizeof(long), 1, stdout);
  fwrite(entries_R, sizeof(Entry), idx_R, stdout);

  free(db_strs);
  free(signatures);
  free(entries_L);
  free(entries_R);

  return 0;
}