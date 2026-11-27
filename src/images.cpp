#include "images.h"
#include "platform.h"
#include "http.h"
#include "net.h"
#include "ui.h"
#include <d3dx9.h>
#include <stdlib.h>
#include <map>
#include <vector>

namespace {

enum State { WANTED, LOADING, DOWNLOADED, READY, FAILED };

struct Entry {
	State state;
	std::string bytes;       // the JPEG, until it's a texture
	D3DTexture* texture;
	unsigned int textureBytes;
	unsigned int usedFrame;  // the last frame that drew or asked for it
	unsigned int priority;   // usedFrame, raised for what's needed first (the open game's picture)
};

D3DDevice* device;
CRITICAL_SECTION lock;
CRITICAL_SECTION decodeLock;
HANDLE wake;
std::map<std::string, Entry> entries;
volatile unsigned int frame;
volatile LONG busy;          // downloads running

const int MAX_TEXTURES = 120;
const unsigned int MEMORY_BUDGET = 96 * 1024 * 1024;
const unsigned int KEEP_FRAMES = 180;    // unused this long (about 3 s), a texture may be freed when over the limit
const unsigned int WANTED_FRAMES = 30;   // asked for within this many frames, a picture is still worth fetching

// Connections to the image server, one per loader thread, kept open between pictures: a TLS handshake costs the
// console far more than a picture's download. mbedTLS's shared random generator is only used while connecting, so
// that is the part done under the HTTP lock; the downloads themselves run side by side.
struct Link {
	TlsConnection* connection;
	std::string host;
};
const int LINKS = 3;
Link links[LINKS];

void Disconnect(Link& link) {
	if (!link.connection)
		return;
	HttpLock();
	TlsClose(link.connection);
	HttpUnlock();
	link.connection = nullptr;
}

// Reads until "until" is in data, or exactly "size" bytes when until is null. False when the connection ends first.
bool ReadMore(Link& link, std::string& data, const char* until, size_t size) {
	char buffer[16384];
	while (until ? data.find(until) == std::string::npos : data.size() < size) {
		int read = TlsRead(link.connection, buffer, sizeof(buffer));
		if (read <= 0)
			return false;
		data.append(buffer, read);
	}
	return true;
}

// One GET on the link's connection; false when it failed (the caller may retry on a new connection)
bool Get(Link& link, const std::string& host, const std::string& path, int& status, std::string& body) {
	if (!link.connection || host != link.host) {
		Disconnect(link);
		std::string error;
		HttpLock();
		link.connection = TlsConnect(host, 443, error);
		HttpUnlock();
		if (!link.connection) {
			Log("Images: connecting to %s failed: %s", host.c_str(), error.c_str());
			return false;
		}
		link.host = host;
		TlsSetTimeout(link.connection, 8000);
	}
	std::string request = "GET " + path + " HTTP/1.1\r\nHost: " + host +
		"\r\nAccept: image/jpeg\r\nConnection: keep-alive\r\n\r\n";
	if (!TlsWrite(link.connection, request.data(), request.size()))
		return false;
	std::string data;
	if (!ReadMore(link, data, "\r\n\r\n", 0))
		return false;
	size_t headerEnd = data.find("\r\n\r\n") + 4;
	std::string head = data.substr(0, headerEnd);
	for (size_t i = 0; i < head.size(); i++)
		head[i] = (char)tolower((unsigned char)head[i]);
	status = atoi(head.c_str() + head.find(' ') + 1);
	data.erase(0, headerEnd);
	size_t at = head.find("content-length:");
	if (at != std::string::npos) {
		size_t length = strtoul(head.c_str() + at + 15, nullptr, 10);
		if (!ReadMore(link, data, nullptr, length))
			return false;
		body = data.substr(0, length);
	} else if (head.find("transfer-encoding: chunked") != std::string::npos) {
		body.clear();
		while (true) {
			if (!ReadMore(link, data, "\r\n", 0))
				return false;
			size_t lineEnd = data.find("\r\n");
			size_t size = strtoul(data.c_str(), nullptr, 16);
			data.erase(0, lineEnd + 2);
			if (!ReadMore(link, data, nullptr, size + 2))
				return false;
			body.append(data, 0, size);
			data.erase(0, size + 2);
			if (size == 0)
				break;
		}
	} else {
		// No length: the body runs to the end of the connection
		char buffer[16384];
		int read;
		while ((read = TlsRead(link.connection, buffer, sizeof(buffer))) > 0)
			data.append(buffer, read);
		body = data;
		Disconnect(link);
	}
	if (head.find("connection: close") != std::string::npos)
		Disconnect(link);
	return true;
}

bool Download(Link& link, const std::string& url, int& status, std::string& body) {
	std::string host, path;
	int port;
	if (!SplitUrl(url, host, port, path))
		return false;
	bool reused = link.connection && host == link.host;
	bool ok = Get(link, host, path, status, body);
	if (!ok && reused) {
		// The server closed the kept connection: once more on a new one
		Disconnect(link);
		ok = Get(link, host, path, status, body);
	}
	if (!ok)
		Disconnect(link);
	return ok;
}

DWORD WINAPI Loader(LPVOID parameter) {
	Link& link = links[(int)(INT_PTR)parameter];
	while (true) {
		WaitForSingleObject(wake, 250);
		std::string url;
		EnterCriticalSection(&lock);
		if (UiMenuActive() && !g_streaming) {
			// The most wanted first: the open game's picture, then what's on screen now
			unsigned int best = 0;
			for (std::map<std::string, Entry>::iterator it = entries.begin(); it != entries.end(); ++it)
				if (it->second.state == WANTED && frame - it->second.usedFrame < WANTED_FRAMES &&
					(url.empty() || it->second.priority > best)) {
					url = it->first;
					best = it->second.priority;
				}
			if (!url.empty()) {
				entries[url].state = LOADING;
				InterlockedIncrement(&busy);
			}
		}
		bool idle = url.empty();
		LeaveCriticalSection(&lock);
		if (idle) {
			// Nothing to fetch, or a game is about to start: let go of the connection
			if (link.connection && !UiMenuActive())
				Disconnect(link);
			continue;
		}
		int status = 0;
		std::string body;
		DWORD started = Ms();
		bool ok = Download(link, url, status, body) && status == 200 && body.size() > 100;
		if (url.find("w=1920") != std::string::npos)
			Log("Images: big picture in %u ms (%u KB)", Ms() - started, (unsigned)(body.size() / 1024));
		// Decoded here, not on the render thread: a big JPEG takes the console about half a second. Only one loader
		// decodes at a time; the render thread creates no textures while they run (only at start and for a stream).
		D3DTexture* texture = nullptr;
		if (ok) {
			DWORD decodeStart = Ms();
			EnterCriticalSection(&decodeLock);
			HRESULT hr = D3DXCreateTextureFromFileInMemoryEx(device, body.data(), (UINT)body.size(), D3DX_DEFAULT_NONPOW2,
				D3DX_DEFAULT_NONPOW2, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, D3DX_FILTER_NONE, D3DX_FILTER_NONE, 0, nullptr,
				nullptr, &texture);
			LeaveCriticalSection(&decodeLock);
			if (FAILED(hr)) {
				Log("Images: decoding %s failed (0x%08x, %u bytes)", url.c_str(), (unsigned)hr, (unsigned)body.size());
				texture = nullptr;
			} else if (url.find("w=1920") != std::string::npos) {
				Log("Images: big picture decoded in %u ms", Ms() - decodeStart);
			}
		}
		EnterCriticalSection(&lock);
		Entry& entry = entries[url];
		entry.texture = texture;
		entry.textureBytes = 0;
		D3DSURFACE_DESC desc;
		if (texture && SUCCEEDED(texture->GetLevelDesc(0, &desc)))
			entry.textureBytes = desc.Width * desc.Height * 4;
		entry.state = texture ? READY : FAILED;
		InterlockedDecrement(&busy);
		LeaveCriticalSection(&lock);
		if (!ok)
			Log("Images: %s failed (HTTP %d)", url.c_str(), status);
		SetEvent(wake);    // there may be more
	}
}

}  // namespace

