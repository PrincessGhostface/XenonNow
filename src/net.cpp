#include "net.h"
#include "platform.h"
#include "ca_roots.h"
#include <mbedtls/ssl.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/error.h>
#include <stdio.h>

struct TlsConnection {
	SOCKET socket;
	mbedtls_ssl_context ssl;
};

static mbedtls_entropy_context entropy;
static mbedtls_ctr_drbg_context drbg;
static mbedtls_x509_crt caChain;
static mbedtls_ssl_config config;

// mbedTLS's entropy source (MBEDTLS_ENTROPY_HARDWARE_ALT)
extern "C" int mbedtls_hardware_poll(void* data, unsigned char* output, size_t length, size_t* written) {
	RandomBytes(output, length);
	*written = length;
	return 0;
}

std::string TlsError(int code) {
	char text[128];
	mbedtls_strerror(code, text, sizeof(text));
	char line[160];
	_snprintf(line, sizeof(line), "-0x%04X %s", -code, text);
	line[sizeof(line) - 1] = 0;
	return line;
}

void* TlsRandomContext() {
	return &drbg;
}

bool TlsInit() {
	mbedtls_entropy_init(&entropy);
	mbedtls_ctr_drbg_init(&drbg);
	static const char personalization[] = "gfn360";
	int result = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, (const unsigned char*)personalization, sizeof(personalization));
	if (result) {
		Log("TLS random generator failed: %s", TlsError(result).c_str());
		return false;
	}
	mbedtls_x509_crt_init(&caChain);
	for (size_t i = 0; i < sizeof(caRoots) / sizeof(caRoots[0]); i++) {
		result = mbedtls_x509_crt_parse_der(&caChain, caRoots[i].der, caRoots[i].length);
		if (result)
			Log("Root certificate %u rejected: %s", (unsigned)i, TlsError(result).c_str());
	}
	mbedtls_ssl_config_init(&config);
	result = mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
	if (result) {
		Log("TLS config failed: %s", TlsError(result).c_str());
		return false;
	}
	mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_REQUIRED);
	mbedtls_ssl_conf_ca_chain(&config, &caChain, nullptr);
	mbedtls_ssl_conf_rng(&config, mbedtls_ctr_drbg_random, &drbg);
	return true;
}

static int SendCallback(void* context, const unsigned char* data, size_t length) {
	TlsConnection* connection = (TlsConnection*)context;
	int sent = send(connection->socket, (const char*)data, (int)length, 0);
	if (sent == SOCKET_ERROR)
		return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
	return sent;
}

static int ReceiveCallback(void* context, unsigned char* buffer, size_t length) {
	TlsConnection* connection = (TlsConnection*)context;
	int received = recv(connection->socket, (char*)buffer, (int)length, 0);
	if (received == SOCKET_ERROR)
		return WSAGetLastError() == WSAETIMEDOUT ? MBEDTLS_ERR_SSL_TIMEOUT : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
	return received;
}

bool NetResolve(const std::string& host, IN_ADDR& address, std::string& error) {
	address.s_addr = inet_addr(host.c_str());
	if (address.s_addr != INADDR_NONE)
		return true;
	XNDNS* dns = nullptr;
	HANDLE event = CreateEvent(NULL, FALSE, FALSE, NULL);
	int result = XNetDnsLookup(host.c_str(), event, &dns);
	if (result != 0 || !dns) {
		CloseHandle(event);
		error = "DNS lookup could not start";
		return false;
	}
	for (int i = 0; i < 100 && dns->iStatus == WSAEINPROGRESS; i++)
		WaitForSingleObject(event, 100);
	bool ok = dns->iStatus == 0 && dns->cina > 0;
	if (ok)
		address = dns->aina[0];
	else
		error = "DNS lookup failed for " + host;
	XNetDnsRelease(dns);
	CloseHandle(event);
	return ok;
}

static const char* AddressText(IN_ADDR address) {
	static char text[16];
	_snprintf(text, sizeof(text), "%u.%u.%u.%u", address.S_un.S_un_b.s_b1, address.S_un.S_un_b.s_b2,
		address.S_un.S_un_b.s_b3, address.S_un.S_un_b.s_b4);
	text[sizeof(text) - 1] = 0;
	return text;
}

