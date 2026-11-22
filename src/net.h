#pragma once
#include <string>

// TLS 1.2 client over a TCP socket (mbedTLS). Certificates are checked against src/ca_roots.h and the host name.
struct TlsConnection;

// Sets up the random generator and the trusted roots, call once after NetInit
bool TlsInit();

TlsConnection* TlsConnect(const std::string& host, int port, std::string& error);
// Returns false on any error
bool TlsWrite(TlsConnection* connection, const void* data, size_t length);
// Returns the bytes read, 0 when the peer closed, -1 on error, -2 when nothing arrived within the timeout
int TlsRead(TlsConnection* connection, void* buffer, size_t length);
void TlsSetTimeout(TlsConnection* connection, unsigned int ms);
void TlsClose(TlsConnection* connection);
