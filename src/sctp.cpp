// WebRTC data channels without usrsctp: just enough SCTP (RFC 4960) and DCEP (RFC 8832) for GeForce NOW's input
// and control channels. One chunk per packet, no congestion control: the traffic is a few small messages a second.
#include "sctp.h"
#include <string.h>
#include <deque>
#include <vector>

namespace {

enum State { CLOSED, COOKIE_WAIT, COOKIE_ECHOED, ESTABLISHED };

const int PORT = 5000;
const uint32_t WINDOW = 131072;
const unsigned int STREAMS = 1024;

const uint32_t PPID_DCEP = 50, PPID_STRING = 51, PPID_BINARY = 53, PPID_STRING_EMPTY = 56, PPID_BINARY_EMPTY = 57;

struct Channel {
	int stream;
	std::string label;
	bool open;
	bool unordered;
	uint16_t ssn;
};

struct Outgoing {
	uint32_t tsn;
	std::string chunk;
	DWORD queued;    // first sent
	DWORD sent;
	DWORD timeout;
	int missingReports;    // SACKs that acknowledged later TSNs but not this one
};

// Input waits behind a lost message on the ordered channel, so a loss is resent quickly: after this long without an
// acknowledgement (the cloud PC is tens of milliseconds away), or as soon as SACKs report it missing (RFC 4960 7.2.4)
const DWORD FIRST_TIMEOUT_MS = 150;
const int FAST_RETRANSMIT_REPORTS = 2;

struct Partial {
	int stream;
	std::string data;
};

void Put16(unsigned char* p, unsigned int v) {
	p[0] = (unsigned char)(v >> 8);
	p[1] = (unsigned char)v;
}

void Put32(unsigned char* p, uint32_t v) {
	p[0] = (unsigned char)(v >> 24);
	p[1] = (unsigned char)(v >> 16);
	p[2] = (unsigned char)(v >> 8);
	p[3] = (unsigned char)v;
}

unsigned int Get16(const unsigned char* p) {
	return (p[0] << 8) | p[1];
}

uint32_t Get32(const unsigned char* p) {
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

// TSN comparison with wraparound (serial number arithmetic)
bool After(uint32_t a, uint32_t b) {
	return (int32_t)(a - b) > 0;
}

uint32_t Crc32c(const unsigned char* data, size_t length) {
	static uint32_t table[256];
	static bool ready = false;
	if (!ready) {
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t c = i;
			for (int k = 0; k < 8; k++)
				c = c & 1 ? 0x82F63B78 ^ (c >> 1) : c >> 1;
			table[i] = c;
		}
		ready = true;
	}
	uint32_t crc = 0xFFFFFFFF;
	for (size_t i = 0; i < length; i++)
		crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
	return ~crc;
}

std::string Chunk(unsigned char type, unsigned char flags, const std::string& value) {
	std::string chunk(4, '\0');
	chunk[0] = (char)type;
	chunk[1] = (char)flags;
	Put16((unsigned char*)&chunk[2], (unsigned int)(4 + value.size()));
	chunk += value;
	while (chunk.size() % 4)
		chunk += '\0';
	return chunk;
}

std::string Bytes32(uint32_t v) {
	std::string s(4, '\0');
	Put32((unsigned char*)&s[0], v);
	return s;
}

std::string Bytes16(unsigned int v) {
	std::string s(2, '\0');
	Put16((unsigned char*)&s[0], v);
	return s;
}

}  // namespace

struct Sctp {
	SctpOutput output;
	SctpMessage message;
	void* context;
	State state;
	uint32_t myTag, peerTag;
	uint32_t initialTsn, nextTsn;
	uint32_t peerCumTsn;
	bool peerTsnKnown;
	std::vector<uint32_t> receivedAbove;   // TSNs received beyond the cumulative one
	std::string cookie;                    // the peer's, echoed back
	DWORD setupSent;
	int setupTries;
	std::vector<Channel> channels;
	std::deque<Outgoing> unacked;
	std::vector<Partial> partials;
	SctpStats stats;
};

