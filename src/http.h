#pragma once
#include <string>
#include <vector>

// Before any thread makes requests
void HttpInit();
// For TLS connections of one's own (the image loader keeps one open): held while using it
void HttpLock();
void HttpUnlock();

struct HttpResponse {
	int status;
	std::string body;
	std::string location;    // the Location header of a redirect, as sent
};

// Called as a response arrives with the bytes received so far, headers included
typedef void (*HttpProgress)(size_t received);

// One HTTPS/1.1 request on its own connection (Connection: close). headers are full "Name: value" lines, body is
// sent with contentType when it isn't empty. Returns false when no response arrived; error says why.
bool HttpRequest(const char* method, const std::string& url, const std::vector<std::string>& headers,
	const std::string& body, const char* contentType, HttpResponse& response, std::string& error,
	HttpProgress progress = nullptr);

std::string UrlEncode(const std::string& text);

// Splits https://host[:port]/path, or wss://, into its parts
bool SplitUrl(const std::string& url, std::string& host, int& port, std::string& path);
