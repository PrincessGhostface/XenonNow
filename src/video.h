#pragma once
#include "platform.h"
#include <string>

// H.264 from the stream to pictures: RTP depacketizing (RFC 6184) on the network thread, FFmpeg decoding on a thread
// of its own, and the newest picture handed to the renderer.
bool VideoStart(std::string& error);
void VideoStop();

// Network thread: one decrypted RTP payload of the video stream
void VideoPacket(const unsigned char* payload, size_t length, uint16_t seq, uint32_t timestamp, bool marker);

// Network thread: true while frames are being dropped until a keyframe comes
bool VideoWaitingForKeyframe();

struct VideoStats {
	unsigned int accessUnits, keyframes, decoded, dropped, lostPackets, decodeErrors;
	unsigned int decodeMsTotal, decodeMsMax;
	int width, height;
};
VideoStats VideoGetStats();

// Render thread: the newest decoded picture in YUV 4:2:0, valid until VideoUnlockFrame
struct VideoFrame {
	int width, height;
	const unsigned char* planes[3];
	int pitches[3];
	unsigned int number;    // counts up with every new picture
};
bool VideoLockFrame(VideoFrame& frame);
void VideoUnlockFrame();
