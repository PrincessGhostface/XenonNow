// GeForce NOW sign-in, CloudMatch session and NVST signalling. Protocol details follow OpenNOW-vita (MPL-2.0,
// src/gfn/*.rs) and tools/gfnproto.py, which was tested against the live service first.
#include "gfn.h"
#include "platform.h"
#include "http.h"
#include "json.h"
#include "ws.h"
#include "net.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <vector>

namespace {

// NVIDIA's login client and identity provider, as used by the open clients
const char* LOGIN_CLIENT_ID = "q61ddeJrVt7O90Nl-P-N7I36yctih4Ml6FyXLrb6j-U";
const char* IDP_ID = "PDiAhv2kJTFeQ7WOPqiQ2tRZ7lGhR2X11dXvM4TZSxg";
const char* SCOPE = "openid consent email tk_client age";
const char* DISPLAY_NAME = "gfn360 (Xbox 360)";
const char* LOGIN_UA = "Mozilla/5.0 (X11; Linux x86_64; Steam Deck) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/128.0.0.0 Safari/537.36";

const char* CLIENT_VERSION = "2.0.89.154";
const char* UA = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/152.0.0.0 Safari/537.36";
const char* SIGNALING_UA = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";
const char* ORIGIN = "https://play.geforcenow.com";
const char* CLOUDMATCH = "https://prod.cloudmatchbeta.nvidiagrid.net";
const char* DEFAULT_APP_ID = "100013311";   // Fortnite, free to play

const char* TOKENS_PATH = "game:\\tokens.json";
const char* DEVICE_ID_PATH = "game:\\device_id.txt";

struct Tokens {
	std::string access, id, client;
	uint64_t expiresAt;
};

std::string Hex(const unsigned char* data, size_t length) {
	static const char digits[] = "0123456789abcdef";
	std::string out;
	for (size_t i = 0; i < length; i++) {
		out += digits[data[i] >> 4];
		out += digits[data[i] & 15];
	}
	return out;
}

std::string NewUuid() {
	unsigned char b[16];
	RandomBytes(b, sizeof(b));
	b[6] = (b[6] & 0x0F) | 0x40;
	b[8] = (b[8] & 0x3F) | 0x80;
	std::string h = Hex(b, 16);
	return h.substr(0, 8) + "-" + h.substr(8, 4) + "-" + h.substr(12, 4) + "-" + h.substr(16, 4) + "-" + h.substr(20);
}

std::string DeviceId() {
	static std::string id;
	if (!id.empty())
		return id;
	if (ReadFileString(DEVICE_ID_PATH, id) && id.size() == 32)
		return id;
	unsigned char b[16];
	RandomBytes(b, sizeof(b));
	id = Hex(b, 16);
	WriteFileString(DEVICE_ID_PATH, id);
	return id;
}

std::string Form(const char* const* pairs, int count) {
	std::string out;
	for (int i = 0; i < count; i += 2) {
		if (i)
			out += '&';
		out += UrlEncode(pairs[i]) + "=" + UrlEncode(pairs[i + 1]);
	}
	return out;
}

std::vector<std::string> LoginHeaders() {
	std::vector<std::string> h;
	h.push_back("Accept: application/json, text/plain, */*");
	h.push_back(std::string("Origin: ") + ORIGIN);
	h.push_back(std::string("Referer: ") + ORIGIN + "/");
	h.push_back(std::string("User-Agent: ") + LOGIN_UA);
	return h;
}

bool SaveTokens(const Tokens& t) {
	char expires[32];
	_snprintf(expires, sizeof(expires), "%llu", (unsigned long long)t.expiresAt);
	expires[sizeof(expires) - 1] = 0;
	std::string json = "{\"access_token\":" + JsonQuote(t.access) + ",\"id_token\":" + JsonQuote(t.id) +
		",\"client_token\":" + JsonQuote(t.client) + ",\"expires_at\":" + expires + "}";
	return WriteFileString(TOKENS_PATH, json);
}

bool LoadTokens(Tokens& t) {
	std::string text;
	if (!ReadFileString(TOKENS_PATH, text))
		return false;
	Json* json = JsonParse(text);
	t.access = JsonString(json, "access_token");
	t.id = JsonString(json, "id_token");
	t.client = JsonString(json, "client_token");
	t.expiresAt = (uint64_t)JsonNumber(json, "expires_at");
	JsonFree(json);
	return !t.access.empty();
}

void TakeTokenReply(const Json* reply, Tokens& t) {
	std::string value;
	if (!(value = JsonString(reply, "access_token")).empty()) t.access = value;
	if (!(value = JsonString(reply, "id_token")).empty()) t.id = value;
	if (!(value = JsonString(reply, "client_token")).empty()) t.client = value;
	double expiresIn = JsonNumber(reply, "expires_in", 3600);
	t.expiresAt = UnixTime() + (uint64_t)expiresIn;
}

bool DeviceLogin(Tokens& t) {
	std::vector<std::string> headers = LoginHeaders();
	headers.push_back("x-device-id: " + DeviceId());
	headers.push_back(std::string("nv-client-id: ") + LOGIN_CLIENT_ID);
	headers.push_back("nv-client-streamer: WEBRTC");
	headers.push_back("nv-client-type: BROWSER");
	headers.push_back("nv-client-platform-name: browser");
	headers.push_back("nv-browser-type: CHROME");
	headers.push_back("nv-device-os: STEAMOS");
	headers.push_back("nv-device-type: CONSOLE");
	headers.push_back("nv-device-model: STEAMDECK");
	headers.push_back("nv-device-make: VALVE");
	std::string deviceId = DeviceId();
	const char* form[] = { "client_id", LOGIN_CLIENT_ID, "scope", SCOPE, "device_id", deviceId.c_str(),
		"display_name", DISPLAY_NAME, "idp_id", IDP_ID };
	HttpResponse response;
	std::string error;
	UiSetStatus("Asking NVIDIA for a sign-in code");
	if (!HttpRequest("POST", "https://login.nvidia.com/device/authorize", headers, Form(form, 10),
		"application/x-www-form-urlencoded", response, error)) {
		Log("Sign-in request failed: %s", error.c_str());
		return false;
	}
	Json* auth = JsonParse(response.body);
	std::string deviceCode = JsonString(auth, "device_code");
	std::string userCode = JsonString(auth, "user_code");
	std::string url = JsonString(auth, "verification_uri_complete");
	if (url.empty())
		url = JsonString(auth, "verification_uri");
	int interval = (int)JsonNumber(auth, "interval", 5);
	int expiresIn = (int)JsonNumber(auth, "expires_in", 600);
	JsonFree(auth);
	if (response.status != 200 || deviceCode.empty()) {
		Log("Sign-in request refused: HTTP %d %.200s", response.status, response.body.c_str());
		return false;
	}

	Log("Sign in on your phone: %s  code %s", url.c_str(), userCode.c_str());
	UiShowCode(url.c_str(), userCode.c_str());
	UiSetStatus("Waiting for you to approve the code on your phone");
	DWORD deadline = Ms() + expiresIn * 1000;
	if (interval < 1)
		interval = 1;
	while ((LONG)(deadline - Ms()) > 0 && !g_quitRequested) {
		Sleep(interval * 1000);
		const char* poll[] = { "grant_type", "urn:ietf:params:oauth:grant-type:device_code",
			"device_code", deviceCode.c_str(), "client_id", LOGIN_CLIENT_ID };
		if (!HttpRequest("POST", "https://login.nvidia.com/token", LoginHeaders(), Form(poll, 6),
			"application/x-www-form-urlencoded", response, error)) {
			Log("Sign-in poll failed, retrying: %s", error.c_str());
			continue;
		}
		Json* reply = JsonParse(response.body);
		if (response.status == 200 && !JsonString(reply, "access_token").empty()) {
			TakeTokenReply(reply, t);
			JsonFree(reply);
			UiHideCode();
			if (t.client.empty()) {
				std::vector<std::string> h = LoginHeaders();
				h.push_back("Authorization: Bearer " + t.access);
				if (HttpRequest("GET", "https://login.nvidia.com/client_token", h, "", nullptr, response, error) &&
					response.status == 200) {
					Json* ct = JsonParse(response.body);
					t.client = JsonString(ct, "client_token");
					JsonFree(ct);
				}
			}
			SaveTokens(t);
			Log("Signed in, login saved (renewable: %s)", t.client.empty() ? "no" : "yes");
			return true;
		}
		std::string err = JsonString(reply, "error");
		JsonFree(reply);
		if (err == "slow_down")
			interval += 5;
		else if (!err.empty() && err != "authorization_pending") {
			Log("Sign-in failed: %s", err.c_str());
			UiHideCode();
			return false;
		}
	}
	UiHideCode();
	Log("The sign-in code expired");
	return false;
}

std::string Base64UrlDecode(const std::string& in) {
	std::string out;
	unsigned int buffer = 0;
	int bits = 0;
	for (size_t i = 0; i < in.size(); i++) {
		char c = in[i];
		int v;
		if (c >= 'A' && c <= 'Z') v = c - 'A';
		else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
		else if (c >= '0' && c <= '9') v = c - '0' + 52;
		else if (c == '-' || c == '+') v = 62;
		else if (c == '_' || c == '/') v = 63;
		else continue;
		buffer = (buffer << 6) | v;
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			out += (char)((buffer >> bits) & 0xFF);
		}
	}
	return out;
}

