#pragma once
#include "platform.h"
#include <string>

// GeForce NOW's input channel format (OpenNOW-vita's input_protocol.rs): controller state in XInput conventions,
// plus a heartbeat every 2 s.
struct InputEncoder {
	int version;            // the server's input protocol version, 3 adds a timestamp wrapper
	uint64_t startUs;
};

void InputInit(InputEncoder& encoder);
// Reads the server's first message on the input channel, returns false if it isn't the version handshake
bool InputHandshake(InputEncoder& encoder, const unsigned char* data, size_t length);
std::string InputHeartbeat(const InputEncoder& encoder);
std::string InputGamepad(const InputEncoder& encoder, int controller, unsigned int bitmap, const XINPUT_GAMEPAD& pad);
