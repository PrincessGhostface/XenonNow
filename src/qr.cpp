#include "qr.h"
#include <stdlib.h>

// After the QR code standard (ISO/IEC 18004) and Project Nayuki's reference encoder: data bits, Reed-Solomon error
// correction in blocks, the fixed patterns, the codewords in their zigzag, and the mask with the lowest penalty.

namespace {

// Versions 1-40 at level L: error correction codewords per block, and blocks (ISO/IEC 18004 table 9)
const int MAX_VERSION = 40;
const int EC_PER_BLOCK[MAX_VERSION + 1] = { 0, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30,
	28, 28, 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30 };
const int BLOCKS[MAX_VERSION + 1] = { 0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12, 12,
	12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25 };

// All codewords: the modules left for data and error correction, over 8
int TotalCodewords(int version) {
	int modules = (16 * version + 128) * version + 64;
	if (version >= 2) {
		int align = version / 7 + 2;
		modules -= (25 * align - 10) * align - 55;
		if (version >= 7)
			modules -= 36;
	}
	return modules / 8;
}

// The alignment patterns' centers on each axis: 6, then evenly spaced up to size - 7
std::vector<int> AlignmentPositions(int version) {
	std::vector<int> positions;
	if (version < 2)
		return positions;
	int count = version / 7 + 2;
	int step = version == 32 ? 26 : (version * 4 + count * 2 + 1) / (count * 2 - 2) * 2;
	positions.resize(count);
	positions[0] = 6;
	for (int i = count - 1, at = version * 4 + 10; i >= 1; i--, at -= step)
		positions[i] = at;
	return positions;
}

struct Grid {
	int size;
	std::vector<bool> dark, fixed;
	bool Get(int x, int y) const { return dark[y * size + x]; }
	void Set(int x, int y, bool d) {
		dark[y * size + x] = d;
		fixed[y * size + x] = true;
	}
};

int Multiply(int x, int y) {
	// GF(2^8) with the polynomial x^8 + x^4 + x^3 + x^2 + 1
	int z = 0;
	for (int i = 7; i >= 0; i--) {
		z = (z << 1) ^ ((z >> 7) * 0x11D);
		z ^= ((y >> i) & 1) * x;
	}
	return z;
}

std::vector<int> Divisor(int degree) {
	std::vector<int> result(degree, 0);
	result[degree - 1] = 1;
	int root = 1;
	for (int i = 0; i < degree; i++) {
		for (int j = 0; j < degree; j++) {
			result[j] = Multiply(result[j], root);
			if (j + 1 < degree)
				result[j] ^= result[j + 1];
		}
		root = Multiply(root, 0x02);
	}
	return result;
}

std::vector<int> Remainder(const std::vector<int>& data, const std::vector<int>& divisor) {
	std::vector<int> result(divisor.size(), 0);
	for (size_t i = 0; i < data.size(); i++) {
		int factor = data[i] ^ result[0];
		result.erase(result.begin());
		result.push_back(0);
		for (size_t j = 0; j < result.size(); j++)
			result[j] ^= Multiply(divisor[j], factor);
	}
	return result;
}

void Finder(Grid& g, int cx, int cy) {
	for (int dy = -4; dy <= 4; dy++)
		for (int dx = -4; dx <= 4; dx++) {
			int x = cx + dx, y = cy + dy;
			if (x < 0 || y < 0 || x >= g.size || y >= g.size)
				continue;
			int d = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
			g.Set(x, y, d != 2 && d != 4);
		}
}

void Alignment(Grid& g, int cx, int cy) {
	for (int dy = -2; dy <= 2; dy++)
		for (int dx = -2; dx <= 2; dx++) {
			int d = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
			g.Set(cx + dx, cy + dy, d != 1);
		}
}

// From version 7 on: the version number with its BCH bits, in two 6x3 blocks by the finders
void VersionBits(Grid& g, int version) {
	if (version < 7)
		return;
	int rem = version;
	for (int i = 0; i < 12; i++)
		rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
	int bits = (version << 12) | rem;
	for (int i = 0; i < 18; i++) {
		bool bit = ((bits >> i) & 1) != 0;
		int a = g.size - 11 + i % 3, b = i / 3;
		g.Set(a, b, bit);
		g.Set(b, a, bit);
	}
}

void FormatBits(Grid& g, int mask) {
	int data = (1 << 3) | mask;    // level L is 01
	int rem = data;
	for (int i = 0; i < 10; i++)
		rem = (rem << 1) ^ ((rem >> 9) * 0x537);
	int bits = ((data << 10) | rem) ^ 0x5412;
	for (int i = 0; i <= 5; i++)
		g.Set(8, i, (bits >> i) & 1);
	g.Set(8, 7, (bits >> 6) & 1);
	g.Set(8, 8, (bits >> 7) & 1);
	g.Set(7, 8, (bits >> 8) & 1);
	for (int i = 9; i < 15; i++)
		g.Set(14 - i, 8, (bits >> i) & 1);
	for (int i = 0; i < 8; i++)
		g.Set(g.size - 1 - i, 8, (bits >> i) & 1);
	for (int i = 8; i < 15; i++)
		g.Set(8, g.size - 15 + i, (bits >> i) & 1);
	g.Set(8, g.size - 8, true);
}

bool Masked(int mask, int x, int y) {
	switch (mask) {
	case 0: return (x + y) % 2 == 0;
	case 1: return y % 2 == 0;
	case 2: return x % 3 == 0;
	case 3: return (x + y) % 3 == 0;
	case 4: return (x / 3 + y / 2) % 2 == 0;
	case 5: return x * y % 2 + x * y % 3 == 0;
	case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
	default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
	}
}

// Runs of five or more, 2x2 blocks of one color and an uneven balance make a code harder to read
int Penalty(const Grid& g) {
	int penalty = 0, n = g.size;
	for (int pass = 0; pass < 2; pass++)
		for (int a = 0; a < n; a++) {
			int run = 1;
			for (int b = 1; b < n; b++) {
				bool same = pass ? g.Get(a, b) == g.Get(a, b - 1) : g.Get(b, a) == g.Get(b - 1, a);
				if (same) {
					run++;
					if (run == 5)
						penalty += 3;
					else if (run > 5)
						penalty++;
				} else {
					run = 1;
				}
			}
		}
	for (int y = 0; y + 1 < n; y++)
		for (int x = 0; x + 1 < n; x++) {
			bool c = g.Get(x, y);
			if (c == g.Get(x + 1, y) && c == g.Get(x, y + 1) && c == g.Get(x + 1, y + 1))
				penalty += 3;
		}
	int darkCount = 0;
	for (int i = 0; i < n * n; i++)
		darkCount += g.dark[i] ? 1 : 0;
	int k = (abs(darkCount * 20 - n * n * 10) + n * n - 1) / (n * n) - 1;
	return penalty + (k > 0 ? k : 0) * 10;
}

}  // namespace