std::string JwtSubject(const std::string& token) {
	size_t a = token.find('.');
	size_t b = token.find('.', a + 1);
	if (a == std::string::npos || b == std::string::npos)
		return "";
	Json* payload = JsonParse(Base64UrlDecode(token.substr(a + 1, b - a - 1)));
	std::string sub = JsonString(payload, "sub");
	JsonFree(payload);
	return sub;
}

// The access token only lasts an hour, the long-lived client token gets a new one
bool RenewTokens(Tokens& t) {
	std::string sub = JwtSubject(t.id.empty() ? t.access : t.id);
	const char* form[] = { "grant_type", "urn:ietf:params:oauth:grant-type:client_token", "client_token", t.client.c_str(),
		"client_id", LOGIN_CLIENT_ID, "sub", sub.c_str() };
	HttpResponse response;
	std::string error;
	if (!HttpRequest("POST", "https://login.nvidia.com/token", LoginHeaders(), Form(form, 8),
		"application/x-www-form-urlencoded", response, error)) {
		Log("Renewing the login failed: %s", error.c_str());
		return false;
	}
	Json* reply = JsonParse(response.body);
	bool ok = response.status == 200 && !JsonString(reply, "access_token").empty();
	if (ok)
		TakeTokenReply(reply, t);
	JsonFree(reply);
	if (!ok) {
		Log("NVIDIA didn't renew the saved login (HTTP %d), signing in again", response.status);
		return false;
	}
	SaveTokens(t);
	Log("Saved login renewed");
	return true;
}