namespace {

void SendPacket(Sctp* s, uint32_t tag, const std::string& chunk) {
	std::string packet(12, '\0');
	unsigned char* p = (unsigned char*)&packet[0];
	Put16(p, PORT);
	Put16(p + 2, PORT);
	Put32(p + 4, tag);
	packet += chunk;
	uint32_t crc = Crc32c((const unsigned char*)packet.data(), packet.size());
	// The checksum goes out least significant byte first (RFC 4960 appendix B)
	p = (unsigned char*)&packet[0];
	p[8] = (unsigned char)crc;
	p[9] = (unsigned char)(crc >> 8);
	p[10] = (unsigned char)(crc >> 16);
	p[11] = (unsigned char)(crc >> 24);
	s->output(s->context, (const unsigned char*)packet.data(), packet.size());
}

// INIT and INIT ACK share a layout; INIT ACK adds our state cookie
std::string InitValue(Sctp* s, bool withCookie) {
	std::string value = Bytes32(s->myTag) + Bytes32(WINDOW) + Bytes16(STREAMS) + Bytes16(STREAMS) + Bytes32(s->initialTsn);
	value += Bytes16(0xC000) + Bytes16(4);                                // Forward-TSN supported (PR-SCTP)
	value += Bytes16(0x8008) + Bytes16(5) + std::string(1, (char)192) + std::string(3, '\0');    // supported: FORWARD TSN
	if (withCookie) {
		unsigned char random[16];
		RandomBytes(random, sizeof(random));
		value += Bytes16(7) + Bytes16(4 + 16) + std::string((const char*)random, 16);
	}
	return value;
}

void SendInit(Sctp* s) {
	SendPacket(s, 0, Chunk(1, 0, InitValue(s, false)));
	s->setupSent = Ms();
	s->setupTries++;
}

void SendCookieEcho(Sctp* s) {
	SendPacket(s, s->peerTag, Chunk(10, 0, s->cookie));
	s->setupSent = Ms();
	s->setupTries++;
}

void SendSack(Sctp* s) {
	std::string value = Bytes32(s->peerCumTsn) + Bytes32(WINDOW) + Bytes16(0) + Bytes16(0);
	SendPacket(s, s->peerTag, Chunk(3, 0, value));
}

Channel* FindChannel(Sctp* s, int stream) {
	for (size_t i = 0; i < s->channels.size(); i++)
		if (s->channels[i].stream == stream)
			return &s->channels[i];
	return nullptr;
}

bool SendData(Sctp* s, int stream, uint32_t ppid, const std::string& payload, bool unordered) {
	if (s->state != ESTABLISHED)
		return false;
	Channel* channel = FindChannel(s, stream);
	uint16_t ssn = 0;
	if (!unordered && channel)
		ssn = channel->ssn++;
	uint32_t tsn = s->nextTsn++;
	std::string value = Bytes32(tsn) + Bytes16(stream) + Bytes16(ssn) + Bytes32(ppid) + payload;
	Outgoing out;
	out.tsn = tsn;
	out.chunk = Chunk(0, (unsigned char)(0x03 | (unordered ? 0x04 : 0)), value);    // B and E: one whole message
	out.queued = out.sent = Ms();
	out.timeout = FIRST_TIMEOUT_MS;
	out.missingReports = 0;
	s->unacked.push_back(out);
	SendPacket(s, s->peerTag, out.chunk);
	return true;
}

void HandleDcep(Sctp* s, int stream, const unsigned char* data, size_t length) {
	if (!length)
		return;
	if (data[0] == 0x03 && length >= 12) {
		// DATA_CHANNEL_OPEN from the peer
		size_t labelLength = Get16(data + 8);
		std::string label = 12 + labelLength <= length ? std::string((const char*)data + 12, labelLength) : std::string();
		Channel* channel = FindChannel(s, stream);
		if (!channel) {
			Channel added;
			added.stream = stream;
			added.ssn = 0;
			s->channels.push_back(added);
			channel = &s->channels.back();
		}
		channel->label = label;
		channel->open = true;
		channel->unordered = (data[1] & 0x80) != 0;
		Log("Data channel \"%s\" opened by the server on stream %d", label.c_str(), stream);
		SendData(s, stream, PPID_DCEP, std::string(1, (char)0x02), false);    // DATA_CHANNEL_ACK
	} else if (data[0] == 0x02) {
		Channel* channel = FindChannel(s, stream);
		if (channel && !channel->open) {
			channel->open = true;
			Log("Data channel \"%s\" open", channel->label.c_str());
		}
	}
}

void Deliver(Sctp* s, int stream, uint32_t ppid, const unsigned char* data, size_t length) {
	if (ppid == PPID_DCEP) {
		HandleDcep(s, stream, data, length);
		return;
	}
	if (ppid == PPID_STRING_EMPTY || ppid == PPID_BINARY_EMPTY)
		length = 0;
	else if (ppid != PPID_STRING && ppid != PPID_BINARY)
		return;
	Channel* channel = FindChannel(s, stream);
	s->message(s->context, stream, channel ? channel->label : std::string(), data, length);
}

// Returns false for a TSN seen before
bool AcceptTsn(Sctp* s, uint32_t tsn) {
	if (!After(tsn, s->peerCumTsn))
		return false;
	for (size_t i = 0; i < s->receivedAbove.size(); i++)
		if (s->receivedAbove[i] == tsn)
			return false;
	s->receivedAbove.push_back(tsn);
	bool advanced = true;
	while (advanced) {
		advanced = false;
		for (size_t i = 0; i < s->receivedAbove.size(); i++)
			if (s->receivedAbove[i] == s->peerCumTsn + 1) {
				s->peerCumTsn++;
				s->receivedAbove.erase(s->receivedAbove.begin() + i);
				advanced = true;
				break;
			}
	}
	return true;
}

void HandleData(Sctp* s, unsigned char flags, const unsigned char* value, size_t length) {
	if (length < 12)
		return;
	uint32_t tsn = Get32(value);
	int stream = (int)Get16(value + 4);
	uint32_t ppid = Get32(value + 8);
	if (!AcceptTsn(s, tsn))
		return;
	const unsigned char* data = value + 12;
	size_t size = length - 12;
	bool begin = (flags & 0x02) != 0, end = (flags & 0x01) != 0;
	if (begin && end) {
		Deliver(s, stream, ppid, data, size);
		return;
	}
	// Fragments, assumed to arrive in order
	Partial* partial = nullptr;
	for (size_t i = 0; i < s->partials.size(); i++)
		if (s->partials[i].stream == stream)
			partial = &s->partials[i];
	if (begin) {
		if (!partial) {
			Partial added;
			added.stream = stream;
			s->partials.push_back(added);
			partial = &s->partials.back();
		}
		partial->data.assign((const char*)data, size);
	} else if (partial) {
		partial->data.append((const char*)data, size);
	}
	if (end && partial) {
		std::string whole;
		whole.swap(partial->data);
		Deliver(s, stream, ppid, (const unsigned char*)whole.data(), whole.size());
	}
}

void HandleSack(Sctp* s, const unsigned char* value, size_t length) {
	if (length < 12)
		return;
	uint32_t cumulative = Get32(value);
	unsigned int gaps = Get16(value + 8);
	DWORD now = Ms();
	while (!s->unacked.empty() && !After(s->unacked.front().tsn, cumulative)) {
		DWORD waited = now - s->unacked.front().queued;
		if (waited > s->stats.slowestAckMs)
			s->stats.slowestAckMs = waited;
		s->stats.ackMsTotal += waited;
		s->stats.acks++;
		s->unacked.pop_front();
	}
	uint32_t highestAcked = cumulative;
	// Gap blocks acknowledge TSNs beyond the cumulative one
	for (unsigned int g = 0; g < gaps && 12 + 4 * (g + 1) <= length; g++) {
		uint32_t start = cumulative + Get16(value + 12 + 4 * g), stop = cumulative + Get16(value + 14 + 4 * g);
		if (After(stop, highestAcked))
			highestAcked = stop;
		for (size_t i = 0; i < s->unacked.size(); )
			if (!After(start, s->unacked[i].tsn) && !After(s->unacked[i].tsn, stop))
				s->unacked.erase(s->unacked.begin() + i);
			else
				i++;
	}
	// What's still unacknowledged below a TSN that was acknowledged got lost on the way
	for (size_t i = 0; i < s->unacked.size(); i++) {
		Outgoing& out = s->unacked[i];
		if (!After(highestAcked, out.tsn))
			break;
		if (++out.missingReports == FAST_RETRANSMIT_REPORTS) {
			SendPacket(s, s->peerTag, out.chunk);
			out.sent = now;
			s->stats.fastRetransmits++;
		}
	}
}

void TakeInit(Sctp* s, const unsigned char* value, size_t length) {
	s->peerTag = Get32(value);
	s->peerCumTsn = Get32(value + 12) - 1;
	s->peerTsnKnown = true;
	s->receivedAbove.clear();
	(void)length;
}

}  // namespace

