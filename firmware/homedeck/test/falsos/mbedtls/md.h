#pragma once
#include <stddef.h>
typedef int mbedtls_md_type_t; typedef struct { int x; } mbedtls_md_info_t;
#define MBEDTLS_MD_SHA256 0
static inline const mbedtls_md_info_t *mbedtls_md_info_from_type(mbedtls_md_type_t t){(void)t;return 0;}
static inline int mbedtls_md_hmac(const mbedtls_md_info_t *i,const unsigned char *k,size_t kl,const unsigned char *m,size_t ml,unsigned char *o){(void)i;(void)k;(void)kl;(void)m;(void)ml;(void)o;return -1;}
