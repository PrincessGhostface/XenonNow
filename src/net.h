#pragma once
#include <string>
#include "platform.h"

// TLS 1.2 client over a TCP socket (mbedTLS). Certificates are checked against src/ca_roots.h and the host name.
struct TlsConnection;

// A dotted address or a host name through XNet's DNS
bool NetResolve(const std::string& host, IN_ADDR& address, std::string& error);

// Sets up the random generator and the trusted roots, call once after NetInit
bool TlsInit();
// The seeded mbedtls_ctr_drbg_context, for mbedtls_ctr_drbg_random elsewhere (DTLS, key generation)
void* TlsRandomContext();
// An mbedTLS error code as "-0xNNNN text"
std::string TlsError(int code);

TlsConnection* TlsConnect(const std::string& host, int port, std::string& error);
// Returns false on any error
bool TlsWrite(TlsConnection* connection, const void* data, size_t length);
// Returns the bytes read, 0 when the peer closed, -1 on error, -2 when nothing arrived within the timeout
int TlsRead(TlsConnection* connection, void* buffer, size_t length);
void TlsSetTimeout(TlsConnection* connection, unsigned int ms);
// True when a read would return something right away
bool TlsReadable(TlsConnection* connection);
void TlsClose(TlsConnection* connection);