TlsConnection* TlsConnect(const std::string& host, int port, std::string& error) {
	IN_ADDR address;
	if (!NetResolve(host, address, error))
		return nullptr;

	TlsConnection* connection = new TlsConnection;
	connection->socket = OpenSocket(SOCK_STREAM, IPPROTO_TCP);
	mbedtls_ssl_init(&connection->ssl);
	if (connection->socket == INVALID_SOCKET) {
		error = "socket() failed";
		TlsClose(connection);
		return nullptr;
	}
	sockaddr_in to;
	memset(&to, 0, sizeof(to));
	to.sin_family = AF_INET;
	to.sin_port = htons((u_short)port);
	to.sin_addr = address;
	if (connect(connection->socket, (sockaddr*)&to, sizeof(to)) == SOCKET_ERROR) {
		char text[96];
		_snprintf(text, sizeof(text), "connect to %s (%s):%d failed (%d)", host.c_str(), AddressText(address), port,
			WSAGetLastError());
		text[sizeof(text) - 1] = 0;
		error = text;
		TlsClose(connection);
		return nullptr;
	}
	TlsSetTimeout(connection, 15000);

	int result = mbedtls_ssl_setup(&connection->ssl, &config);
	if (!result)
		result = mbedtls_ssl_set_hostname(&connection->ssl, host.c_str());
	if (result) {
		error = "TLS setup failed: " + TlsError(result);
		TlsClose(connection);
		return nullptr;
	}
	mbedtls_ssl_set_bio(&connection->ssl, connection, SendCallback, ReceiveCallback, nullptr);
	while ((result = mbedtls_ssl_handshake(&connection->ssl)) != 0) {
		if (result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE)
			continue;
		error = "TLS handshake with " + host + " failed: " + TlsError(result);
		uint32_t flags = mbedtls_ssl_get_verify_result(&connection->ssl);
		if (flags && flags != (uint32_t)-1) {
			char info[256];
			mbedtls_x509_crt_verify_info(info, sizeof(info), "", flags);
			error += " (certificate: ";
			error += info;
			error += ")";
		}
		TlsClose(connection);
		return nullptr;
	}
	return connection;
}

bool TlsWrite(TlsConnection* connection, const void* data, size_t length) {
	const unsigned char* p = (const unsigned char*)data;
	while (length) {
		int written = mbedtls_ssl_write(&connection->ssl, p, length);
		if (written == MBEDTLS_ERR_SSL_WANT_READ || written == MBEDTLS_ERR_SSL_WANT_WRITE)
			continue;
		if (written <= 0)
			return false;
		p += written;
		length -= written;
	}
	return true;
}

int TlsRead(TlsConnection* connection, void* buffer, size_t length) {
	while (true) {
		int read = mbedtls_ssl_read(&connection->ssl, (unsigned char*)buffer, length);
		if (read == MBEDTLS_ERR_SSL_WANT_READ || read == MBEDTLS_ERR_SSL_WANT_WRITE)
			continue;
		if (read == MBEDTLS_ERR_SSL_TIMEOUT)
			return -2;
		if (read == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || read == 0)
			return 0;
		return read < 0 ? -1 : read;
	}
}

void TlsSetTimeout(TlsConnection* connection, unsigned int ms) {
	DWORD value = ms;
	setsockopt(connection->socket, SOL_SOCKET, SO_RCVTIMEO, (const char*)&value, sizeof(value));
	setsockopt(connection->socket, SOL_SOCKET, SO_SNDTIMEO, (const char*)&value, sizeof(value));
}

bool TlsReadable(TlsConnection* connection) {
	if (mbedtls_ssl_get_bytes_avail(&connection->ssl) > 0)
		return true;
	fd_set readable;
	FD_ZERO(&readable);
	FD_SET(connection->socket, &readable);
	timeval now = { 0, 0 };
	return select(0, &readable, NULL, NULL, &now) > 0;
}

void TlsClose(TlsConnection* connection) {
	if (!connection)
		return;
	if (connection->socket != INVALID_SOCKET) {
		mbedtls_ssl_close_notify(&connection->ssl);
		closesocket(connection->socket);
	}
	mbedtls_ssl_free(&connection->ssl);
	delete connection;
}
