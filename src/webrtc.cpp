// WebRTC media transport for GeForce NOW without a WebRTC stack: ICE (RFC 8445) as the controlling agent towards an
// ICE-lite server, DTLS 1.2 with use_srtp (RFC 5764) through mbedTLS, and SRTP (RFC 3711) decryption.
#include "webrtc.h"
#include "net.h"
#include <mbedtls/ssl.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/pk.h>
#include <mbedtls/ecp.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/sha256.h>
#include <mbedtls/md.h>
#include <mbedtls/aes.h>
#include <stdio.h>
#include <string.h>
#include <deque>

namespace {

const uint32_t STUN_MAGIC = 0x2112A442;
const int MAX_SSRCS = 8;
const int DTLS_TIMEOUT_MS = 15000;
const int ICE_TIMEOUT_MS = 20000;

struct Timer {
	DWORD start;
	uint32_t intermediateMs, finalMs;
};

// SRTP receive state for one SSRC (RFC 3711 3.3.1)
struct SsrcState {
	uint32_t ssrc, roc;
	uint16_t highestSeq;
	bool used;
};

struct SrtpKeys {
	mbedtls_aes_context aes;
	mbedtls_md_context_t hmac;
	unsigned char salt[14];
	size_t tagLength;
};

}  // namespace

struct Media {
	SOCKET socket;
	int localPort;
	std::string ufrag, pwd, fingerprint;
	std::string remoteUfrag, remotePwd, remoteFingerprint;
	int videoPt, rtxPt, audioPt;
	sockaddr_in target;
	bool haveTarget;

	// ICE
	unsigned char tieBreaker[8];
	unsigned char transactions[8][12];
	int nextTransaction;
	DWORD lastCheck, iceStart;
	unsigned int checksSent;
	bool iceConnected;

	// DTLS
	mbedtls_pk_context key;
	mbedtls_x509_crt cert;
	mbedtls_ssl_config conf;
	mbedtls_ssl_context ssl;
	Timer timer;
	std::deque<std::string> dtlsQueue;
	unsigned char master[48], clientRandom[32], serverRandom[32];
	mbedtls_tls_prf_types prfType;
	bool keysExported, dtlsStarted, dtlsConnected;
	DWORD dtlsStart;
	unsigned int dataChannelBytes;

	// SRTP
	SrtpKeys in;
	bool srtpReady;
	SsrcState ssrcs[MAX_SSRCS];
	bool spsLogged;

	VideoSink videoSink;
	void* videoContext;

	MediaStats stats;
	std::string failure;
};

namespace {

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

std::string FingerprintOf(const unsigned char* der, size_t length) {
	unsigned char hash[32];
	mbedtls_sha256_ret(der, length, hash, 0);
	static const char digits[] = "0123456789ABCDEF";
	std::string text;
	for (int i = 0; i < 32; i++) {
		if (i)
			text += ':';
		text += digits[hash[i] >> 4];
		text += digits[hash[i] & 15];
	}
	return text;
}

std::string RandomToken(size_t length) {
	static const char chars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
	unsigned char bytes[64];
	RandomBytes(bytes, length);
	std::string token;
	for (size_t i = 0; i < length; i++)
		token += chars[bytes[i] % (sizeof(chars) - 1)];
	return token;
}

void Fail(Media* m, const std::string& why) {
	if (m->failure.empty()) {
		m->failure = why;
		Log("Media: %s", why.c_str());
	}
}

void SendTo(Media* m, const unsigned char* data, size_t length, const sockaddr_in& to) {
	sendto(m->socket, (const char*)data, (int)length, 0, (const sockaddr*)&to, sizeof(to));
}

// ---- STUN ----

uint32_t Crc32(const unsigned char* data, size_t length) {
	static uint32_t table[256];
	static bool ready = false;
	if (!ready) {
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t c = i;
			for (int k = 0; k < 8; k++)
				c = c & 1 ? 0xEDB88320 ^ (c >> 1) : c >> 1;
			table[i] = c;
		}
		ready = true;
	}
	uint32_t crc = 0xFFFFFFFF;
	for (size_t i = 0; i < length; i++)
		crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
	return crc ^ 0xFFFFFFFF;
}

