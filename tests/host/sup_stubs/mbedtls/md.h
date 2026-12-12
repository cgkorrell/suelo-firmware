#pragma once
#include <openssl/hmac.h>
constexpr int MBEDTLS_MD_SHA256=1;
inline const EVP_MD* mbedtls_md_info_from_type(int){return EVP_sha256();}
inline int mbedtls_md_hmac(const EVP_MD* md,const unsigned char* k,size_t kn,const unsigned char* b,size_t n,unsigned char* out){unsigned int len=0;return HMAC(md,k,int(kn),b,n,out,&len)&&len==32?0:-1;}
