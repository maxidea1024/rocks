/*
 * Rocks configuration of TF-PSA-Crypto (TF_PSA_CRYPTO_USER_CONFIG_FILE, applied after
 * include/psa/crypto_config.h) for the Mbed TLS backend of libcurl.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Several HTTP clients run transfers on their own threads at once; the PSA key store, random
 * generator and certificate state are shared, so they need the pthread mutexes. */
#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_PTHREAD

/* No persistent keys: the default would create key files in the working directory. */
#undef MBEDTLS_PSA_CRYPTO_STORAGE_C
#undef MBEDTLS_PSA_ITS_FILE_C

/* Self tests and key-writing helpers are not used. */
#undef MBEDTLS_SELF_TEST
#undef MBEDTLS_PEM_WRITE_C
#undef MBEDTLS_LMS_C
#undef MBEDTLS_NIST_KW_C