size_t StunAttribute(unsigned char* p, size_t at, unsigned int type, const void* data, size_t length) {
	Put16(p + at, type);
	Put16(p + at + 2, (unsigned int)length);
	memcpy(p + at + 4, data, length);
	size_t padded = (length + 3) & ~3;
	memset(p + at + 4 + length, 0, padded - length);
	return at + 4 + padded;
}

size_t StunHeader(unsigned char* p, unsigned int type, const unsigned char transaction[12]) {
	Put16(p, type);
	Put16(p + 2, 0);
	Put32(p + 4, STUN_MAGIC);
	memcpy(p + 8, transaction, 12);
	return 20;
}

// Adds MESSAGE-INTEGRITY (HMAC-SHA1 with the short-term password) and FINGERPRINT
size_t StunFinish(unsigned char* p, size_t at, const std::string& password) {
	unsigned char mac[20];
	Put16(p + 2, (unsigned int)(at - 20 + 24));
	mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), (const unsigned char*)password.data(), password.size(), p, at, mac);
	at = StunAttribute(p, at, 0x0008, mac, 20);
	Put16(p + 2, (unsigned int)(at - 20 + 8));
	unsigned char crc[4];
	Put32(crc, Crc32(p, at) ^ 0x5354554E);
	return StunAttribute(p, at, 0x8028, crc, 4);
}

void SendCheck(Media* m) {
	unsigned char* transaction = m->transactions[m->nextTransaction];
	m->nextTransaction = (m->nextTransaction + 1) % 8;
	RandomBytes(transaction, 12);
	unsigned char p[256];
	size_t at = StunHeader(p, 0x0001, transaction);
	std::string username = m->remoteUfrag + ":" + m->ufrag;
	at = StunAttribute(p, at, 0x0006, username.data(), username.size());
	unsigned char priority[4];
	Put32(priority, 0x6EFFFFFF);    // peer reflexive, the server learns our NAT address from this check
	at = StunAttribute(p, at, 0x0024, priority, 4);
	at = StunAttribute(p, at, 0x802A, m->tieBreaker, 8);    // ICE-CONTROLLING
	at = StunAttribute(p, at, 0x0025, "", 0);               // USE-CANDIDATE
	at = StunFinish(p, at, m->remotePwd);
	SendTo(m, p, at, m->target);
	m->lastCheck = Ms();
	m->checksSent++;
}

