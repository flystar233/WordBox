// 词库（全局词典）+ 书目录 + 读音包目录 + 例句，全部按分区读
#pragma once
#include <stdint.h>
#include <stdbool.h>

bool db_open();                 // 词典 + 书目录 + 例句分区（缺例句不算失败）
int db_count();                 // 当前这本书的词数
bool db_get(int i, const char **w, const char **ph, const char **cn);
uint32_t db_crc();
unsigned dict_count();
uint32_t dict_index(int i);
bool dict_is_basic_english(uint32_t word);
int book_read_words(int start, uint32_t *out, int count);
int book_read_words_for(int book, int start, uint32_t *out, int count);

// 书
int books_count();
const char *book_tag(int i);
const char *book_name(int i);
int book_words(int i);
uint8_t book_lang(int i);
bool book_has_audio(int i);
void db_refresh_audio();
bool book_select(int i);
int book_current();

// 读音（当前书对应的包）
int pack_frames(int i);
bool pack_frame(int i, int k, const uint8_t **data, int *len);
int pack_skip();
int pack_count();
uint32_t pack_crc();
bool pack_ready();

bool examples_open();

// 例句（只有有例句的书才有）
bool examples_get(int i, char *out, uint32_t capacity);
