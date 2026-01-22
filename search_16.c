#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define STRING_LEN 15
#define MAX_STRINGS 1000000

#define SIZE_L 1000000
#define SIZE_R 10000000

typedef struct
{
  int key;
  int id;
} Entry;

// グローバル変数
static int db_count;
static char (*db_strs)[STRING_LEN + 1];
static uint64_t *signatures; // 文字カウント情報

// インデックス用
static int *start_L;
static int *count_L;
static Entry *entries_L;
static long num_entries_L;

static int *start_R;
static int *count_R;
static Entry *entries_R;
static long num_entries_R;

// 探索状態管理
static int *visited;
static int query_id = 0;
static int found_match = 0;

// Branchless abs function
static inline int fast_abs(int v)
{
  int mask = v >> 31;
  return (v ^ mask) - mask;
}

// -----------------------------------------------------------
// Pack Helper
// -----------------------------------------------------------
static inline int pack(const char *s, int start, int len, int skip_idx)
{
  int val = 0;
  int chars_needed = len;
  for (int i = 0; chars_needed > 0; i++)
  {
    if (i == skip_idx)
      continue;
    val = val * 10 + (s[start + i] - 'A');
    chars_needed--;
  }
  return val;
}

// -----------------------------------------------------------
// Signature Logic
// -----------------------------------------------------------
static inline uint64_t calc_signature(const char *s)
{
  uint64_t sig = 0;
  for (int i = 0; i < STRING_LEN; i++)
  {
    sig += (1ULL << (4 * (s[i] - 'A')));
  }
  return sig;
}

static inline int diff_signature(uint64_t sig_a, uint64_t sig_b)
{
  int diff = 0;
#define DIFF_CHAR(shift) \
  diff += fast_abs(((int)(sig_a >> shift) & 0xF) - ((int)(sig_b >> shift) & 0xF));

  DIFF_CHAR(0);
  DIFF_CHAR(4);
  DIFF_CHAR(8);
  DIFF_CHAR(12);
  DIFF_CHAR(16);
  DIFF_CHAR(20);
  DIFF_CHAR(24);
  DIFF_CHAR(28);
  DIFF_CHAR(32);
  DIFF_CHAR(36);

  return diff;
}

// -----------------------------------------------------------
// Optimized Edit Distance (Max 3)
// -----------------------------------------------------------
static inline int check_ed(const char *s1, const char *s2)
{
  int dp[STRING_LEN + 1];

  for (int j = 0; j <= STRING_LEN; j++)
    dp[j] = j;

  for (int i = 1; i <= STRING_LEN; i++)
  {
    int prev = dp[0];
    dp[0] = i;
    int min_val = i;

    for (int j = 1; j <= STRING_LEN; j++)
    {
      int temp = dp[j];
      int cost = (s1[i - 1] == s2[j - 1]) ? 0 : 1;

      int v = dp[j - 1] + 1;
      if (temp + 1 < v)
        v = temp + 1;
      if (prev + cost < v)
        v = prev + cost;

      dp[j] = v;
      prev = temp;

      if (v < min_val)
        min_val = v;
    }
    if (min_val > 3)
      return 0;
  }
  return (dp[STRING_LEN] <= 3);
}

// -----------------------------------------------------------
// Hamming Distance Check (Max 3) - NEW Optimized check
// -----------------------------------------------------------
// シグネチャ差が6の場合（置換のみの可能性がある場合）に使用
static inline int check_hamming(const char *s1, const char *s2)
{
  int diff = 0;
  // ループ展開で高速化
  if (s1[0] != s2[0])
    diff++;
  if (s1[1] != s2[1])
    diff++;
  if (s1[2] != s2[2])
    diff++;
  if (s1[3] != s2[3])
    diff++;
  if (diff > 3)
    return 0; // 早期リターン

  if (s1[4] != s2[4])
    diff++;
  if (s1[5] != s2[5])
    diff++;
  if (s1[6] != s2[6])
    diff++;
  if (s1[7] != s2[7])
    diff++;
  if (diff > 3)
    return 0;

  if (s1[8] != s2[8])
    diff++;
  if (s1[9] != s2[9])
    diff++;
  if (s1[10] != s2[10])
    diff++;
  if (s1[11] != s2[11])
    diff++;
  if (diff > 3)
    return 0;

  if (s1[12] != s2[12])
    diff++;
  if (s1[13] != s2[13])
    diff++;
  if (s1[14] != s2[14])
    diff++;

  return (diff <= 3);
}

// -----------------------------------------------------------
// Candidate Checking
// -----------------------------------------------------------
static uint64_t current_query_sig;
static char *current_query_str;