void HandleStun(Media* m, const unsigned char* p, size_t length, const sockaddr_in& from) {
	if (length < 20 || Get32(p + 4) != STUN_MAGIC)
		return;
	unsigned int type = Get16(p);
	if (type == 0x0101 || type == 0x0111) {
		bool ours = false;
		for (int i = 0; i < 8; i++)
			if (memcmp(m->transactions[i], p + 8, 12) == 0)
				ours = true;
		if (!ours)
			return;
		size_t at = 20;
		unsigned int code = 0;
		IN_ADDR mapped;
		mapped.s_addr = 0;
		unsigned int mappedPort = 0;
		while (at + 4 <= length) {
			unsigned int attr = Get16(p + at), attrLength = Get16(p + at + 2);
			const unsigned char* value = p + at + 4;
			if (at + 4 + attrLength > length)
				break;
			if (attr == 0x0020 && attrLength >= 8 && value[1] == 1) {
				mappedPort = Get16(value + 2) ^ (STUN_MAGIC >> 16);
				uint32_t ip = Get32(value + 4) ^ STUN_MAGIC;
				mapped.S_un.S_un_b.s_b1 = (unsigned char)(ip >> 24);
				mapped.S_un.S_un_b.s_b2 = (unsigned char)(ip >> 16);
				mapped.S_un.S_un_b.s_b3 = (unsigned char)(ip >> 8);
				mapped.S_un.S_un_b.s_b4 = (unsigned char)ip;
			} else if (attr == 0x0009 && attrLength >= 4) {
				code = (value[2] & 7) * 100 + value[3];
			}
			at += 4 + ((attrLength + 3) & ~3);
		}
		if (type == 0x0111) {
			char text[64];
			_snprintf(text, sizeof(text), "the server rejected the ICE check (STUN error %u)", code);
			text[sizeof(text) - 1] = 0;
			Fail(m, text);
			return;
		}
		if (!m->iceConnected) {
			m->iceConnected = true;
			Log("ICE connected after %u checks, %u ms, the server sees us at %u.%u.%u.%u:%u", m->checksSent, Ms() - m->iceStart,
				mapped.S_un.S_un_b.s_b1, mapped.S_un.S_un_b.s_b2, mapped.S_un.S_un_b.s_b3, mapped.S_un.S_un_b.s_b4, mappedPort);
		}
	} else if (type == 0x0001) {
		// A check from the server, answer it so either side's checks work
		unsigned char reply[256];
		size_t at = StunHeader(reply, 0x0101, p + 8);
		unsigned char address[8];
		address[0] = 0;
		address[1] = 1;
		Put16(address + 2, ntohs(from.sin_port) ^ (STUN_MAGIC >> 16));
		const unsigned char* ip = (const unsigned char*)&from.sin_addr;
		Put32(address + 4, Get32(ip) ^ STUN_MAGIC);
		at = StunAttribute(reply, at, 0x0020, address, 8);
		at = StunFinish(reply, at, m->pwd);
		SendTo(m, reply, at, from);
	}
}

// ---- DTLS ----

void TimerSet(void* context, uint32_t intermediateMs, uint32_t finalMs) {
	Timer* t = (Timer*)context;
	t->start = Ms();
	t->intermediateMs = intermediateMs;
	t->finalMs = finalMs;
}

int TimerGet(void* context) {
	Timer* t = (Timer*)context;
	if (!t->finalMs)
		return -1;
	DWORD elapsed = Ms() - t->start;
	if (elapsed >= t->finalMs)
		return 2;
	if (elapsed >= t->intermediateMs)
		return 1;
	return 0;
}

int DtlsSend(void* context, const unsigned char* data, size_t length) {
	Media* m = (Media*)context;
	SendTo(m, data, length, m->target);
	return (int)length;
}

int DtlsReceive(void* context, unsigned char* buffer, size_t length) {
	Media* m = (Media*)context;
	if (m->dtlsQueue.empty())
		return MBEDTLS_ERR_SSL_WANT_READ;
	std::string& packet = m->dtlsQueue.front();
	size_t n = packet.size() < length ? packet.size() : length;
	memcpy(buffer, packet.data(), n);
	m->dtlsQueue.pop_front();
	return (int)n;
}

int ExportKeys(void* context, const unsigned char* master, const unsigned char*, size_t, size_t, size_t,
	const unsigned char clientRandom[32], const unsigned char serverRandom[32], mbedtls_tls_prf_types prfType) {
	Media* m = (Media*)context;
	memcpy(m->master, master, 48);
	memcpy(m->clientRandom, clientRandom, 32);
	memcpy(m->serverRandom, serverRandom, 32);
	m->prfType = prfType;
	m->keysExported = true;
	return 0;
}

// The SRTP key derivation function, AES-CM PRF with key derivation rate 0 (RFC 3711 4.3)
void SrtpDerive(const unsigned char masterKey[16], const unsigned char masterSalt[14], unsigned char label, unsigned char* out,
	size_t length) {
	unsigned char iv[16], stream[16];
	memset(iv, 0, sizeof(iv));
	memcpy(iv, masterSalt, 14);
	iv[7] ^= label;
	mbedtls_aes_context aes;
	mbedtls_aes_init(&aes);
	mbedtls_aes_setkey_enc(&aes, masterKey, 128);
	memset(out, 0, length);
	size_t offset = 0;
	mbedtls_aes_crypt_ctr(&aes, length, &offset, iv, stream, out, out);
	mbedtls_aes_free(&aes);
}

