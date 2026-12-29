/*************************************************************************************************************************************
@file Platform_types.h
@version 1.1.0
@brief AUTOSAR Base - Platform Types definition.
@details Fixed-width integer types backed by <stdint.h> so host (x86-64 LP64) and target (ARM Cortex-M ILP32) match widths.
*************************************************************************************************************************************/
#ifndef PLATFORM_TYPES_H
#define PLATFORM_TYPES_H

#include <stdint.h>

/*==================================================================================================
*                               SOURCE FILE VERSION INFORMATION
==================================================================================================*/
#define PLATFORM_VENDOR_ID                      43
#define PLATFORM_AR_RELEASE_MAJOR_VERSION       4
#define PLATFORM_AR_RELEASE_MINOR_VERSION       4
#define PLATFORM_AR_RELEASE_REVISION_VERSION    0
#define PLATFORM_SW_MAJOR_VERSION               1
#define PLATFORM_SW_MINOR_VERSION               1
#define PLATFORM_SW_PATCH_VERSION               0

/*==================================================================================================
*                                       TYPE DEFINITIONS
==================================================================================================*/
#define CPU_TYPE_8      8
#define CPU_TYPE_16     16
#define CPU_TYPE_32     32
#define CPU_TYPE_64     64

#define MSB_FIRST       0
#define LSB_FIRST       1

#define HIGH_BYTE_FIRST 0
#define LOW_BYTE_FIRST  1

typedef unsigned char boolean;

#ifndef TRUE
    #define TRUE  1U
#endif
#ifndef FALSE
    #define FALSE 0U
#endif

/* Fixed-width unsigned types (safe across 32-bit ARM and 64-bit host) */
typedef uint8_t  uint8;
typedef uint16_t uint16;
typedef uint32_t uint32;
typedef uint64_t uint64;

/* Fixed-width signed types */
typedef int8_t   sint8;
typedef int16_t  sint16;
typedef int32_t  sint32;
typedef int64_t  sint64;

/* Pointer-sized integer type for stack/address arithmetic (32-bit on ARM, 64-bit on x86-64) */
typedef uintptr_t os_addr_t;

/* Unsigned least types */
typedef uint_least8_t  uint8_least;
typedef uint_least16_t uint16_least;
typedef uint_least32_t uint32_least;

/* Signed least types */
typedef int_least8_t  sint8_least;
typedef int_least16_t sint16_least;
typedef int_least32_t sint32_least;

/* Float types */
typedef float  float32;
typedef double float64;

/* Pointer types */
typedef void*       VoidPtr;
typedef const void* ConstVoidPtr;

#if defined(__LP64__) || defined(_WIN64)
#define CPU_TYPE        CPU_TYPE_64
#else
#define CPU_TYPE        CPU_TYPE_32
#endif

#define CPU_BIT_ORDER   (LSB_FIRST)
#define CPU_BYTE_ORDER  (LOW_BYTE_FIRST)

#endif /* PLATFORM_TYPES_H */