Sctp* SctpCreate(SctpOutput output, SctpMessage message, void* context) {
	Sctp* s = new Sctp;
	s->output = output;
	s->message = message;
	s->context = context;
	s->state = CLOSED;
	do
		RandomBytes(&s->myTag, sizeof(s->myTag));
	while (!s->myTag);
	RandomBytes(&s->initialTsn, sizeof(s->initialTsn));
	s->nextTsn = s->initialTsn;
	s->peerTag = 0;
	s->peerCumTsn = 0;
	s->peerTsnKnown = false;
	s->setupSent = 0;
	s->setupTries = 0;
	memset(&s->stats, 0, sizeof(s->stats));
	return s;
}

void SctpDestroy(Sctp* s) {
	if (!s)
		return;
	if (s->state == ESTABLISHED)
		SendPacket(s, s->peerTag, Chunk(6, 0, std::string()));    // ABORT
	delete s;
}

void SctpStart(Sctp* s) {
	if (s->state != CLOSED)
		return;
	s->state = COOKIE_WAIT;
	s->setupTries = 0;
	SendInit(s);
}

void SctpReceive(Sctp* s, const unsigned char* p, size_t length) {
	if (length < 12)
		return;
	bool sack = false;
	size_t at = 12;
	while (at + 4 <= length) {
		unsigned char type = p[at], flags = p[at + 1];
		size_t chunkLength = Get16(p + at + 2);
		if (chunkLength < 4 || at + chunkLength > length)
			break;
		const unsigned char* value = p + at + 4;
		size_t valueLength = chunkLength - 4;
		switch (type) {
		case 0:     // DATA
			if (s->peerTsnKnown) {
				HandleData(s, flags, value, valueLength);
				sack = true;
			}
			break;
		case 1:     // INIT: the peer starts too, answer with our tag and a cookie
			if (valueLength >= 16) {
				TakeInit(s, value, valueLength);
				SendPacket(s, s->peerTag, Chunk(2, 0, InitValue(s, true)));
				if (s->state == CLOSED)
					s->state = COOKIE_WAIT;
			}
			break;
		case 2:     // INIT ACK
			if (s->state == COOKIE_WAIT && valueLength >= 16) {
				TakeInit(s, value, valueLength);
				size_t param = 16;
				while (param + 4 <= valueLength) {
					unsigned int paramType = Get16(value + param), paramLength = Get16(value + param + 2);
					if (paramLength < 4 || param + paramLength > valueLength)
						break;
					if (paramType == 7)
						s->cookie.assign((const char*)value + param + 4, paramLength - 4);
					param += (paramLength + 3) & ~3;
				}
				s->state = COOKIE_ECHOED;
				s->setupTries = 0;
				SendCookieEcho(s);
			}
			break;
		case 3:     // SACK
			HandleSack(s, value, valueLength);
			break;
		case 4:     // HEARTBEAT
			SendPacket(s, s->peerTag, Chunk(5, 0, std::string((const char*)value, valueLength)));
			break;
		case 6:     // ABORT
			Log("SCTP: the server aborted the association");
			s->state = CLOSED;
			return;
		case 7:     // SHUTDOWN
			Log("SCTP: the server shut the association down");
			SendPacket(s, s->peerTag, Chunk(8, 0, std::string()));
			s->state = CLOSED;
			return;
		case 9:     // ERROR
			Log("SCTP error, cause %u", valueLength >= 2 ? Get16(value) : 0);
			break;
		case 10:    // COOKIE ECHO
			SendPacket(s, s->peerTag, Chunk(11, 0, std::string()));
			if (s->state != ESTABLISHED) {
				s->state = ESTABLISHED;
				Log("SCTP association up (the server's setup)");
			}
			break;
		case 11:    // COOKIE ACK
			if (s->state != ESTABLISHED) {
				s->state = ESTABLISHED;
				Log("SCTP association up");
			}
			break;
		case 192:   // FORWARD TSN: the peer gave up on some partially reliable messages
			if (valueLength >= 4 && After(Get32(value), s->peerCumTsn)) {
				s->peerCumTsn = Get32(value);
				for (size_t i = 0; i < s->receivedAbove.size(); )
					if (!After(s->receivedAbove[i], s->peerCumTsn))
						s->receivedAbove.erase(s->receivedAbove.begin() + i);
					else
						i++;
				sack = true;
			}
			break;
		default:
			break;
		}
		at += (chunkLength + 3) & ~3;
	}
	if (sack && s->state == ESTABLISHED)
		SendSack(s);
}