void SrtpSetup(SrtpKeys& k, const unsigned char masterKey[16], const unsigned char masterSalt[14], size_t tagLength) {
	unsigned char sessionKey[16], authKey[20];
	SrtpDerive(masterKey, masterSalt, 0, sessionKey, 16);
	SrtpDerive(masterKey, masterSalt, 1, authKey, 20);
	SrtpDerive(masterKey, masterSalt, 2, k.salt, 14);
	mbedtls_aes_init(&k.aes);
	mbedtls_aes_setkey_enc(&k.aes, sessionKey, 128);
	mbedtls_md_init(&k.hmac);
	mbedtls_md_setup(&k.hmac, mbedtls_md_info_from_type(MBEDTLS_MD_SHA1), 1);
	mbedtls_md_hmac_starts(&k.hmac, authKey, 20);
	k.tagLength = tagLength;
}

void OnHandshakeDone(Media* m) {
	const mbedtls_x509_crt* peer = mbedtls_ssl_get_peer_cert(&m->ssl);
	if (!peer) {
		Fail(m, "the server sent no DTLS certificate");
		return;
	}
	std::string seen = FingerprintOf(peer->raw.p, peer->raw.len);
	if (_stricmp(seen.c_str(), m->remoteFingerprint.c_str()) != 0) {
		Fail(m, "the server's DTLS certificate doesn't match the offer's fingerprint");
		return;
	}
	mbedtls_dtls_srtp_info srtp;
	mbedtls_ssl_get_dtls_srtp_negotiation_result(&m->ssl, &srtp);
	size_t tagLength;
	if (srtp.chosen_dtls_srtp_profile == MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_80)
		tagLength = 10;
	else if (srtp.chosen_dtls_srtp_profile == MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_32)
		tagLength = 4;
	else {
		Fail(m, "the server didn't agree to an SRTP profile");
		return;
	}
	if (!m->keysExported) {
		Fail(m, "mbedTLS didn't hand over the DTLS keys");
		return;
	}
	unsigned char random[64], keys[60];
	memcpy(random, m->clientRandom, 32);
	memcpy(random + 32, m->serverRandom, 32);
	int result = mbedtls_ssl_tls_prf(m->prfType, m->master, 48, "EXTRACTOR-dtls_srtp", random, 64, keys, 60);
	if (result) {
		Fail(m, "deriving the SRTP keys failed: " + TlsError(result));
		return;
	}
	// client key, server key, client salt, server salt. We're the DTLS client, the server's keys decrypt what it sends.
	SrtpSetup(m->in, keys + 16, keys + 46, tagLength);
	m->srtpReady = true;
	m->dtlsConnected = true;
	Log("DTLS connected in %u ms: %s, SRTP %s, certificate fingerprint verified", Ms() - m->dtlsStart,
		mbedtls_ssl_get_ciphersuite(&m->ssl), tagLength == 10 ? "AES128_CM_HMAC_SHA1_80" : "AES128_CM_HMAC_SHA1_32");
}

void DriveDtls(Media* m) {
	if (!m->dtlsStarted) {
		m->dtlsStarted = true;
		m->dtlsStart = Ms();
		Log("DTLS handshake starting");
	}
	if (!m->dtlsConnected) {
		int result = mbedtls_ssl_handshake(&m->ssl);
		if (result == 0)
			OnHandshakeDone(m);
		else if (result != MBEDTLS_ERR_SSL_WANT_READ && result != MBEDTLS_ERR_SSL_WANT_WRITE)
			Fail(m, "DTLS handshake failed: " + TlsError(result));
		else if (Ms() - m->dtlsStart > DTLS_TIMEOUT_MS)
			Fail(m, "the DTLS handshake timed out");
		return;
	}
	// After the handshake DTLS carries the SCTP data channel, read it so alerts are seen
	unsigned char buffer[1500];
	while (!m->dtlsQueue.empty()) {
		int result = mbedtls_ssl_read(&m->ssl, buffer, sizeof(buffer));
		if (result > 0)
			m->dataChannelBytes += result;
		else if (result == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || result == 0) {
			Fail(m, "the server closed DTLS");
			return;
		} else if (result != MBEDTLS_ERR_SSL_WANT_READ)
			break;
	}
}

