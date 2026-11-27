/* mbedTLS 2.28 configuration for XenonNow on the Xbox 360 SDK, applied on top of the default config.h */

/* No BSD sockets, filesystem or clock for mbedTLS: net.cpp does the sockets and the console has no trustworthy
 * wall clock, so certificate dates aren't checked (the chain and host name still are). */
#undef MBEDTLS_NET_C
#undef MBEDTLS_TIMING_C
#undef MBEDTLS_FS_IO
#undef MBEDTLS_HAVE_TIME
#undef MBEDTLS_HAVE_TIME_DATE

/* Entropy comes from XeCryptRandom through mbedtls_hardware_poll() in net.cpp */
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT

/* Client only, no x86 or VIA code, no self tests */
#undef MBEDTLS_SSL_SRV_C
#undef MBEDTLS_SSL_COOKIE_C
#undef MBEDTLS_SSL_TICKET_C
#undef MBEDTLS_THREADING_C
#undef MBEDTLS_AESNI_C
#undef MBEDTLS_PADLOCK_C
#undef MBEDTLS_SELF_TEST
#undef MBEDTLS_HAVEGE_C

/* The PSA crypto API and its key storage are unused */
#undef MBEDTLS_PSA_CRYPTO_C
#undef MBEDTLS_PSA_CRYPTO_STORAGE_C
#undef MBEDTLS_PSA_ITS_FILE_C

/* DTLS-SRTP (use_srtp) for the WebRTC media keys */
#define MBEDTLS_SSL_DTLS_SRTP

/* Big enough for every record NVIDIA's servers send */
#define MBEDTLS_SSL_MAX_CONTENT_LEN 16384
