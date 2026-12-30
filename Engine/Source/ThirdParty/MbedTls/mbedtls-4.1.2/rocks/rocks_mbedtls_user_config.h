/*
 * Rocks configuration of the Mbed TLS TLS/X.509 library (MBEDTLS_USER_CONFIG_FILE, applied after
 * include/mbedtls/mbedtls_config.h). Mbed TLS is only the TLS backend of libcurl (HTTP client on
 * macOS and Android): a TLS 1.2/1.3 client that verifies server certificates against the system
 * CA store. Server side, DTLS, sockets and certificate writing are not built.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* libcurl owns the sockets and the timers. */
#undef MBEDTLS_NET_C
#undef MBEDTLS_TIMING_C

/* Client only, no DTLS. */
#undef MBEDTLS_SSL_SRV_C
#undef MBEDTLS_SSL_CACHE_C
#undef MBEDTLS_SSL_COOKIE_C
#undef MBEDTLS_SSL_TICKET_C
#undef MBEDTLS_SSL_PROTO_DTLS
#undef MBEDTLS_SSL_DTLS_ANTI_REPLAY
#undef MBEDTLS_SSL_DTLS_CLIENT_PORT_REUSE
#undef MBEDTLS_SSL_DTLS_CONNECTION_ID
#undef MBEDTLS_SSL_DTLS_HELLO_VERIFY
#undef MBEDTLS_SSL_CONTEXT_SERIALIZATION
#undef MBEDTLS_SSL_RENEGOTIATION

/* No pre-shared key exchanges (TLS 1.3 session resumption keeps PSK_EPHEMERAL). */
#undef MBEDTLS_KEY_EXCHANGE_ECDHE_PSK_ENABLED
#undef MBEDTLS_KEY_EXCHANGE_PSK_ENABLED
#undef MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_ENABLED

/* Certificates are only parsed and verified. */
#undef MBEDTLS_PKCS7_C
#undef MBEDTLS_X509_CREATE_C
#undef MBEDTLS_X509_CRT_WRITE_C
#undef MBEDTLS_X509_CSR_PARSE_C
#undef MBEDTLS_X509_CSR_WRITE_C

/* No debug output or feature-name table in shipped binaries. */
#undef MBEDTLS_DEBUG_C
#undef MBEDTLS_VERSION_FEATURES