// ---- SRTP and H.264 ----

void CountNal(Media* m, const unsigned char* nal, size_t length) {
	unsigned int type = nal[0] & 0x1F;
	if (type == 7) {
		m->stats.sps++;
		if (!m->spsLogged && length >= 4) {
			m->spsLogged = true;
			Log("First SPS: profile %u, constraints 0x%02X, level %u", nal[1], nal[2], nal[3]);
		}
	} else if (type == 8) {
		m->stats.pps++;
	} else if (type == 5) {
		m->stats.idr++;
	}
}

void AnalyzeVideo(Media* m, const unsigned char* payload, size_t length) {
	if (!length)
		return;
	unsigned int type = payload[0] & 0x1F;
	if (type >= 1 && type <= 23) {
		CountNal(m, payload, length);
	} else if (type == 24) {
		size_t at = 1;
		while (at + 2 < length) {
			size_t size = Get16(payload + at);
			if (at + 2 + size > length || !size)
				break;
			CountNal(m, payload + at + 2, size);
			at += 2 + size;
		}
	} else if (type == 28 && length >= 2 && (payload[1] & 0x80)) {
		unsigned char nal[4];
		nal[0] = (payload[0] & 0xE0) | (payload[1] & 0x1F);
		memcpy(nal + 1, payload + 2, length >= 5 ? 3 : 0);
		CountNal(m, nal, length >= 5 ? 4 : 1);
	}
}

void HandleRtp(Media* m, unsigned char* p, size_t length) {
	m->stats.packets++;
	m->stats.bytes += (unsigned int)length;
	if ((p[1] & 0x7F) >= 64 && (p[1] & 0x7F) <= 95) {
		m->stats.rtcp++;
		return;
	}
	if (!m->srtpReady || length < 12 + m->in.tagLength)
		return;
	size_t header = 12 + 4 * (p[0] & 0x0F);
	if (p[0] & 0x10) {
		if (header + 4 > length)
			return;
		header += 4 + 4 * Get16(p + header + 2);
	}
	size_t end = length - m->in.tagLength;
	if (header > end)
		return;
	unsigned int pt = p[1] & 0x7F;
	uint16_t seq = (uint16_t)Get16(p + 2);
	uint32_t ssrc = Get32(p + 8);

	SsrcState* state = nullptr;
	for (int i = 0; i < MAX_SSRCS && !state; i++)
		if (m->ssrcs[i].used && m->ssrcs[i].ssrc == ssrc)
			state = &m->ssrcs[i];
	for (int i = 0; i < MAX_SSRCS && !state; i++)
		if (!m->ssrcs[i].used) {
			state = &m->ssrcs[i];
			state->used = true;
			state->ssrc = ssrc;
			state->roc = 0;
			state->highestSeq = seq;
		}
	if (!state) {
		m->stats.unknownSsrc++;
		return;
	}
	// Guess the rollover counter from the highest sequence number so far (RFC 3711 appendix A)
	uint32_t roc = state->roc;
	if (state->highestSeq < 32768) {
		if (seq > state->highestSeq && seq - state->highestSeq > 32768)
			roc--;
	} else if (seq < state->highestSeq - 32768) {
		roc++;
	}

	unsigned char rocBytes[4], mac[20];
	Put32(rocBytes, roc);
	mbedtls_md_hmac_reset(&m->in.hmac);
	mbedtls_md_hmac_update(&m->in.hmac, p, end);
	mbedtls_md_hmac_update(&m->in.hmac, rocBytes, 4);
	mbedtls_md_hmac_finish(&m->in.hmac, mac);
	if (memcmp(mac, p + end, m->in.tagLength) != 0) {
		m->stats.authFailures++;
		return;
	}
	if (roc == state->roc + 1) {
		state->roc = roc;
		state->highestSeq = seq;
	} else if (roc == state->roc && seq > state->highestSeq) {
		state->highestSeq = seq;
	}

	unsigned char iv[16], stream[16];
	memcpy(iv, m->in.salt, 14);
	iv[14] = iv[15] = 0;
	for (int i = 0; i < 4; i++)
		iv[4 + i] ^= p[8 + i];
	iv[8] ^= (unsigned char)(roc >> 24);
	iv[9] ^= (unsigned char)(roc >> 16);
	iv[10] ^= (unsigned char)(roc >> 8);
	iv[11] ^= (unsigned char)roc;
	iv[12] ^= (unsigned char)(seq >> 8);
	iv[13] ^= (unsigned char)seq;
	size_t offset = 0;
	mbedtls_aes_crypt_ctr(&m->in.aes, end - header, &offset, iv, stream, p + header, p + header);

	if ((int)pt == m->videoPt) {
		m->stats.videoPackets++;
		if (p[1] & 0x80)
			m->stats.frames++;
		AnalyzeVideo(m, p + header, end - header);
		if (m->videoSink)
			m->videoSink(m->videoContext, p + header, end - header, seq, Get32(p + 4), (p[1] & 0x80) != 0);
	} else if ((int)pt == m->rtxPt) {
		m->stats.rtxPackets++;
	} else if ((int)pt == m->audioPt) {
		m->stats.audioPackets++;
	} else {
		m->stats.otherPackets++;
	}
}