bool EnsureSignedIn(Tokens& t) {
	if (LoadTokens(t)) {
		if (t.expiresAt > UnixTime() + 600) {
			Log("Using the saved login");
			return true;
		}
		if (!t.client.empty() && RenewTokens(t))
			return true;
	}
	t = Tokens();
	return DeviceLogin(t);
}

std::vector<std::string> CloudMatchHeaders(const Tokens& t, const std::string& clientId) {
	std::vector<std::string> h;
	h.push_back("Accept: application/json");
	h.push_back("Authorization: GFNJWT " + (t.id.empty() ? t.access : t.id));
	h.push_back(std::string("Origin: ") + ORIGIN);
	h.push_back(std::string("Referer: ") + ORIGIN + "/");
	h.push_back("nv-browser-type: CHROME");
	h.push_back("nv-client-id: " + clientId);
	h.push_back("nv-client-streamer: WEBRTC");
	h.push_back("nv-client-type: BROWSER");
	h.push_back(std::string("nv-client-version: ") + CLIENT_VERSION);
	h.push_back("nv-device-make: UNKNOWN");
	h.push_back("nv-device-model: UNKNOWN");
	h.push_back("nv-device-os: WINDOWS");
	h.push_back("nv-device-type: DESKTOP");
	h.push_back("x-device-id: " + DeviceId());
	h.push_back(std::string("User-Agent: ") + UA);
	return h;
}