void ImagesInit(D3DDevice* d) {
	device = d;
	InitializeCriticalSection(&lock);
	InitializeCriticalSection(&decodeLock);
	wake = CreateEvent(nullptr, FALSE, FALSE, nullptr);
	// Hardware threads 3-5 are free outside a stream (the decoder's), and the loaders only work then
	for (int i = 0; i < LINKS; i++) {
		HANDLE thread = CreateThread(nullptr, 256 * 1024, Loader, (LPVOID)(INT_PTR)i, CREATE_SUSPENDED, nullptr);
		XSetThreadProcessor(thread, 3 + i);
		ResumeThread(thread);
	}
}

void ImagesFrame() {
	frame++;
	// Over the limits (a count, and memory: a sharp game page picture alone is 8 MB), free the textures unused the
	// longest. The GPU is idle at the start of a frame.
	int count = 0;
	unsigned int bytes = 0;
	for (std::map<std::string, Entry>::iterator it = entries.begin(); it != entries.end(); ++it)
		if (it->second.texture) {
			count++;
			bytes += it->second.textureBytes;
		}
	while (count > MAX_TEXTURES || bytes > MEMORY_BUDGET) {
		std::map<std::string, Entry>::iterator oldest = entries.end();
		for (std::map<std::string, Entry>::iterator it = entries.begin(); it != entries.end(); ++it)
			if (it->second.texture && frame - it->second.usedFrame > (count > MAX_TEXTURES ? KEEP_FRAMES : 30) &&
				(oldest == entries.end() || it->second.usedFrame < oldest->second.usedFrame))
				oldest = it;
		if (oldest == entries.end())
			break;
		EnterCriticalSection(&lock);
		oldest->second.texture->Release();
		oldest->second.texture = nullptr;
		oldest->second.state = WANTED;    // fetched again if it comes back on screen
		bytes -= oldest->second.textureBytes;
		LeaveCriticalSection(&lock);
		count--;
	}
}

D3DTexture* ImagesGet(const std::string& url, int urgency) {
	if (url.empty())
		return nullptr;
	EnterCriticalSection(&lock);
	std::map<std::string, Entry>::iterator it = entries.find(url);
	bool added = false;
	if (it == entries.end()) {
		Entry entry;
		entry.state = WANTED;
		entry.texture = nullptr;
		entry.textureBytes = 0;
		entry.usedFrame = 0;
		entry.priority = 0;
		it = entries.insert(std::make_pair(url, entry)).first;
		added = true;
	}
	it->second.usedFrame = frame;
	it->second.priority = frame + urgency * 100000;
	D3DTexture* texture = it->second.state == READY ? it->second.texture : nullptr;
	LeaveCriticalSection(&lock);
	if (added)
		SetEvent(wake);
	return texture;
}

void ImagesWaitIdle() {
	while (busy > 0)
		Sleep(10);
}