void HandlePacket(Media* m, unsigned char* p, size_t length, const sockaddr_in& from) {
	if (!length)
		return;
	if (p[0] <= 3)
		HandleStun(m, p, length, from);
	else if (p[0] >= 20 && p[0] <= 63) {
		if (m->dtlsQueue.size() < 64)
			m->dtlsQueue.push_back(std::string((const char*)p, length));
	} else if (p[0] >= 128 && p[0] <= 191)
		HandleRtp(m, p, length);
}

bool CreateCertificate(Media* m, std::string& error) {
	void* rng = TlsRandomContext();
	mbedtls_pk_init(&m->key);
	mbedtls_x509_crt_init(&m->cert);
	int result = mbedtls_pk_setup(&m->key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
	if (!result)
		result = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(m->key), mbedtls_ctr_drbg_random, rng);
	if (result) {
		error = "generating the DTLS key failed: " + TlsError(result);
		return false;
	}
	mbedtls_x509write_cert writer;
	mbedtls_x509write_crt_init(&writer);
	mbedtls_x509write_crt_set_version(&writer, MBEDTLS_X509_CRT_VERSION_3);
	mbedtls_x509write_crt_set_md_alg(&writer, MBEDTLS_MD_SHA256);
	mbedtls_x509write_crt_set_subject_key(&writer, &m->key);
	mbedtls_x509write_crt_set_issuer_key(&writer, &m->key);
	mbedtls_mpi serial;
	mbedtls_mpi_init(&serial);
	unsigned char serialBytes[8];
	RandomBytes(serialBytes, sizeof(serialBytes));
	serialBytes[0] &= 0x7F;
	mbedtls_mpi_read_binary(&serial, serialBytes, sizeof(serialBytes));
	unsigned char der[1024];
	result = mbedtls_x509write_crt_set_subject_name(&writer, "CN=gfn360");
	if (!result) result = mbedtls_x509write_crt_set_issuer_name(&writer, "CN=gfn360");
	if (!result) result = mbedtls_x509write_crt_set_serial(&writer, &serial);
	if (!result) result = mbedtls_x509write_crt_set_validity(&writer, "20250101000000", "20450101000000");
	if (!result) result = mbedtls_x509write_crt_der(&writer, der, sizeof(der), mbedtls_ctr_drbg_random, rng);
	int length = result;
	if (length > 0)
		result = mbedtls_x509_crt_parse_der(&m->cert, der + sizeof(der) - length, length);
	mbedtls_mpi_free(&serial);
	mbedtls_x509write_crt_free(&writer);
	if (result < 0) {
		error = "creating the DTLS certificate failed: " + TlsError(result);
		return false;
	}
	m->fingerprint = FingerprintOf(der + sizeof(der) - length, length);
	return true;
}

}  // namespace