std::string SessionBody(const std::string& appId, int width, int height, int fps) {
	char resolution[96], monitor[256];
	_snprintf(resolution, sizeof(resolution), "{\"horizontalPixels\": %d, \"verticalPixels\": %d}", width, height);
	resolution[sizeof(resolution) - 1] = 0;
	_snprintf(monitor, sizeof(monitor), "{\"monitorId\":0,\"positionX\":0,\"positionY\":0,\"widthInPixels\":%d,"
		"\"heightInPixels\":%d,\"framesPerSecond\":%d,\"sdrHdrMode\":0,\"displayData\":{},\"hdr10PlusGamingData\":null,\"dpi\":0}",
		width, height, fps);
	monitor[sizeof(monitor) - 1] = 0;
	return std::string("{\"sessionRequestData\":{\"appId\":") + JsonQuote(appId) +
		",\"internalTitle\":null,\"availableSupportedControllers\":[],\"networkTestSessionId\":null,\"parentSessionId\":null,"
		"\"clientIdentification\":\"GFN-PC\",\"deviceHashId\":" + JsonQuote(DeviceId()) +
		",\"clientVersion\":\"30.0\",\"sdkVersion\":\"1.0\",\"streamerVersion\":1,\"clientPlatformName\":\"browser\","
		"\"clientRequestMonitorSettings\":[" + monitor + "],\"useOps\":true,\"audioMode\":2,\"metaData\":["
		"{\"key\":\"SubSessionId\",\"value\":" + JsonQuote(NewUuid()) + "},"
		"{\"key\":\"wssignaling\",\"value\":\"1\"},{\"key\":\"GSStreamerType\",\"value\":\"WebRTC\"},"
		"{\"key\":\"networkType\",\"value\":\"Unknown\"},{\"key\":\"ClientImeSupport\",\"value\":\"0\"},"
		"{\"key\":\"clientPhysicalResolution\",\"value\":" + JsonQuote(resolution) + "},"
		"{\"key\":\"surroundAudioInfo\",\"value\":\"2\"}],"
		"\"sdrHdrMode\":0,\"clientDisplayHdrCapabilities\":null,\"surroundAudioInfo\":0,\"remoteControllersBitmap\":0,"
		"\"clientTimezoneOffset\":0,\"enhancedStreamMode\":1,\"appLaunchMode\":1,\"secureRTSPSupported\":false,"
		"\"partnerCustomData\":\"\",\"accountLinked\":true,\"enablePersistingInGameSettings\":false,\"userAge\":26,"
		"\"requestedStreamingFeatures\":{\"reflex\":false,\"bitDepth\":0,\"cloudGsync\":false,\"enabledL4S\":false,"
		"\"supportedHidDevices\":0,\"profile\":0,\"fallbackToLogicalResolution\":false,\"chromaFormat\":0,"
		"\"prefilterMode\":1,\"prefilterSharpness\":50,\"prefilterNoiseReduction\":0,\"hudStreamingMode\":0}}}";
}

std::string StatusText(const Json* reply) {
	Json* status = JsonGet(reply, "requestStatus");
	return JsonString(status, "statusCode", "?") + " " + JsonString(status, "statusDescription");
}

void EndSession(const Tokens& t, const std::string& sessionId, const std::string& clientId) {
	HttpResponse response;
	std::string error;
	if (!HttpRequest("DELETE", std::string(CLOUDMATCH) + "/v2/session/" + sessionId, CloudMatchHeaders(t, clientId), "",
		nullptr, response, error)) {
		Log("Ending the session failed: %s", error.c_str());
		return;
	}
	Json* reply = JsonParse(response.body);
	Log("Session ended: HTTP %d %s", response.status, StatusText(reply).c_str());
	JsonFree(reply);
}

// host, port and path of the NVST WebSocket, following OpenNOW's buildSignalingUrl
bool SignalingTarget(const Json* session, std::string& host, std::string& path) {
	Json* conns = JsonGet(session, "connectionInfo");
	const Json* conn14 = nullptr;
	for (Json* c = conns ? conns->child : nullptr; c; c = c->next) {
		Log("  connection usage %s %s:%s %s", JsonString(c, "usage").c_str(), JsonString(c, "ip").c_str(),
			JsonString(c, "port").c_str(), JsonString(c, "resourcePath").c_str());
		if (!conn14 && JsonNumber(c, "usage") == 14)
			conn14 = c;
	}
	std::string serverIp = JsonString(conn14, "ip");
	if (serverIp.empty())
		serverIp = JsonString(JsonGet(session, "sessionControlInfo"), "ip");
	std::string resource = JsonString(conn14, "resourcePath", "/nvst/");
	path = "/nvst/";
	host = serverIp;
	if (resource.compare(0, 8, "rtsps://") == 0 || resource.compare(0, 7, "rtsp://") == 0 || resource.compare(0, 6, "wss://") == 0) {
		size_t start = resource.find("://") + 3;
		size_t end = resource.find_first_of(":/", start);
		host = resource.substr(start, end == std::string::npos ? std::string::npos : end - start);
		if (resource.compare(0, 6, "wss://") == 0) {
			size_t slash = resource.find('/', start);
			path = slash == std::string::npos ? "/" : resource.substr(slash);
		}
	} else if (!resource.empty() && resource[0] == '/') {
		path = resource;
	}
	return !host.empty();
}