static inline void check_candidates_L(int key)
{
  if (found_match)
    return;

  int cnt = count_L[key];
  if (cnt == 0)
    return;

  int idx = start_L[key];
  Entry *ent = &entries_L[idx];

  for (int i = 0; i < cnt; i++)
  {
    int db_id = ent[i].id;

    if (visited[db_id] != query_id)
    {
      visited[db_id] = query_id;

      // シグネチャ差分の計算
      int sig_diff = diff_signature(signatures[db_id], current_query_sig);

      // 閾値判定
      if (sig_diff > 6)
      {
        continue;
      }

      // 【改善点】 差分が6なら置換のみ -> ハミング距離で高速判定
      // 差分が偶数しかあり得ないため、sig_diff == 6 か sig_diff < 6 (0,2,4) に分岐
      if (sig_diff == 6)
      {
        if (check_hamming(db_strs[db_id], current_query_str))
        {
          found_match = 1;
          return;
        }
      }
      else
      {
        // 差分が0, 2, 4の場合は挿入・削除の可能性があるためDPを実行
        if (check_ed(db_strs[db_id], current_query_str))
        {
          found_match = 1;
          return;
        }
      }
    }
  }
}

static inline void check_candidates_R(int key)
{
  if (found_match)
    return;

  int cnt = count_R[key];
  if (cnt == 0)
    return;

  int idx = start_R[key];
  Entry *ent = &entries_R[idx];

  for (int i = 0; i < cnt; i++)
  {
    int db_id = ent[i].id;

    if (visited[db_id] != query_id)
    {
      visited[db_id] = query_id;

      int sig_diff = diff_signature(signatures[db_id], current_query_sig);

      if (sig_diff > 6)
      {
        continue;
      }

      // 【改善点】 Check Lと同様の最適化
      if (sig_diff == 6)
      {
        if (check_hamming(db_strs[db_id], current_query_str))
        {
          found_match = 1;
          return;
        }
      }
      else
      {
        if (check_ed(db_strs[db_id], current_query_str))
        {
          found_match = 1;
          return;
        }
      }
    }
  }
}

// -----------------------------------------------------------
// Lookup Builder
// -----------------------------------------------------------
void build_lookup(Entry *entries, long num, int table_size, int **start_out, int **count_out)
{
  *start_out = malloc(table_size * sizeof(int));
  *count_out = calloc(table_size, sizeof(int));
  memset(*start_out, -1, table_size * sizeof(int));

  for (long i = 0; i < num; i++)
  {
    int k = entries[i].key;
    if ((*count_out)[k] == 0)
    {
      (*start_out)[k] = i;
    }
    (*count_out)[k]++;
  }
}

// -----------------------------------------------------------
// Main
// -----------------------------------------------------------
int main(int argc, char *argv[])
{
  if (argc < 3)
    return 1;

  // --- 1. Load Index ---
  FILE *idx_fp = fopen(argv[2], "rb");
  if (!idx_fp)
    return 1;

  fread(&db_count, sizeof(int), 1, idx_fp);

  db_strs = malloc((MAX_STRINGS + 1) * (STRING_LEN + 1));
  fread(db_strs, STRING_LEN + 1, db_count, idx_fp);

  signatures = malloc(MAX_STRINGS * sizeof(uint64_t));
  fread(signatures, sizeof(uint64_t), db_count, idx_fp);

  fread(&num_entries_L, sizeof(long), 1, idx_fp);
  entries_L = malloc(num_entries_L * sizeof(Entry));
  fread(entries_L, sizeof(Entry), num_entries_L, idx_fp);

  fread(&num_entries_R, sizeof(long), 1, idx_fp);
  entries_R = malloc(num_entries_R * sizeof(Entry));
  fread(entries_R, sizeof(Entry), num_entries_R, idx_fp);

  fclose(idx_fp);

  // --- 2. Build Lookup Tables ---
  build_lookup(entries_L, num_entries_L, SIZE_L, &start_L, &count_L);
  build_lookup(entries_R, num_entries_R, SIZE_R, &start_R, &count_R);

  visited = calloc(MAX_STRINGS, sizeof(int));

  // --- 3. Process Queries ---
  FILE *q_fp = fopen(argv[1], "r");
  char line[64];

  char out_buffer[65536];
  setvbuf(stdout, out_buffer, _IOFBF, sizeof(out_buffer));

  current_query_str = db_strs[MAX_STRINGS];

  while (fgets(line, sizeof(line), q_fp))
  {
    int len = strlen(line);
    if (len > 0 && line[len - 1] == '\n')
      line[--len] = '\0';
    if (len == 0)
      continue;

    strcpy(current_query_str, line);

    query_id++;
    found_match = 0;

    current_query_sig = calc_signature(current_query_str);

    // --- Left Index Check ---
    for (int k = 0; k < 7; k++)
      check_candidates_L(pack(current_query_str, 0, 6, k));
    if (found_match)
      goto DONE;

    for (int k = 0; k < 7; k++)
      check_candidates_L(pack(current_query_str, 1, 6, k));
    if (found_match)
      goto DONE;

    check_candidates_L(pack(current_query_str, 0, 6, -1));
    if (found_match)
      goto DONE;

    // --- Right Index Check ---
    for (int k = 0; k < 8; k++)
      check_candidates_R(pack(current_query_str, 7, 7, k));
    if (found_match)
      goto DONE;

    for (int k = 0; k < 8; k++)
      check_candidates_R(pack(current_query_str, 6, 7, k));
    if (found_match)
      goto DONE;

    check_candidates_R(pack(current_query_str, 8, 7, -1));

  DONE:
    putc(found_match ? '1' : '0', stdout);
  }
  putc('\n', stdout);

  return 0;
}