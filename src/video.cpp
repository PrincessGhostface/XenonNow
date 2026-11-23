// RTP H.264 depacketizing and decoding with XBMC-360's C89 port of FFmpeg 1.2 (LGPL-2.1)
#include "video.h"
#include <string.h>
#include <stdio.h>
#include <deque>
#include <vector>

#define __STDC_CONSTANT_MACROS
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/log.h>
extern AVCodec ff_h264_decoder;
// The Xbox port of pthreads-win32 has to be initialised once before FFmpeg starts its threads (its README.Xbox)
int ptw32_processInitialize(void);

// pthreads only needs these debug monitor calls for asynchronous cancellation, which FFmpeg never uses. Stubs keep
// gfn360 from importing xbdm, so it runs on consoles without it.
HRESULT DmGetThreadContext(DWORD, PVOID) { return E_FAIL; }
HRESULT DmSetThreadContext(DWORD, PVOID) { return E_FAIL; }
}

namespace {

const int DECODE_THREADS = 3;
const size_t MAX_QUEUE = 3;
const int BUFFERS = 3;

struct AccessUnit {
	std::vector<unsigned char> data;
	bool key;
};

// Depacketizer state, network thread only
std::vector<unsigned char> au;
uint32_t auTimestamp;
bool auBroken, auKey, fuActive, haveSeq, waitKeyframe;
uint16_t nextSeq;

// Shared between the threads
CRITICAL_SECTION lock;
HANDLE wakeDecoder;
HANDLE decoderThread;
volatile bool stopping;
std::deque<AccessUnit*> queue;
VideoStats stats;

// Decoded pictures: the decoder writes one that is neither the newest nor being drawn
unsigned char* buffers[BUFFERS];
int bufferWidth, bufferHeight;
int newest = -1, reading = -1;
unsigned int pictureNumber;

AVCodecContext* context;
AVFrame* picture;

void AppendStartCode() {
	static const unsigned char code[4] = { 0, 0, 0, 1 };
	au.insert(au.end(), code, code + 4);
}

void NoteNal(unsigned char header) {
	unsigned int type = header & 0x1F;
	if (type == 5 || type == 7)
		auKey = true;
}

void FinishAccessUnit() {
	if (au.empty())
		return;
	EnterCriticalSection(&lock);
	stats.accessUnits++;
	bool drop = auBroken || (waitKeyframe && !auKey) || queue.size() >= MAX_QUEUE;
	if (drop) {
		stats.dropped++;
		// Pictures after a missing one would decode with garbage, wait for the next keyframe instead
		waitKeyframe = true;
	} else {
		if (auKey) {
			stats.keyframes++;
			waitKeyframe = false;
		}
		AccessUnit* unit = new AccessUnit;
		unit->data.swap(au);
		unit->data.resize(unit->data.size() + FF_INPUT_BUFFER_PADDING_SIZE, 0);
		unit->key = auKey;
		queue.push_back(unit);
		SetEvent(wakeDecoder);
	}
	LeaveCriticalSection(&lock);
	au.clear();
	auBroken = auKey = fuActive = false;
}

void StorePicture() {
	int w = context->width, h = context->height;
	EnterCriticalSection(&lock);
	if (w != bufferWidth || h != bufferHeight) {
		if (reading >= 0) {
			LeaveCriticalSection(&lock);
			return;    // the renderer still holds a picture of the old size, skip this one
		}
		for (int i = 0; i < BUFFERS; i++) {
			delete[] buffers[i];
			buffers[i] = new unsigned char[w * h * 3 / 2];
		}
		bufferWidth = w;
		bufferHeight = h;
		newest = -1;
		stats.width = w;
		stats.height = h;
		Log("Video: %dx%d", w, h);
	}
	int target = 0;
	while (target == newest || target == reading)
		target++;
	LeaveCriticalSection(&lock);

	unsigned char* out = buffers[target];
	for (int y = 0; y < h; y++)
		memcpy(out + y * w, picture->data[0] + y * picture->linesize[0], w);
	out += w * h;
	for (int plane = 1; plane <= 2; plane++) {
		for (int y = 0; y < h / 2; y++)
			memcpy(out + y * (w / 2), picture->data[plane] + y * picture->linesize[plane], w / 2);
		out += (w / 2) * (h / 2);
	}

	EnterCriticalSection(&lock);
	newest = target;
	pictureNumber++;
	LeaveCriticalSection(&lock);
}

DWORD WINAPI DecodeThread(LPVOID) {
	while (!stopping) {
		WaitForSingleObject(wakeDecoder, 100);
		while (!stopping) {
			EnterCriticalSection(&lock);
			AccessUnit* unit = nullptr;
			if (!queue.empty()) {
				unit = queue.front();
				queue.pop_front();
			}
			LeaveCriticalSection(&lock);
			if (!unit)
				break;
			AVPacket packet;
			av_init_packet(&packet);
			packet.data = &unit->data[0];
			packet.size = (int)(unit->data.size() - FF_INPUT_BUFFER_PADDING_SIZE);
			if (unit->key)
				packet.flags |= AV_PKT_FLAG_KEY;
			int gotPicture = 0;
			DWORD start = Ms();
			int result = avcodec_decode_video2(context, picture, &gotPicture, &packet);
			DWORD took = Ms() - start;
			delete unit;
			EnterCriticalSection(&lock);
			stats.decodeMsTotal += took;
			if (took > stats.decodeMsMax)
				stats.decodeMsMax = took;
			if (result < 0)
				stats.decodeErrors++;
			else if (gotPicture)
				stats.decoded++;
			LeaveCriticalSection(&lock);
			if (result >= 0 && gotPicture)
				StorePicture();
		}
	}
	return 0;
}

void LogCallback(void*, int level, const char* format, va_list args) {
	if (level > AV_LOG_ERROR)
		return;
	char text[256];
	_vsnprintf(text, sizeof(text) - 1, format, args);
	text[sizeof(text) - 1] = 0;
	size_t length = strlen(text);
	while (length && (text[length - 1] == '\n' || text[length - 1] == '\r'))
		text[--length] = 0;
	Log("FFmpeg: %s", text);
}

}  // namespace