std::string WaitForOffer(const std::string& host, const std::string& path, const std::string& sessionId) {
	char peer[32];
	unsigned int r1, r2;
	RandomBytes(&r1, sizeof(r1));
	RandomBytes(&r2, sizeof(r2));
	_snprintf(peer, sizeof(peer), "peer-%u%05u", r1 % 100000, r2 % 100000);
	peer[sizeof(peer) - 1] = 0;
	std::string peerName = peer;
	std::string base = path;
	if (base.empty() || base[base.size() - 1] != '/')
		base += '/';
	std::string fullPath = base + "sign_in?peer_id=" + peerName + "&version=3.0&peer_role=1&pairing_id=" + sessionId;
	Log("Signalling: wss://%s%ssign_in", host.c_str(), base.c_str());
	UiSetStatus("Connecting to the cloud PC");

	std::string error;
	WebSocket* ws = WsConnect(host, 443, fullPath, "x-nv-sessionid." + sessionId, ORIGIN, SIGNALING_UA, error);
	if (!ws) {
		Log("Signalling failed: %s", error.c_str());
		return "";
	}
	Log("Signalling connected, certificate verified");
	WsSend(ws, "{\"ackid\":1,\"peer_info\":{\"browser\":\"Chrome\",\"browserVersion\":\"131\",\"connected\":true,\"id\":0,"
		"\"name\":" + JsonQuote(peerName) + ",\"peerRole\":1,\"resolution\":\"1280x720\",\"version\":2}}");

	std::string offer;
	DWORD deadline = Ms() + 60000;
	while ((LONG)(deadline - Ms()) > 0 && offer.empty()) {
		std::string text;
		int result = WsReceive(ws, text, 5000);
		if (result < 0) {
			Log("Signalling closed by the cloud PC");
			break;
		}
		if (result == 0) {
			WsSend(ws, "{\"hb\":1}");
			continue;
		}
		Json* msg = JsonParse(text);
		if (!msg) {
			Log("Signalling sent something that isn't JSON");
			continue;
		}
		Json* ack = JsonGet(msg, "ackid");
		if (ack && JsonString(JsonGet(msg, "peer_info"), "name") != peerName)
			WsSend(ws, "{\"ack\":" + JsonString(msg, "ackid") + "}");
		if (JsonGet(msg, "hb")) {
			WsSend(ws, "{\"hb\":1}");
		} else if (JsonGet(msg, "error")) {
			Log("Signalling error: %s", JsonString(msg, "error").c_str());
			JsonFree(msg);
			break;
		} else if (Json* peerMsg = JsonGet(msg, "peer_msg")) {
			Json* payload = JsonParse(JsonString(peerMsg, "msg"));
			if (JsonString(payload, "type") == "offer")
				offer = JsonString(payload, "sdp");
			JsonFree(payload);
		}
		JsonFree(msg);
	}
	WsClose(ws);
	return offer;
}

void ReportOffer(const std::string& sdp) {
	Log("Got the SDP offer, %u bytes", (unsigned)sdp.size());
	WriteFileString("game:\\offer.sdp", sdp);
	size_t p = 0;
	int candidates = 0;
	while (p < sdp.size()) {
		size_t end = sdp.find('\n', p);
		std::string line = sdp.substr(p, end == std::string::npos ? std::string::npos : end - p);
		if (!line.empty() && line[line.size() - 1] == '\r')
			line.erase(line.size() - 1);
		if (line.compare(0, 2, "m=") == 0 || line.compare(0, 10, "a=ice-lite") == 0 ||
			(line.compare(0, 7, "a=fmtp:") == 0 && line.find("profile-level-id=42") != std::string::npos))
			Log("  %.100s", line.c_str());
		if (line.compare(0, 12, "a=candidate:") == 0)
			candidates++;
		if (end == std::string::npos)
			break;
		p = end + 1;
	}
	Log("  %d candidates in the offer", candidates);
}

}  // namespace

