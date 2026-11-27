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
	static const char personalization[] = "XenonNow";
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

// Skips a possibly compressed name in a DNS message, returns where it ends or 0
static size_t SkipName(const unsigned char* p, size_t length, size_t at) {
	while (at < length) {
		unsigned char label = p[at];
		if (label == 0)
			return at + 1;
		if ((label & 0xC0) == 0xC0)
			return at + 2 <= length ? at + 2 : 0;
		at += 1 + label;
	}
	return 0;
}

// Asks one DNS server for host's A record ourselves, for when the console's resolver has no working server
static bool QueryDns(const std::string& host, IN_ADDR server, IN_ADDR& address) {
	unsigned char query[300];
	if (host.size() > 250)
		return false;
	unsigned char id[2];
	RandomBytes(id, 2);
	size_t at = 0;
	query[at++] = id[0];
	query[at++] = id[1];
	query[at++] = 0x01;    // recursion desired
	query[at++] = 0x00;
	query[at++] = 0; query[at++] = 1;    // one question
	for (int i = 0; i < 6; i++)
		query[at++] = 0;
	size_t start = 0;
	while (start <= host.size()) {
		size_t dot = host.find('.', start);
		if (dot == std::string::npos)
			dot = host.size();
		size_t label = dot - start;
		if (!label || label > 63)
			return false;
		query[at++] = (unsigned char)label;
		memcpy(query + at, host.data() + start, label);
		at += label;
		start = dot + 1;
	}
	query[at++] = 0;
	query[at++] = 0; query[at++] = 1;    // type A
	query[at++] = 0; query[at++] = 1;    // class IN

	SOCKET s = OpenSocket(SOCK_DGRAM, IPPROTO_UDP);
	if (s == INVALID_SOCKET)
		return false;
	DWORD timeout = 1500;
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
	sockaddr_in to;
	memset(&to, 0, sizeof(to));
	to.sin_family = AF_INET;
	to.sin_port = htons(53);
	to.sin_addr = server;
	bool found = false;
	for (int attempt = 0; attempt < 2 && !found; attempt++) {
		if (sendto(s, (const char*)query, (int)at, 0, (sockaddr*)&to, sizeof(to)) == SOCKET_ERROR)
			break;
		unsigned char reply[1500];
		int received = recv(s, (char*)reply, sizeof(reply), 0);
		if (received < 12 || reply[0] != id[0] || reply[1] != id[1] || (reply[3] & 0x0F) != 0)
			continue;
		size_t length = (size_t)received;
		unsigned int questions = (reply[4] << 8) | reply[5], answers = (reply[6] << 8) | reply[7];
		size_t pos = 12;
		for (unsigned int q = 0; q < questions && pos; q++) {
			pos = SkipName(reply, length, pos);
			pos = pos && pos + 4 <= length ? pos + 4 : 0;
		}
		// CNAME records come first, the A records of the name they point to after them
		for (unsigned int a = 0; a < answers && pos && !found; a++) {
			pos = SkipName(reply, length, pos);
			if (!pos || pos + 10 > length)
				break;
			unsigned int type = (reply[pos] << 8) | reply[pos + 1], cls = (reply[pos + 2] << 8) | reply[pos + 3];
			size_t dataLength = (reply[pos + 8] << 8) | reply[pos + 9];
			pos += 10;
			if (pos + dataLength > length)
				break;
			if (type == 1 && cls == 1 && dataLength == 4) {
				memcpy(&address.s_addr, reply + pos, 4);
				found = true;
			}
			pos += dataLength;
		}
	}
	closesocket(s);
	return found;
}

bool NetResolve(const std::string& host, IN_ADDR& address, std::string& error) {
	address.s_addr = inet_addr(host.c_str());
	if (address.s_addr != INADDR_NONE)
		return true;
	XNDNS* dns = nullptr;
	HANDLE event = CreateEvent(NULL, FALSE, FALSE, NULL);
	int result = XNetDnsLookup(host.c_str(), event, &dns);
	int status = -1;
	bool ok = false;
	if (result == 0 && dns) {
		for (int i = 0; i < 50 && dns->iStatus == WSAEINPROGRESS; i++)
			WaitForSingleObject(event, 100);
		status = dns->iStatus;
		ok = dns->iStatus == 0 && dns->cina > 0;
		if (ok)
			address = dns->aina[0];
		XNetDnsRelease(dns);
	}
	CloseHandle(event);
	if (ok)
		return true;
	// The console's DNS settings may point at a server it can't reach (a manual DNS entry left over from another
	// network): ask public resolvers directly instead
	static bool logged = false;
	if (!logged) {
		logged = true;
		Log("The console's DNS lookup for %s failed (start %d, status %d), asking public DNS servers", host.c_str(), result,
			status);
	}
	static const char* servers[] = { "1.1.1.1", "8.8.8.8" };
	for (int i = 0; i < 2; i++) {
		IN_ADDR server;
		server.s_addr = inet_addr(servers[i]);
		if (QueryDns(host, server, address))
			return true;
	}
	error = "DNS lookup failed for " + host;
	return false;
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