bool QrEncode(const std::string& text, std::vector<bool>& dark, int& size) {
	int version = 0;
	for (int v = 1; v <= MAX_VERSION && !version; v++) {
		int dataCodewords = TotalCodewords(v) - EC_PER_BLOCK[v] * BLOCKS[v];
		// The length takes 8 bits up to version 9, 16 after
		if (4 + (v < 10 ? 8 : 16) + 8 * (int)text.size() <= dataCodewords * 8)
			version = v;
	}
	if (!version)
		return false;
	int total = TotalCodewords(version);
	int dataCodewords = total - EC_PER_BLOCK[version] * BLOCKS[version];

	// The data: byte mode, the length, the bytes, a terminator, then padding
	std::vector<bool> bits;
	int lengthBits = version < 10 ? 8 : 16;
	for (int i = 3; i >= 0; i--)
		bits.push_back(((0x4 >> i) & 1) != 0);
	for (int i = lengthBits - 1; i >= 0; i--)
		bits.push_back((((int)text.size() >> i) & 1) != 0);
	for (size_t c = 0; c < text.size(); c++)
		for (int i = 7; i >= 0; i--)
			bits.push_back((((unsigned char)text[c] >> i) & 1) != 0);
	for (int i = 0; i < 4 && (int)bits.size() < dataCodewords * 8; i++)
		bits.push_back(false);
	while (bits.size() % 8)
		bits.push_back(false);
	std::vector<int> data;
	for (size_t i = 0; i < bits.size(); i += 8) {
		int byte = 0;
		for (int j = 0; j < 8; j++)
			byte = (byte << 1) | (bits[i + j] ? 1 : 0);
		data.push_back(byte);
	}
	for (int pad = 0xEC; (int)data.size() < dataCodewords; pad ^= 0xEC ^ 0x11)
		data.push_back(pad);

	// Blocks with their error correction, interleaved
	int blocks = BLOCKS[version], ecLength = EC_PER_BLOCK[version];
	int shortBlocks = blocks - total % blocks;
	int shortLength = total / blocks;
	std::vector<int> divisor = Divisor(ecLength);
	std::vector<std::vector<int> > parts;
	for (int i = 0, at = 0; i < blocks; i++) {
		int length = shortLength - ecLength + (i < shortBlocks ? 0 : 1);
		std::vector<int> block(data.begin() + at, data.begin() + at + length);
		at += length;
		std::vector<int> ec = Remainder(block, divisor);
		if (i < shortBlocks)
			block.push_back(0);    // a placeholder, skipped below
		block.insert(block.end(), ec.begin(), ec.end());
		parts.push_back(block);
	}
	std::vector<int> codewords;
	for (size_t i = 0; i < parts[0].size(); i++)
		for (int j = 0; j < blocks; j++)
			if (i != (size_t)(shortLength - ecLength) || j >= shortBlocks)
				codewords.push_back(parts[j][i]);

	// The fixed patterns
	Grid g;
	g.size = version * 4 + 17;
	g.dark.assign(g.size * g.size, false);
	g.fixed.assign(g.size * g.size, false);
	for (int i = 0; i < g.size; i++) {
		g.Set(6, i, i % 2 == 0);
		g.Set(i, 6, i % 2 == 0);
	}
	Finder(g, 3, 3);
	Finder(g, g.size - 4, 3);
	Finder(g, 3, g.size - 4);
	// Alignment patterns everywhere on the grid of positions except over the three finders
	std::vector<int> align = AlignmentPositions(version);
	for (size_t i = 0; i < align.size(); i++)
		for (size_t j = 0; j < align.size(); j++)
			if (!((i == 0 && j == 0) || (i == 0 && j == align.size() - 1) || (i == align.size() - 1 && j == 0)))
				Alignment(g, align[i], align[j]);
	FormatBits(g, 0);    // reserves the format areas; redrawn with the chosen mask
	VersionBits(g, version);

	// The codewords, two columns at a time from the bottom right, up and down in turn
	size_t bit = 0;
	for (int right = g.size - 1; right >= 1; right -= 2) {
		if (right == 6)
			right = 5;
		for (int vertical = 0; vertical < g.size; vertical++)
			for (int j = 0; j < 2; j++) {
				int x = right - j;
				bool upward = ((right + 1) & 2) == 0;
				int y = upward ? g.size - 1 - vertical : vertical;
				if (!g.fixed[y * g.size + x] && bit < codewords.size() * 8) {
					g.dark[y * g.size + x] = ((codewords[bit >> 3] >> (7 - (bit & 7))) & 1) != 0;
					bit++;
				}
			}
	}

	// The mask that reads best
	int best = 0, bestPenalty = -1;
	for (int mask = 0; mask < 8; mask++) {
		Grid trial = g;
		for (int y = 0; y < g.size; y++)
			for (int x = 0; x < g.size; x++)
				if (!g.fixed[y * g.size + x] && Masked(mask, x, y))
					trial.dark[y * g.size + x] = !trial.dark[y * g.size + x];
		FormatBits(trial, mask);
		int penalty = Penalty(trial);
		if (bestPenalty < 0 || penalty < bestPenalty) {
			best = mask;
			bestPenalty = penalty;
		}
	}
	for (int y = 0; y < g.size; y++)
		for (int x = 0; x < g.size; x++)
			if (!g.fixed[y * g.size + x] && Masked(best, x, y))
				g.dark[y * g.size + x] = !g.dark[y * g.size + x];
	FormatBits(g, best);
	dark = g.dark;
	size = g.size;
	return true;
}
