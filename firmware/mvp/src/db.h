// 词库 + 读音包的读取（都从 flash 分区 mmap 进来，不用拷贝）
#pragma once
#include <stdint.h>
#include <stdbool.h>

bool db_open();                      // 词库分区
bool pack_open();                    // 读音包分区
int db_count();
// 取第 i 个词：w / ph / cn 用指针返回（指向 mmap 区，不用释放）
bool db_get(int i, const char **w, const char **ph, const char **cn);
bool examples_open();
bool examples_get(int i, char *out, uint32_t capacity);
// 读音包：第 i 个词的包数；每包长度和指针
int pack_count();
int pack_frames(int i);
bool pack_frame(int i, int k, const uint8_t **data, int *len);
int pack_skip();                     // 开头要丢掉的样本数
uint32_t db_crc();
uint32_t pack_crc();