Media* MediaCreate(std::string& error) {
	Media* m = new Media;
	m->socket = INVALID_SOCKET;
	m->haveTarget = false;
	m->nextTransaction = 0;
	memset(m->transactions, 0, sizeof(m->transactions));
	m->lastCheck = m->iceStart = 0;
	m->checksSent = 0;
	m->iceConnected = false;
	m->keysExported = m->dtlsStarted = m->dtlsConnected = false;
	m->dtlsStart = 0;
	m->dataChannelBytes = 0;
	m->srtpReady = false;
	m->spsLogged = false;
	m->videoPt = m->rtxPt = m->audioPt = -1;
	m->videoSink = nullptr;
	m->videoContext = nullptr;
	memset(m->ssrcs, 0, sizeof(m->ssrcs));
	memset(&m->stats, 0, sizeof(m->stats));
	memset(&m->timer, 0, sizeof(m->timer));
	RandomBytes(m->tieBreaker, sizeof(m->tieBreaker));
	m->ufrag = RandomToken(8);
	m->pwd = RandomToken(24);
	mbedtls_ssl_init(&m->ssl);
	mbedtls_ssl_config_init(&m->conf);

	DWORD start = Ms();
	if (!CreateCertificate(m, error)) {
		MediaDestroy(m);
		return nullptr;
	}
	Log("DTLS certificate generated in %u ms", Ms() - start);

	mbedtls_ssl_config* conf = &m->conf;
	int result = mbedtls_ssl_config_defaults(conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_DATAGRAM, MBEDTLS_SSL_PRESET_DEFAULT);
	if (result) {
		error = "DTLS config failed: " + TlsError(result);
		MediaDestroy(m);
		return nullptr;
	}
	// The server's certificate is self-signed, it's checked against the offer's fingerprint after the handshake
	mbedtls_ssl_conf_authmode(conf, MBEDTLS_SSL_VERIFY_NONE);
	mbedtls_ssl_conf_rng(conf, mbedtls_ctr_drbg_random, TlsRandomContext());
	mbedtls_ssl_conf_own_cert(conf, &m->cert, &m->key);
	static const mbedtls_ssl_srtp_profile profiles[] = { MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_80,
		MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_32, MBEDTLS_TLS_SRTP_UNSET };
	mbedtls_ssl_conf_dtls_srtp_protection_profiles(conf, profiles);
	mbedtls_ssl_conf_export_keys_ext_cb(conf, ExportKeys, m);
	mbedtls_ssl_conf_handshake_timeout(conf, 500, 8000);
	result = mbedtls_ssl_setup(&m->ssl, conf);
	if (result) {
		error = "DTLS setup failed: " + TlsError(result);
		MediaDestroy(m);
		return nullptr;
	}
	mbedtls_ssl_set_bio(&m->ssl, m, DtlsSend, DtlsReceive, nullptr);
	mbedtls_ssl_set_timer_cb(&m->ssl, &m->timer, TimerSet, TimerGet);
	mbedtls_ssl_set_mtu(&m->ssl, 1200);

	m->socket = OpenSocket(SOCK_DGRAM, IPPROTO_UDP);
	if (m->socket == INVALID_SOCKET) {
		error = "the media socket couldn't be created";
		MediaDestroy(m);
		return nullptr;
	}
	unsigned short random;
	RandomBytes(&random, sizeof(random));
	sockaddr_in local;
	memset(&local, 0, sizeof(local));
	local.sin_family = AF_INET;
	for (int attempt = 0; attempt < 20; attempt++) {
		m->localPort = 50000 + (random + attempt * 7) % 10000;
		local.sin_port = htons((u_short)m->localPort);
		if (bind(m->socket, (sockaddr*)&local, sizeof(local)) == 0)
			break;
		m->localPort = 0;
	}
	if (!m->localPort) {
		error = "no free UDP port for media";
		MediaDestroy(m);
		return nullptr;
	}
	u_long nonBlocking = 1;
	ioctlsocket(m->socket, FIONBIO, &nonBlocking);
	return m;
}

