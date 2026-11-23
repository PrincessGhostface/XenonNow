#pragma once
#include <string>

// Minimal WebSocket client over TLS, text messages only (enough for NVST signalling)
struct WebSocket;

WebSocket* WsConnect(const std::string& host, int port, const std::string& path, const std::string& protocol,
	const std::string& origin, const std::string& userAgent, std::string& error);
bool WsSend(WebSocket* ws, const std::string& text);
// 1 = message in text, 0 = nothing within timeoutMs, -1 = closed or failed
int WsReceive(WebSocket* ws, std::string& text, unsigned int timeoutMs);
// True when WsReceive has something to read without waiting
bool WsReadable(WebSocket* ws);
void WsClose(WebSocket* ws);