void SctpPoll(Sctp* s) {
	DWORD now = Ms();
	if ((s->state == COOKIE_WAIT || s->state == COOKIE_ECHOED) && now - s->setupSent >= 1000) {
		if (s->setupTries >= 10) {
			Log("SCTP: no answer from the server");
			s->state = CLOSED;
			return;
		}
		if (s->state == COOKIE_WAIT)
			SendInit(s);
		else
			SendCookieEcho(s);
	}
	if (s->state != ESTABLISHED)
		return;
	for (size_t i = 0; i < s->unacked.size(); i++) {
		Outgoing& out = s->unacked[i];
		if (now - out.sent >= out.timeout) {
			SendPacket(s, s->peerTag, out.chunk);
			out.sent = now;
			s->stats.retransmits++;
			if (out.timeout < 4000)
				out.timeout *= 2;
		}
	}
}

SctpStats SctpTakeStats(Sctp* s) {
	SctpStats copy = s->stats;
	s->stats.slowestAckMs = s->stats.ackMsTotal = s->stats.acks = 0;    // per call
	return copy;
}

bool SctpEstablished(Sctp* s) {
	return s->state == ESTABLISHED;
}

int SctpOpenChannel(Sctp* s, const char* label, int lifetimeMs) {
	if (s->state != ESTABLISHED)
		return -1;
	int stream = 0;
	while (FindChannel(s, stream))
		stream += 2;
	Channel channel;
	channel.stream = stream;
	channel.label = label;
	channel.open = false;
	channel.unordered = lifetimeMs > 0;
	channel.ssn = 0;
	s->channels.push_back(channel);
	std::string open(1, (char)0x03);
	open += (char)(lifetimeMs > 0 ? 0x82 : 0x00);    // reliable ordered, or partially reliable timed unordered
	open += Bytes16(0) + Bytes32(lifetimeMs > 0 ? (uint32_t)lifetimeMs : 0) + Bytes16((unsigned int)strlen(label)) + Bytes16(0);
	open += label;
	SendData(s, stream, PPID_DCEP, open, false);
	return stream;
}

bool SctpChannelOpen(Sctp* s, int stream) {
	Channel* channel = FindChannel(s, stream);
	return channel && channel->open;
}

bool SctpSend(Sctp* s, int stream, const unsigned char* data, size_t length) {
	Channel* channel = FindChannel(s, stream);
	if (!channel || !channel->open)
		return false;
	if (!length)
		return SendData(s, stream, PPID_BINARY_EMPTY, std::string(1, '\0'), channel->unordered);
	return SendData(s, stream, PPID_BINARY, std::string((const char*)data, length), channel->unordered);
}