bool VideoStart(std::string& error) {
	static bool once = false;
	if (!once) {
		once = true;
		ptw32_processInitialize();
		av_log_set_callback(LogCallback);
		avcodec_register(&ff_h264_decoder);
		InitializeCriticalSection(&lock);
		wakeDecoder = CreateEvent(NULL, FALSE, FALSE, NULL);
	}
	AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_H264);
	context = codec ? avcodec_alloc_context3(codec) : nullptr;
	picture = avcodec_alloc_frame();
	if (!context || !picture) {
		error = "FFmpeg has no H.264 decoder";
		return false;
	}
	context->thread_count = DECODE_THREADS;
	context->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
	context->flags2 |= CODEC_FLAG2_FAST;
	// game:\fastdecode.txt skips the deblocking filter: faster, a little blocky
	std::string flag;
	if (ReadFileString("game:\\fastdecode.txt", flag)) {
		context->skip_loop_filter = AVDISCARD_ALL;
		Log("Video: deblocking off (fastdecode.txt)");
	}
	if (avcodec_open2(context, codec, nullptr) < 0) {
		error = "opening the H.264 decoder failed";
		return false;
	}
	au.clear();
	auBroken = auKey = fuActive = haveSeq = false;
	waitKeyframe = true;
	memset(&stats, 0, sizeof(stats));
	stopping = false;
	decoderThread = CreateThread(nullptr, 256 * 1024, DecodeThread, nullptr, CREATE_SUSPENDED, nullptr);
	XSetThreadProcessor(decoderThread, 4);
	ResumeThread(decoderThread);
	Log("Video: H.264 decoder ready, %d threads", DECODE_THREADS);
	return true;
}

void VideoPacket(const unsigned char* payload, size_t length, uint16_t seq, uint32_t timestamp, bool marker) {
	if (!length)
		return;
	if (haveSeq && seq != nextSeq) {
		EnterCriticalSection(&lock);
		stats.lostPackets += (uint16_t)(seq - nextSeq);
		LeaveCriticalSection(&lock);
		auBroken = true;
	}
	haveSeq = true;
	nextSeq = (uint16_t)(seq + 1);
	if (!au.empty() && timestamp != auTimestamp)
		FinishAccessUnit();
	auTimestamp = timestamp;

	unsigned int type = payload[0] & 0x1F;
	if (type >= 1 && type <= 23) {
		AppendStartCode();
		au.insert(au.end(), payload, payload + length);
		NoteNal(payload[0]);
	} else if (type == 24) {
		size_t at = 1;
		while (at + 2 < length) {
			size_t size = (payload[at] << 8) | payload[at + 1];
			if (!size || at + 2 + size > length)
				break;
			AppendStartCode();
			au.insert(au.end(), payload + at + 2, payload + at + 2 + size);
			NoteNal(payload[at + 2]);
			at += 2 + size;
		}
	} else if (type == 28 && length > 2) {
		unsigned char header = payload[1];
		if (header & 0x80) {
			AppendStartCode();
			unsigned char nal = (unsigned char)((payload[0] & 0xE0) | (header & 0x1F));
			au.push_back(nal);
			NoteNal(nal);
			fuActive = true;
		} else if (!fuActive) {
			auBroken = true;
		}
		if (fuActive)
			au.insert(au.end(), payload + 2, payload + length);
		if (header & 0x40)
			fuActive = false;
	}
	if (marker)
		FinishAccessUnit();
}

bool VideoWaitingForKeyframe() {
	return waitKeyframe;
}

VideoStats VideoGetStats() {
	EnterCriticalSection(&lock);
	VideoStats copy = stats;
	LeaveCriticalSection(&lock);
	return copy;
}

bool VideoLockFrame(VideoFrame& frame) {
	if (!wakeDecoder)
		return false;
	EnterCriticalSection(&lock);
	if (newest < 0) {
		LeaveCriticalSection(&lock);
		return false;
	}
	reading = newest;
	frame.width = bufferWidth;
	frame.height = bufferHeight;
	frame.number = pictureNumber;
	unsigned char* base = buffers[reading];
	frame.planes[0] = base;
	frame.planes[1] = base + bufferWidth * bufferHeight;
	frame.planes[2] = frame.planes[1] + (bufferWidth / 2) * (bufferHeight / 2);
	frame.pitches[0] = bufferWidth;
	frame.pitches[1] = frame.pitches[2] = bufferWidth / 2;
	LeaveCriticalSection(&lock);
	return true;
}

void VideoUnlockFrame() {
	EnterCriticalSection(&lock);
	reading = -1;
	LeaveCriticalSection(&lock);
}

void VideoStop() {
	if (!decoderThread)
		return;
	stopping = true;
	SetEvent(wakeDecoder);
	// FFmpeg's frame threads can block shutting down on the pthreads port, so this never waits for long and leaves the
	// decoder itself alone: gfn360 exits right after a stream
	if (WaitForSingleObject(decoderThread, 2000) != WAIT_OBJECT_0) {
		Log("Video: the decoder didn't stop, leaving it");
		return;
	}
	CloseHandle(decoderThread);
	decoderThread = nullptr;
	EnterCriticalSection(&lock);
	while (!queue.empty()) {
		delete queue.front();
		queue.pop_front();
	}
	LeaveCriticalSection(&lock);
	Log("Video: decoder stopped");
}
