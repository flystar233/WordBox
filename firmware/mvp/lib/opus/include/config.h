/* 给 ESP32-C3 用的 libopus 配置：定点、不要浮点 API、不要 malloc 特例 */
#define FIXED_POINT 1
#define DISABLE_FLOAT_API 1
#define OPUS_BUILD 1
#define VAR_ARRAYS 1
#define USE_ALLOCA 0
#define CPU_INFO_BY_C 1
#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_STRINGS_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_LRINT 1
#define HAVE_LRINTF 1
#define PACKAGE_VERSION "1.1.2"
#define OPUS_VERSION "1.1.2"