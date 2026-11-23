// Opus audio from the stream, decoded with libopus 1.5.2 (BSD-3) and played through XAudio2
#include "audio.h"
#include <xaudio2.h>
#include <string.h>
#include <deque>
#include <vector>
#include <opus.h>

namespace {

const int RATE = 48000;
const int CHANNELS = 2;
// The longest Opus frame is 120 ms
const int MAX_FRAME = RATE * 120 / 1000;
// Sound waiting to be played: playback starts once this much is queued, and decoded frames are skipped while more
// than the maximum is, so the sound stays close to the picture
const int PREBUFFER_SAMPLES = RATE * 80 / 1000;
const int MAX_QUEUED_SAMPLES = RATE * 200 / 1000;
// Buffers handed to XAudio2, reused in turn once played
const int SLOTS = 32;
// Packets waiting for the decoder; more than this and the oldest go
const size_t MAX_PACKETS = 50;
// Gaps up to this many packets are filled in, longer ones are skipped over
const int MAX_CONCEAL = 5;

struct Packet {
	std::vector<unsigned char> data;
	uint16_t seq;
};

CRITICAL_SECTION lock;
HANDLE wake;
HANDLE thread;
volatile bool stopping;
std::deque<Packet*> packets;
AudioStats stats;

// Decoder thread only
OpusDecoder* decoder;
IXAudio2* xaudio;
IXAudio2MasteringVoice* master;
IXAudio2SourceVoice* voice;
short* slots[SLOTS];
int slotSamples[SLOTS];
unsigned int submitted;
bool playing;
bool haveSeq;
uint16_t nextSeq;
int lastFrame = RATE / 50;

void Count(unsigned int AudioStats::*field) {
	EnterCriticalSection(&lock);
	stats.*field += 1;
	LeaveCriticalSection(&lock);
}

void Submit(const short* pcm, int samples) {
	XAUDIO2_VOICE_STATE state;
	voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
	unsigned int queued = state.BuffersQueued;
	int queuedSamples = 0;
	for (unsigned int i = 0; i < queued; i++)
		queuedSamples += slotSamples[(submitted - 1 - i) % SLOTS];
	if (playing && queued == 0) {
		// Ran dry: build the buffer back up before playing again
		voice->Stop(0);
		playing = false;
		Count(&AudioStats::underruns);
	}
	if (queuedSamples + samples > MAX_QUEUED_SAMPLES || queued >= SLOTS - 1) {
		Count(&AudioStats::dropped);
		return;
	}
	int slot = submitted % SLOTS;
	memcpy(slots[slot], pcm, samples * CHANNELS * sizeof(short));
	slotSamples[slot] = samples;
	XAUDIO2_BUFFER buffer;
	memset(&buffer, 0, sizeof(buffer));
	buffer.AudioBytes = samples * CHANNELS * sizeof(short);
	buffer.pAudioData = (const BYTE*)slots[slot];
	if (FAILED(voice->SubmitSourceBuffer(&buffer)))
		return;
	submitted++;
	queuedSamples += samples;
	if (!playing && queuedSamples >= PREBUFFER_SAMPLES) {
		voice->Start(0);
		playing = true;
	}
	unsigned int queuedMs = queuedSamples * 1000 / RATE;
	EnterCriticalSection(&lock);
	if (queuedMs > stats.queuedMsMax)
		stats.queuedMsMax = queuedMs;
	LeaveCriticalSection(&lock);
}

// Decodes one frame (data NULL: conceal a lost one; fec: rebuild the lost one before data from data's FEC) and plays it
void Decode(const unsigned char* data, int length, int frame, bool fec) {
	static short pcm[MAX_FRAME * CHANNELS];
	int samples = opus_decode(decoder, data, length, pcm, frame, fec ? 1 : 0);
	if (samples <= 0) {
		Count(&AudioStats::errors);
		return;
	}
	Submit(pcm, samples);
}

void Handle(Packet* packet) {
	const unsigned char* data = &packet->data[0];
	int length = (int)packet->data.size();
	int frame = opus_packet_get_nb_samples(data, length, RATE);
	if (frame <= 0 || frame > MAX_FRAME) {
		Count(&AudioStats::errors);
		return;
	}
	if (haveSeq) {
		int gap = (int16_t)(packet->seq - nextSeq);
		if (gap < 0) {
			Count(&AudioStats::dropped);    // late or repeated
			return;
		}
		if (gap > 0 && gap <= MAX_CONCEAL) {
			for (int i = 0; i < gap; i++) {
				// The last missing frame comes back from this packet's FEC data, the ones before it are concealed
				if (i == gap - 1)
					Decode(data, length, frame, true);
				else
					Decode(nullptr, 0, lastFrame, false);
				Count(&AudioStats::concealed);
			}
		}
	}
	haveSeq = true;
	nextSeq = (uint16_t)(packet->seq + 1);
	lastFrame = frame;
	Decode(data, length, frame, false);
	Count(&AudioStats::decoded);
}

DWORD WINAPI AudioThread(LPVOID) {
	while (!stopping) {
		WaitForSingleObject(wake, 50);
		while (!stopping) {
			EnterCriticalSection(&lock);
			Packet* packet = nullptr;
			if (!packets.empty()) {
				packet = packets.front();
				packets.pop_front();
			}
			LeaveCriticalSection(&lock);
			if (!packet)
				break;
			Handle(packet);
			delete packet;
		}
	}
	return 0;
}

void Release() {
	if (voice) {
		voice->Stop(0);
		voice->DestroyVoice();
		voice = nullptr;
	}
	if (master) {
		master->DestroyVoice();
		master = nullptr;
	}
	if (xaudio) {
		xaudio->Release();
		xaudio = nullptr;
	}
	if (decoder) {
		opus_decoder_destroy(decoder);
		decoder = nullptr;
	}
}

}  // namespace