void GfnMilestone1() {
	Log("gfn360 milestone 1: sign in, session, signalling offer");
	UiSetStatus("Starting the network");
	if (!NetInit())
		return UiSetStatus("No network, check the cable and restart");
	if (!TlsInit())
		return UiSetStatus("TLS setup failed");

	Tokens tokens;
	if (!EnsureSignedIn(tokens))
		return UiSetStatus("Not signed in");

	std::string appId;
	if (!ReadFileString("game:\\appid.txt", appId) || appId.empty())
		appId = DEFAULT_APP_ID;
	while (!appId.empty() && (appId[appId.size() - 1] == '\r' || appId[appId.size() - 1] == '\n' || appId[appId.size() - 1] == ' '))
		appId.erase(appId.size() - 1);

	std::string clientId = NewUuid();
	Log("Creating a session for app %s at 1280x720, 30 fps", appId.c_str());
	UiSetStatus("Asking GeForce NOW for a session");
	HttpResponse response;
	std::string error;
	std::vector<std::string> headers = CloudMatchHeaders(tokens, clientId);
	if (!HttpRequest("POST", std::string(CLOUDMATCH) + "/v2/session?keyboardLayout=us&languageCode=en_US", headers,
		SessionBody(appId, 1280, 720, 30), "application/json", response, error)) {
		Log("Session request failed: %s", error.c_str());
		return UiSetStatus("Session request failed");
	}
	Json* reply = JsonParse(response.body);
	std::string sessionId = JsonString(JsonGet(reply, "session"), "sessionId");
	if (response.status != 200 || JsonNumber(JsonGet(reply, "requestStatus"), "statusCode") != 1 || sessionId.empty()) {
		Log("Session refused: HTTP %d %s", response.status, StatusText(reply).c_str());
		JsonFree(reply);
		return UiSetStatus("GeForce NOW refused the session, see the log");
	}
	JsonFree(reply);
	Log("Session %.8s created", sessionId.c_str());

	std::string offer;
	for (int attempt = 0; attempt < 300 && !g_quitRequested; attempt++) {
		if (!HttpRequest("GET", std::string(CLOUDMATCH) + "/v2/session/" + sessionId, CloudMatchHeaders(tokens, clientId), "",
			nullptr, response, error)) {
			Log("Poll failed: %s", error.c_str());
			Sleep(3000);
			continue;
		}
		reply = JsonParse(response.body);
		Json* session = JsonGet(reply, "session");
		if (response.status != 200 || !session) {
			Log("Poll: HTTP %d %s", response.status, StatusText(reply).c_str());
			JsonFree(reply);
			if (response.status < 500)
				break;
			Sleep(5000);
			continue;
		}
		int status = (int)JsonNumber(session, "status");
		Json* seat = JsonGet(session, "seatSetupInfo");
		char line[128];
		_snprintf(line, sizeof(line), "Waiting for a cloud PC: status %d, queue position %s", status,
			JsonString(seat, "queuePosition", "?").c_str());
		line[sizeof(line) - 1] = 0;
		UiSetStatus(line);
		if (attempt % 5 == 0 || status == 2 || status == 3)
			Log("Poll: status %d, queue %s, eta %s ms", status, JsonString(seat, "queuePosition", "?").c_str(),
				JsonString(seat, "seatSetupEta", "?").c_str());
		if (status == 2 || status == 3) {
			std::string host, path;
			if (SignalingTarget(session, host, path))
				offer = WaitForOffer(host, path, sessionId);
			else
				Log("The ready session has no signalling address");
			JsonFree(reply);
			break;
		}
		JsonFree(reply);
		Sleep(2000);
	}

	if (!offer.empty())
		ReportOffer(offer);
	EndSession(tokens, sessionId, clientId);
	UiSetStatus(offer.empty() ? "No offer from the cloud PC, see the log. Press Back to quit." :
		"Milestone 1 done: the cloud PC answered. Press Back to quit.");
}
