#include "http.h"
#include "net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool SplitUrl(const std::string& url, std::string& host, int& port, std::string& path) {
	size_t start;
	if (url.compare(0, 8, "https://") == 0)
		start = 8;
	else if (url.compare(0, 6, "wss://") == 0)
		start = 6;
	else
		return false;
	size_t slash = url.find('/', start);
	std::string authority = url.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
	path = slash == std::string::npos ? "/" : url.substr(slash);
	size_t colon = authority.find(':');
	host = authority.substr(0, colon);
	port = colon == std::string::npos ? 443 : atoi(authority.c_str() + colon + 1);
	return !host.empty() && port > 0;
}

std::string UrlEncode(const std::string& text) {
	static const char hex[] = "0123456789ABCDEF";
	std::string out;
	for (size_t i = 0; i < text.size(); i++) {
		unsigned char c = (unsigned char)text[i];
		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || strchr("-_.~", c)) {
			out += (char)c;
		} else {
			out += '%';
			out += hex[c >> 4];
			out += hex[c & 15];
		}
	}
	return out;
}

// complete is set when the last (empty) chunk was there
static std::string Dechunk(const std::string& body, bool& complete) {
	std::string out;
	size_t p = 0;
	complete = false;
	while (p < body.size()) {
		size_t lineEnd = body.find("\r\n", p);
		if (lineEnd == std::string::npos)
			break;
		unsigned long size = strtoul(body.c_str() + p, nullptr, 16);
		p = lineEnd + 2;
		if (size == 0) {
			complete = true;
			break;
		}
		// Compared with what's left, so a huge chunk size can't wrap p + size on the 32-bit build
		if (size > body.size() - p)
			break;
		out.append(body, p, size);
		p += size + 2;
	}
	return out;
}

namespace {

// mbedTLS shares one random generator and configuration (net.cpp), so requests from the worker and the image loader
// take turns
CRITICAL_SECTION lock;
Proxy proxy;    // under lock

// No reply here is bigger than the XEX (16 MB at most): a server that keeps sending would otherwise fill the console's
// memory
const size_t MAX_REPLY = 32 * 1024 * 1024;

bool EndsWith(const std::string& text, const char* end) {
	size_t n = strlen(end);
	return text.size() >= n && text.compare(text.size() - n, n, end) == 0;
}

// Everything of GeForce NOW's but the sign-in, like OpenNOW's session proxy
bool ThroughProxy(const std::string& host) {
	return proxy.type != PROXY_NONE && host != "login.nvidia.com" && !EndsWith(host, "github.com") &&
		!EndsWith(host, "githubusercontent.com");
}

bool Request(const char* method, const std::string& url, const std::vector<std::string>& headers,
	const std::string& body, const char* contentType, HttpResponse& response, std::string& error,
	HttpProgress progress) {
	std::string host, path;
	int port;
	if (!SplitUrl(url, host, port, path)) {
		error = "bad URL " + url;
		return false;
	}
	TlsConnection* connection = TlsConnect(host, port, error, ThroughProxy(host) ? &proxy : nullptr);
	if (!connection)
		return false;

	std::string request = std::string(method) + " " + path + " HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\n";
	for (size_t i = 0; i < headers.size(); i++)
		request += headers[i] + "\r\n";
	if (!body.empty() || strcmp(method, "POST") == 0 || strcmp(method, "PUT") == 0) {
		char length[64];
		_snprintf(length, sizeof(length), "Content-Length: %u\r\n", (unsigned)body.size());
		length[sizeof(length) - 1] = 0;
		request += length;
		if (contentType)
			request += std::string("Content-Type: ") + contentType + "\r\n";
	}
	request += "\r\n";
	request += body;

	if (!TlsWrite(connection, request.data(), request.size())) {
		error = "sending the request to " + host + " failed";
		TlsClose(connection);
		return false;
	}

	std::string raw;
	char buffer[4096];
	bool stalled = false;
	while (true) {
		int read = TlsRead(connection, buffer, sizeof(buffer));
		stalled = read == -2;    // nothing for the receive timeout
		if (read <= 0)
			break;
		raw.append(buffer, read);
		if (raw.size() > MAX_REPLY) {
			error = "the reply from " + host + " is too big";
			TlsClose(connection);
			return false;
		}
		if (progress)
			progress(raw.size());
	}
	TlsClose(connection);

	size_t headerEnd = raw.find("\r\n\r\n");
	if (raw.compare(0, 5, "HTTP/") != 0 || headerEnd == std::string::npos) {
		error = "no HTTP response from " + host;
		return false;
	}
	response.status = atoi(raw.c_str() + raw.find(' ') + 1);
	std::string head = raw.substr(0, headerEnd), original = head;
	for (size_t i = 0; i < head.size(); i++)
		head[i] = (char)tolower((unsigned char)head[i]);
	response.location.clear();
	size_t location = head.find("\r\nlocation:");
	if (location != std::string::npos) {
		size_t start = original.find_first_not_of(' ', location + 11), end = original.find("\r\n", location + 2);
		if (start != std::string::npos && start < end)
			response.location = original.substr(start, end == std::string::npos ? std::string::npos : end - start);
	}
	response.body = raw.substr(headerEnd + 4);
	bool complete = !stalled;
	size_t length = head.find("\r\ncontent-length:");
	if (head.find("transfer-encoding: chunked") != std::string::npos)
		response.body = Dechunk(response.body, complete);
	else if (length != std::string::npos)
		complete = response.body.size() >= strtoul(head.c_str() + length + 17, nullptr, 10);
	// A reply cut off part way isn't one: some networks stop connections to some servers after a few KB (seen in
	// Russia), and half a game list would read as an empty one. HTTP_STALLED in the error tells callers.
	if (!complete) {
		char text[160];
		_snprintf(text, sizeof(text), "%s: the reply from %s stopped after %u KB", HTTP_STALLED, host.c_str(),
			(unsigned)(raw.size() / 1024));
		text[sizeof(text) - 1] = 0;
		error = text;
		return false;
	}
	return true;
}

}  // namespace

void HttpInit() {
	InitializeCriticalSection(&lock);
	proxy.type = PROXY_NONE;
	proxy.port = 0;
}

bool HttpSetProxy(const std::string& text, std::string& error) {
	Proxy parsed;
	bool ok = ProxyParse(text, parsed, error);
	EnterCriticalSection(&lock);
	bool changed = parsed.type != proxy.type || parsed.host != proxy.host || parsed.port != proxy.port;
	proxy = parsed;
	LeaveCriticalSection(&lock);
	// The address only: a login in it stays out of the log
	if (changed && parsed.type == PROXY_NONE)
		Log("API proxy: off");
	else if (changed)
		Log("API proxy: %s %s:%d%s", parsed.type == PROXY_SOCKS5 ? "SOCKS5" : "HTTP", parsed.host.c_str(), parsed.port,
			parsed.user.empty() ? "" : " with a login");
	return ok;
}

void HttpLock() {
	EnterCriticalSection(&lock);
}

void HttpUnlock() {
	LeaveCriticalSection(&lock);
}

bool HttpRequest(const char* method, const std::string& url, const std::vector<std::string>& headers,
	const std::string& body, const char* contentType, HttpResponse& response, std::string& error,
	HttpProgress progress) {
	EnterCriticalSection(&lock);
	bool ok = Request(method, url, headers, body, contentType, response, error, progress);
	LeaveCriticalSection(&lock);
	return ok;
}