bool AudioStart(std::string& error) {
	static bool once = false;
	if (!once) {
		once = true;
		InitializeCriticalSection(&lock);
		wake = CreateEvent(NULL, FALSE, FALSE, NULL);
		for (int i = 0; i < SLOTS; i++)
			slots[i] = new short[MAX_FRAME * CHANNELS];
	}
	int result = OPUS_OK;
	decoder = opus_decoder_create(RATE, CHANNELS, &result);
	if (!decoder || result != OPUS_OK) {
		error = "creating the Opus decoder failed";
		Release();
		return false;
	}
	// XAudio2's own thread goes on the first core: by default it would share the third with FFmpeg's decoder threads
	HRESULT hr = XAudio2Create(&xaudio, 0, XboxThread1);
	if (SUCCEEDED(hr))
		hr = xaudio->CreateMasteringVoice(&master);
	WAVEFORMATEX format;
	memset(&format, 0, sizeof(format));
	format.wFormatTag = WAVE_FORMAT_PCM;
	format.nChannels = CHANNELS;
	format.nSamplesPerSec = RATE;
	format.wBitsPerSample = 16;
	format.nBlockAlign = CHANNELS * 2;
	format.nAvgBytesPerSec = RATE * format.nBlockAlign;
	if (SUCCEEDED(hr))
		hr = xaudio->CreateSourceVoice(&voice, &format);
	if (FAILED(hr)) {
		char text[64];
		_snprintf(text, sizeof(text), "XAudio2 setup failed (0x%08X)", (unsigned)hr);
		text[sizeof(text) - 1] = 0;
		error = text;
		Release();
		return false;
	}
	memset(&stats, 0, sizeof(stats));
	memset(slotSamples, 0, sizeof(slotSamples));
	submitted = 0;
	playing = haveSeq = false;
	lastFrame = RATE / 50;
	stopping = false;
	// libopus puts its scratch buffers on the stack (USE_ALLOCA)
	thread = CreateThread(nullptr, 256 * 1024, AudioThread, nullptr, CREATE_SUSPENDED, nullptr);
	XSetThreadProcessor(thread, 1);
	ResumeThread(thread);
	Log("Audio: Opus decoder and XAudio2 ready, %d Hz stereo", RATE);
	return true;
}

void AudioPacket(const unsigned char* payload, size_t length, uint16_t seq) {
	if (!thread || !length)
		return;
	Packet* packet = new Packet;
	packet->data.assign(payload, payload + length);
	packet->seq = seq;
	EnterCriticalSection(&lock);
	stats.packets++;
	packets.push_back(packet);
	while (packets.size() > MAX_PACKETS) {
		delete packets.front();
		packets.pop_front();
		stats.dropped++;
	}
	LeaveCriticalSection(&lock);
	SetEvent(wake);
}

AudioStats AudioGetStats() {
	AudioStats copy;
	memset(&copy, 0, sizeof(copy));
	if (!thread)
		return copy;
	EnterCriticalSection(&lock);
	copy = stats;
	stats.queuedMsMax = 0;    // a peak per call
	LeaveCriticalSection(&lock);
	return copy;
}

void AudioStop() {
	if (!thread)
		return;
	stopping = true;
	SetEvent(wake);
	if (WaitForSingleObject(thread, 1000) != WAIT_OBJECT_0) {
		Log("Audio: the decoder thread didn't stop, leaving it");
		return;
	}
	CloseHandle(thread);
	thread = nullptr;
	Release();
	EnterCriticalSection(&lock);
	while (!packets.empty()) {
		delete packets.front();
		packets.pop_front();
	}
	LeaveCriticalSection(&lock);
	Log("Audio: stopped");
}
