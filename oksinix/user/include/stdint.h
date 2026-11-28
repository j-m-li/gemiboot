#ifndef _STDINT_H
#define _STDINT_H

typedef signed char int8_t;
typedef unsigned char uint8_t;
typedef short int16_t;
typedef unsigned short uint16_t;
typedef int int32_t;
typedef unsigned int uint32_t;
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__CCIA__) && !defined(__CC90__)
__extension__ typedef long long int64_t;
__extension__ typedef unsigned long long uint64_t;
#else
typedef long long int64_t;
typedef unsigned long long uint64_t;
#endif
typedef int intptr_t;
typedef unsigned int uintptr_t;

#endif