const std::string& MediaUfrag(Media* m) { return m->ufrag; }
const std::string& MediaPwd(Media* m) { return m->pwd; }
const std::string& MediaFingerprint(Media* m) { return m->fingerprint; }
int MediaLocalPort(Media* m) { return m->localPort; }
bool MediaIceConnected(Media* m) { return m->iceConnected; }
bool MediaDtlsConnected(Media* m) { return m->dtlsConnected; }
const MediaStats& MediaGetStats(Media* m) { return m->stats; }
const std::string& MediaFailure(Media* m) { return m->failure; }

void MediaSetRemote(Media* m, const std::string& ufrag, const std::string& pwd, const std::string& fingerprint, int videoPt,
	int rtxPt, int audioPt) {
	m->remoteUfrag = ufrag;
	m->remotePwd = pwd;
	m->remoteFingerprint = fingerprint;
	m->videoPt = videoPt;
	m->rtxPt = rtxPt;
	m->audioPt = audioPt;
}

void MediaSetTarget(Media* m, IN_ADDR address, int port) {
	if (m->iceConnected)
		return;
	memset(&m->target, 0, sizeof(m->target));
	m->target.sin_family = AF_INET;
	m->target.sin_addr = address;
	m->target.sin_port = htons((u_short)port);
	if (!m->haveTarget)
		m->iceStart = Ms();
	m->haveTarget = true;
	m->lastCheck = 0;
}

bool MediaPoll(Media* m, unsigned int timeoutMs) {
	DWORD end = Ms() + timeoutMs;
	unsigned char buffer[2048];
	do {
		if (!m->failure.empty())
			return false;
		DWORD now = Ms();
		if (m->haveTarget) {
			if (!m->iceConnected) {
				if (now - m->lastCheck >= (m->checksSent < 50 ? 100u : 500u))
					SendCheck(m);
				if (now - m->iceStart > ICE_TIMEOUT_MS)
					Fail(m, "the server never answered the ICE checks");
			} else if (now - m->lastCheck >= 2500) {
				SendCheck(m);    // consent freshness, keeps the NAT mapping open too
			}
		}
		if (m->iceConnected && m->failure.empty())
			DriveDtls(m);

		DWORD left = end - Ms();
		if ((LONG)left < 0)
			left = 0;
		fd_set readable;
		FD_ZERO(&readable);
		FD_SET(m->socket, &readable);
		timeval wait = { 0, (long)((left < 10 ? left : 10) * 1000) };
		if (select(0, &readable, NULL, NULL, &wait) > 0) {
			while (true) {
				sockaddr_in from;
				int fromLength = sizeof(from);
				int received = recvfrom(m->socket, (char*)buffer, sizeof(buffer), 0, (sockaddr*)&from, &fromLength);
				if (received <= 0)
					break;
				HandlePacket(m, buffer, (size_t)received, from);
			}
		}
	} while ((LONG)(end - Ms()) > 0);
	return m->failure.empty();
}

void MediaSetVideoSink(Media* m, VideoSink sink, void* context) {
	m->videoSink = sink;
	m->videoContext = context;
}

void MediaDestroy(Media* m) {
	if (!m)
		return;
	if (m->dtlsConnected)
		mbedtls_ssl_close_notify(&m->ssl);
	if (m->srtpReady) {
		mbedtls_aes_free(&m->in.aes);
		mbedtls_md_free(&m->in.hmac);
	}
	mbedtls_ssl_free(&m->ssl);
	mbedtls_ssl_config_free(&m->conf);
	mbedtls_x509_crt_free(&m->cert);
	mbedtls_pk_free(&m->key);
	if (m->socket != INVALID_SOCKET)
		closesocket(m->socket);
	delete m;
}
