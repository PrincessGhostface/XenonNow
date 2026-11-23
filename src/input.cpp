// The NVST input channel's binary format, following OpenNOW-vita (MPL-2.0, src/gfn/input_protocol.rs). Packet types
// and payload fields are little-endian, the v3 wrapper is big-endian; the console is big-endian, so every field is
// written byte by byte.
#include "input.h"

namespace {

const uint32_t INPUT_HEARTBEAT = 2;
const uint32_t INPUT_GAMEPAD = 12;
const unsigned char WRAPPER_LEGACY_INPUT = 0x21;
const unsigned char WRAPPER_VERSION_MARKER = 0x23;
const unsigned int GAMEPAD_PAYLOAD_SIZE = 26;
const unsigned int GAMEPAD_INNER_SIZE = 20;
const unsigned int GAMEPAD_RESERVED_MARKER = 85;

uint64_t NowUs() {
	static LARGE_INTEGER frequency;
	if (!frequency.QuadPart)
		QueryPerformanceFrequency(&frequency);
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	return (uint64_t)(now.QuadPart / frequency.QuadPart) * 1000000 +
		(uint64_t)(now.QuadPart % frequency.QuadPart) * 1000000 / frequency.QuadPart;
}

void Le16(std::string& out, unsigned int v) {
	out += (char)(v & 0xFF);
	out += (char)((v >> 8) & 0xFF);
}

void Le32(std::string& out, uint32_t v) {
	for (int i = 0; i < 4; i++)
		out += (char)((v >> (8 * i)) & 0xFF);
}

void Le64(std::string& out, uint64_t v) {
	for (int i = 0; i < 8; i++)
		out += (char)((v >> (8 * i)) & 0xFF);
}

void Be16(std::string& out, unsigned int v) {
	out += (char)((v >> 8) & 0xFF);
	out += (char)(v & 0xFF);
}

void Be64(std::string& out, uint64_t v) {
	for (int i = 7; i >= 0; i--)
		out += (char)((v >> (8 * i)) & 0xFF);
}

// v3: [0x23][u64 BE timestamp][0x21][u16 BE length][payload], v2: the bare payload
std::string WrapLegacy(const InputEncoder& encoder, uint64_t timestamp, const std::string& payload) {
	if (encoder.version < 3)
		return payload;
	std::string out(1, (char)WRAPPER_VERSION_MARKER);
	Be64(out, timestamp);
	out += (char)WRAPPER_LEGACY_INPUT;
	Be16(out, (unsigned int)payload.size());
	return out + payload;
}

}  // namespace

void InputInit(InputEncoder& encoder) {
	encoder.version = 2;
	encoder.startUs = NowUs();
}

// Either [526 u16 LE][version u16 LE], or a leading 0x0e byte with the version in the first word
bool InputHandshake(InputEncoder& encoder, const unsigned char* data, size_t length) {
	if (length < 2)
		return false;
	unsigned int first = data[0] | (data[1] << 8);
	if (first == 526) {
		encoder.version = length >= 4 ? (data[2] | (data[3] << 8)) : 2;
		return true;
	}
	if (data[0] == 0x0e) {
		encoder.version = first;
		return true;
	}
	return false;
}

std::string InputHeartbeat(const InputEncoder&) {
	std::string out;
	Le32(out, INPUT_HEARTBEAT);
	return out;
}

std::string InputGamepad(const InputEncoder& encoder, int controller, unsigned int bitmap, const XINPUT_GAMEPAD& pad) {
	uint64_t timestamp = NowUs() - encoder.startUs;
	std::string payload;
	Le32(payload, INPUT_GAMEPAD);
	Le16(payload, GAMEPAD_PAYLOAD_SIZE);
	Le16(payload, (unsigned int)controller);
	Le16(payload, bitmap);
	Le16(payload, GAMEPAD_INNER_SIZE);
	Le16(payload, pad.wButtons);
	Le16(payload, pad.bLeftTrigger | (pad.bRightTrigger << 8));
	Le16(payload, (uint16_t)pad.sThumbLX);
	Le16(payload, (uint16_t)pad.sThumbLY);
	Le16(payload, (uint16_t)pad.sThumbRX);
	Le16(payload, (uint16_t)pad.sThumbRY);
	Le16(payload, 0);
	Le16(payload, GAMEPAD_RESERVED_MARKER);
	Le16(payload, 0);
	Le64(payload, timestamp);
	return WrapLegacy(encoder, timestamp, payload);
}
