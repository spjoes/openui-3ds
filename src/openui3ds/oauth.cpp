#include "openui3ds/oauth.hpp"

#include "openui/value.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <curl/curl.h>
#include <fstream>
#include <random>

#ifdef __3DS__
#include <3ds.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace openui3ds {

// ---------------------------------------------------------------------------
// Self-contained SHA-256 (RFC 6234) + Base64URL (RFC 4648) for PKCE S256
// ---------------------------------------------------------------------------
namespace {

static const uint32_t kSha256K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

inline uint32_t rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); }

std::array<uint8_t, 32> computeSha256(const uint8_t* data, size_t len) {
    uint32_t h[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
    };
    std::vector<uint8_t> msg(data, data + len);
    msg.push_back(0x80);
    while ((msg.size() % 64) != 56) msg.push_back(0x00);
    uint64_t bitLen = static_cast<uint64_t>(len) * 8ULL;
    for (int i = 7; i >= 0; --i) msg.push_back(static_cast<uint8_t>((bitLen >> (i * 8)) & 0xFF));

    for (size_t off = 0; off < msg.size(); off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(msg[off + i * 4]) << 24) |
                   (static_cast<uint32_t>(msg[off + i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(msg[off + i * 4 + 2]) << 8) |
                   (static_cast<uint32_t>(msg[off + i * 4 + 3]));
        }
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t t1 = hh + S1 + ch + kSha256K[i] + w[i];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    std::array<uint8_t, 32> out{};
    for (int i = 0; i < 8; ++i) {
        out[i * 4 + 0] = static_cast<uint8_t>((h[i] >> 24) & 0xFF);
        out[i * 4 + 1] = static_cast<uint8_t>((h[i] >> 16) & 0xFF);
        out[i * 4 + 2] = static_cast<uint8_t>((h[i] >> 8) & 0xFF);
        out[i * 4 + 3] = static_cast<uint8_t>(h[i] & 0xFF);
    }
    return out;
}

std::string base64UrlEncode(const uint8_t* data, size_t len) {
    static const char* kTab = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(kTab[(v >> 18) & 0x3F]);
        out.push_back(kTab[(v >> 12) & 0x3F]);
        if (i + 1 < len) out.push_back(kTab[(v >> 6) & 0x3F]);
        if (i + 2 < len) out.push_back(kTab[v & 0x3F]);
    }
    return out;
}

} // namespace

std::string sha256Base64Url(const std::string& input) {
    auto digest = computeSha256(reinterpret_cast<const uint8_t*>(input.data()), input.size());
    return base64UrlEncode(digest.data(), digest.size());
}

std::string generateRandomUrlSafe(size_t len) {
    static const char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::mt19937_64 rng(static_cast<uint64_t>(std::time(nullptr)) ^
                        reinterpret_cast<uintptr_t>(&len) ^ 0x9E3779B97F4A7C15ULL);
#ifdef __3DS__
    rng.seed(osGetTime() ^ svcGetSystemTick());
#else
    std::random_device rd;
    rng.seed((static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd()));
#endif
    std::string out;
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        out.push_back(kChars[rng() % (sizeof(kChars) - 1)]);
    }
    return out;
}

std::string generateUuidV4() {
    std::string hex = "0123456789abcdef";
    std::string rnd = generateRandomUrlSafe(32);
    char buf[40];
    uint8_t b[16];
    for (int i = 0; i < 16; ++i) {
        b[i] = static_cast<uint8_t>((static_cast<uint8_t>(rnd[i]) * 31) ^ static_cast<uint8_t>(rnd[i + 16]));
    }
    b[6] = (b[6] & 0x0F) | 0x40;
    b[8] = (b[8] & 0x3F) | 0x80;
    std::snprintf(buf, sizeof(buf),
                  "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                  b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
                  b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return std::string("urn:uuid:") + buf;
}

std::string urlEncode(const std::string& s) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Compact Spec-Compliant Byte-Mode QR Code Generator (ECC Level L, V1..V15)
// ---------------------------------------------------------------------------
namespace {

struct QrVersionSpec {
    int version;
    int totalCodewords;
    int eccPerBlock;
    int numBlocks;
    int g1Blocks; // blocks with shorter data length
    int g2Blocks; // blocks with +1 data length
};

// ISO/IEC 18004 ECC Level L tables for Versions 1..15 (up to 520 bytes)
static const QrVersionSpec kQrSpecs[] = {
    { 1,  26,  7, 1, 1, 0},
    { 2,  44, 10, 1, 1, 0},
    { 3,  70, 15, 1, 1, 0},
    { 4, 100, 20, 1, 1, 0},
    { 5, 134, 26, 1, 1, 0},
    { 6, 172, 18, 2, 2, 0},
    { 7, 196, 20, 2, 2, 0},
    { 8, 242, 24, 2, 2, 0},
    { 9, 292, 30, 2, 2, 0},
    {10, 346, 18, 4, 2, 2},
    {11, 404, 20, 4, 4, 0},
    {12, 466, 24, 4, 2, 2},
    {13, 532, 26, 4, 4, 0},
    {14, 581, 30, 4, 3, 1},
    {15, 655, 22, 6, 5, 1},
    {16, 733, 24, 6, 5, 1},
    {17, 815, 28, 6, 1, 5},
    {18, 901, 30, 6, 5, 1},
    {19, 991, 28, 7, 3, 4},
    {20, 1085, 28, 8, 3, 5},
};

static const std::vector<int> kAlignCenters[21] = {
    {}, {}, {6,18}, {6,22}, {6,26}, {6,30}, {6,34},
    {6,22,38}, {6,24,42}, {6,26,46}, {6,28,50},
    {6,30,54}, {6,32,58}, {6,34,62}, {6,26,46,66}, {6,26,48,70},
    {6,26,50,74}, {6,30,54,78}, {6,30,56,82}, {6,30,58,86}, {6,34,62,90}
};

uint8_t gfMul(uint8_t a, uint8_t b) {
    uint8_t p = 0;
    for (int i = 0; i < 8; ++i) {
        if (b & 1) p ^= a;
        bool hi = (a & 0x80) != 0;
        a <<= 1;
        if (hi) a ^= 0x1D;
        b >>= 1;
    }
    return p;
}

std::vector<uint8_t> rsComputeEcc(const std::vector<uint8_t>& data, int eccLen) {
    std::vector<uint8_t> gen(eccLen, 0);
    gen[eccLen - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < eccLen; ++i) {
        for (int j = 0; j < eccLen; ++j) {
            gen[j] = gfMul(gen[j], root);
            if (j + 1 < eccLen) gen[j] ^= gen[j + 1];
        }
        root = gfMul(root, 0x02);
    }
    std::vector<uint8_t> rem(eccLen, 0);
    for (uint8_t b : data) {
        uint8_t factor = b ^ rem[0];
        rem.erase(rem.begin());
        rem.push_back(0);
        for (int j = 0; j < eccLen; ++j) rem[j] ^= gfMul(gen[j], factor);
    }
    return rem;
}

} // namespace

bool generateQrCode(const std::string& text, QrMatrix& out) {
    // Pick smallest version that fits byte-mode payload at ECC Level L
    const QrVersionSpec* spec = nullptr;
    for (const auto& s : kQrSpecs) {
        int dataCap = s.totalCodewords - s.eccPerBlock * s.numBlocks;
        int hdrBits = 4 + (s.version < 10 ? 8 : 16);
        int needBytes = (hdrBits + static_cast<int>(text.size()) * 8 + 7) / 8;
        if (needBytes <= dataCap) {
            spec = &s;
            break;
        }
    }
    if (!spec) return false;

    int ver = spec->version;
    int size = ver * 4 + 17;
    int dataCap = spec->totalCodewords - spec->eccPerBlock * spec->numBlocks;

    // Encode Byte-mode bit stream
    std::vector<uint8_t> bits;
    auto pushBits = [&](uint32_t val, int count) {
        for (int i = count - 1; i >= 0; --i) bits.push_back((val >> i) & 1);
    };
    pushBits(0b0100, 4); // Byte mode
    pushBits(static_cast<uint32_t>(text.size()), ver < 10 ? 8 : 16);
    for (unsigned char c : text) pushBits(c, 8);
    // Terminator (up to 4 zeros)
    int remBits = dataCap * 8 - static_cast<int>(bits.size());
    for (int i = 0; i < std::min(4, remBits); ++i) bits.push_back(0);
    while (bits.size() % 8 != 0) bits.push_back(0);

    std::vector<uint8_t> dataBytes;
    dataBytes.reserve(dataCap);
    for (size_t i = 0; i < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int j = 0; j < 8; ++j) b = static_cast<uint8_t>((b << 1) | bits[i + j]);
        dataBytes.push_back(b);
    }
    uint8_t padBytes[2] = {0xEC, 0x11};
    int padIdx = 0;
    while (static_cast<int>(dataBytes.size()) < dataCap) {
        dataBytes.push_back(padBytes[padIdx++ & 1]);
    }

    // Split into RS blocks and interleave
    int shortLen = dataCap / spec->numBlocks;
    std::vector<std::vector<uint8_t>> blocks, eccs;
    size_t cursor = 0;
    for (int b = 0; b < spec->numBlocks; ++b) {
        int blen = shortLen + (b >= spec->g1Blocks ? 1 : 0);
        std::vector<uint8_t> blk(dataBytes.begin() + cursor, dataBytes.begin() + cursor + blen);
        cursor += blen;
        eccs.push_back(rsComputeEcc(blk, spec->eccPerBlock));
        blocks.push_back(std::move(blk));
    }

    std::vector<uint8_t> finalBytes;
    finalBytes.reserve(spec->totalCodewords);
    int maxBlkLen = shortLen + (spec->g2Blocks > 0 ? 1 : 0);
    for (int i = 0; i < maxBlkLen; ++i) {
        for (int b = 0; b < spec->numBlocks; ++b) {
            if (i < static_cast<int>(blocks[b].size())) finalBytes.push_back(blocks[b][i]);
        }
    }
    for (int i = 0; i < spec->eccPerBlock; ++i) {
        for (int b = 0; b < spec->numBlocks; ++b) {
            finalBytes.push_back(eccs[b][i]);
        }
    }

    // Build matrix + function-module mask
    std::vector<uint8_t> mod(size * size, 0);
    std::vector<uint8_t> isFn(size * size, 0);
    auto setFn = [&](int x, int y, bool dark) {
        if (x < 0 || y < 0 || x >= size || y >= size) return;
        mod[y * size + x] = dark ? 1 : 0;
        isFn[y * size + x] = 1;
    };

    // Timing patterns
    for (int i = 0; i < size; ++i) {
        setFn(6, i, (i % 2) == 0);
        setFn(i, 6, (i % 2) == 0);
    }

    // Finder patterns + separators
    auto drawFinder = [&](int cx, int cy) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                int dist = std::max(std::abs(dx), std::abs(dy));
                bool dark = (dist != 2 && dist != 4);
                setFn(cx + dx, cy + dy, dark);
            }
        }
    };
    drawFinder(3, 3);
    drawFinder(size - 4, 3);
    drawFinder(3, size - 4);

    // Alignment patterns
    const auto& centers = kAlignCenters[ver];
    for (int cy : centers) {
        for (int cx : centers) {
            if ((cx == 6 && cy == 6) || (cx == 6 && cy == size - 7) || (cx == size - 7 && cy == 6)) continue;
            for (int dy = -2; dy <= 2; ++dy) {
                for (int dx = -2; dx <= 2; ++dx) {
                    int dist = std::max(std::abs(dx), std::abs(dy));
                    setFn(cx + dx, cy + dy, dist != 1);
                }
            }
        }
    }

    // Reserve format & version info areas
    for (int i = 0; i <= 8; ++i) {
        setFn(8, i, false);
        setFn(i, 8, false);
    }
    for (int i = 0; i < 8; ++i) {
        setFn(size - 1 - i, 8, false);
        setFn(8, size - 1 - i, false);
    }
    setFn(8, size - 8, true); // Dark module
    if (ver >= 7) {
        // Compute 18-bit version info (BCH(18,6))
        uint32_t rem = ver;
        for (int i = 0; i < 12; ++i) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
        uint32_t vbits = (static_cast<uint32_t>(ver) << 12) | rem;
        for (int i = 0; i < 18; ++i) {
            bool bit = ((vbits >> i) & 1) != 0;
            int a = size - 11 + (i % 3);
            int b = i / 3;
            setFn(a, b, bit);
            setFn(b, a, bit);
        }
    }

    // Place data bits in zig-zag order with Mask 0 ((x + y) % 2 == 0)
    size_t bitIdx = 0;
    size_t totalBits = finalBytes.size() * 8;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < size; ++vert) {
            int y = (((right + 1) & 2) == 0) ? (size - 1 - vert) : vert;
            for (int j = 0; j < 2; ++j) {
                int x = right - j;
                if (isFn[y * size + x]) continue;
                bool bit = false;
                if (bitIdx < totalBits) {
                    bit = ((finalBytes[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1) != 0;
                    bitIdx++;
                }
                if (((x + y) % 2) == 0) bit = !bit; // Mask 0
                mod[y * size + x] = bit ? 1 : 0;
            }
        }
    }

    // Write Format Info for ECC Level L (01) + Mask 0 (000) -> 0b01000 = 8 -> masked 15-bit: 0x77C4
    uint32_t fmtBits = 0x77C4;
    for (int i = 0; i <= 5; ++i) mod[i * size + 8] = (fmtBits >> i) & 1;
    mod[7 * size + 8] = (fmtBits >> 6) & 1;
    mod[8 * size + 8] = (fmtBits >> 7) & 1;
    mod[8 * size + 7] = (fmtBits >> 8) & 1;
    for (int i = 9; i < 15; ++i) mod[8 * size + (14 - i)] = (fmtBits >> i) & 1;
    for (int i = 0; i < 8; ++i) mod[8 * size + (size - 1 - i)] = (fmtBits >> i) & 1;
    for (int i = 8; i < 15; ++i) mod[(size - 15 + i) * size + 8] = (fmtBits >> i) & 1;

    out.size = size;
    out.modules = std::move(mod);
    return true;
}

// ---------------------------------------------------------------------------
// ChatGPTOAuth (PKCE + Local One-Shot Callback + libcurl Token Exchange)
// ---------------------------------------------------------------------------
ChatGPTOAuth::~ChatGPTOAuth() {
    cancel();
}

void ChatGPTOAuth::closeListener() {
    if (listenFd_ >= 0) {
        close(listenFd_);
        listenFd_ = -1;
    }
}

void ChatGPTOAuth::cancel() {
    closeListener();
    state_ = OAuthState::Idle;
    lastError_.clear();
}

static std::string detectLocalIpString() {
#ifdef __3DS__
    u32 ip = static_cast<u32>(gethostid());
    if (ip != 0) {
        struct in_addr addr{};
        addr.s_addr = ip;
        const char* s = inet_ntoa(addr);
        if (s && *s) return std::string(s);
    }
    return "localhost";
#else
    return "localhost";
#endif
}

bool ChatGPTOAuth::startLogin(const std::string& clientId, const std::string& agentHostId) {
    cancel();
    clientId_ = clientId.empty() ? "dynamic_agent_client" : clientId;
    codeVerifier_ = generateRandomUrlSafe(64);
    stateNonce_ = generateRandomUrlSafe(24);
    std::string oidcNonce = generateRandomUrlSafe(24);

    std::string hostIp = detectLocalIpString();
    redirectUri_ = "http://" + hostIp + ":" + std::to_string(kCallbackPort) + "/callback";

    // Bind non-blocking local callback listener on port 1455
    listenFd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (listenFd_ >= 0) {
        int opt = 1;
        setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(kCallbackPort);
        if (bind(listenFd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 &&
            listen(listenFd_, 2) == 0) {
            int flags = fcntl(listenFd_, F_GETFL, 0);
            if (flags >= 0) fcntl(listenFd_, F_SETFL, flags | O_NONBLOCK);
        } else {
            closeListener(); // Still allow manual code paste fallback
        }
    }

    std::string challenge = sha256Base64Url(codeVerifier_);
    std::string scope = "openid profile email offline_access resource.invoke chatgpt.tokens.use.direct";
    authUrl_ = std::string(kAuthEndpoint) +
               "?response_type=code" +
               "&client_id=" + urlEncode(clientId_) +
               "&redirect_uri=" + urlEncode(redirectUri_) +
               "&scope=" + urlEncode(scope) +
               "&resource=" + urlEncode("https://api.openai.com/v1") +
               "&code_challenge=" + urlEncode(challenge) +
               "&code_challenge_method=S256" +
               "&state=" + urlEncode(stateNonce_) +
               "&nonce=" + urlEncode(oidcNonce);
    if (clientId_ == "dynamic_agent_client") {
        authUrl_ += "&agent_name_hint=" + urlEncode("OpenUI 3DS");
    }
    if (!agentHostId.empty()) {
        authUrl_ += "&ext_agent_host_id=" + urlEncode(agentHostId);
    }

    generateQrCode(authUrl_, qr_);
    state_ = OAuthState::WaitingForCallback;

#if defined(__APPLE__) && !defined(__3DS__)
    // On macOS desktop simulator, open the Sign in with ChatGPT URL automatically!
    std::string cmd = "open \"" + authUrl_ + "\" >/dev/null 2>&1 &";
    (void)std::system(cmd.c_str());
#endif

    return true;
}

static std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            char hex[3] = {s[i + 1], s[i + 2], 0};
            out.push_back(static_cast<char>(std::strtol(hex, nullptr, 16)));
            i += 2;
        } else if (s[i] == '+') {
            out.push_back(' ');
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

static std::string extractQueryParam(const std::string& str, const std::string& key) {
    std::string needle = key + "=";
    size_t pos = str.find(needle);
    while (pos != std::string::npos) {
        if (pos == 0 || str[pos - 1] == '?' || str[pos - 1] == '&') break;
        pos = str.find(needle, pos + 1);
    }
    if (pos == std::string::npos) return "";
    pos += needle.size();
    size_t end = str.find_first_of("& \r\n", pos);
    std::string raw = (end == std::string::npos) ? str.substr(pos) : str.substr(pos, end - pos);
    return urlDecode(raw);
}

void ChatGPTOAuth::poll() {
    if (state_ != OAuthState::WaitingForCallback || listenFd_ < 0) return;

    sockaddr_in cli{};
    socklen_t cliLen = sizeof(cli);
    int cfd = accept(listenFd_, reinterpret_cast<sockaddr*>(&cli), &cliLen);
    if (cfd < 0) return;

    char reqBuf[2048];
    std::memset(reqBuf, 0, sizeof(reqBuf));
    ssize_t n = recv(cfd, reqBuf, sizeof(reqBuf) - 1, 0);
    std::string req = (n > 0) ? std::string(reqBuf, static_cast<size_t>(n)) : "";

    std::string code = extractQueryParam(req, "code");
    std::string returnedClientId = extractQueryParam(req, "client_id");
    if (returnedClientId.empty()) returnedClientId = extractQueryParam(req, "registered_client_id");
    std::string err  = extractQueryParam(req, "error");
#ifndef __3DS__
    // Log first line of callback request for easy debugging on desktop
    size_t nl = req.find('\n');
    std::fprintf(stderr, "[OAuth Callback] %s\n", req.substr(0, nl == std::string::npos ? 120 : nl).c_str());
#endif
    if (!returnedClientId.empty()) {
        clientId_ = returnedClientId;
    }
    std::string respHtml;

    if (!code.empty()) {
        respHtml = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nConnection: close\r\n\r\n"
                   "<html><body style='font-family:sans-serif;background:#0e121c;color:#f1f5f9;padding:32px'>"
                   "<h2>Signed in to OpenUI 3DS!</h2><p>You can close this tab and return to your Nintendo 3DS.</p>"
                   "</body></html>";
    } else {
        respHtml = "HTTP/1.1 400 Bad Request\r\nContent-Type: text/html\r\nConnection: close\r\n\r\n"
                   "<html><body><h2>Sign-in cancelled or failed</h2></body></html>";
    }
    (void)send(cfd, respHtml.data(), respHtml.size(), 0);
    close(cfd);
    closeListener();

    if (!code.empty()) {
        exchangeCode(code);
    } else {
        lastError_ = err.empty() ? "No authorization code received" : ("OAuth error: " + err);
        state_ = OAuthState::Failed;
    }
}

bool ChatGPTOAuth::submitManualCode(const std::string& codeOrUrl) {
    if (codeOrUrl.empty()) return false;
    std::string code = extractQueryParam(codeOrUrl, "code");
    if (code.empty()) code = codeOrUrl;
    closeListener();
    return exchangeCode(code);
}

bool ChatGPTOAuth::exchangeCode(const std::string& code) {
    std::string form = "grant_type=authorization_code"
                       "&client_id=" + urlEncode(clientId_) +
                       "&code=" + urlEncode(code) +
                       "&redirect_uri=" + urlEncode(redirectUri_) +
                       "&code_verifier=" + urlEncode(codeVerifier_) +
                       "&resource=" + urlEncode("https://api.openai.com/v1");
    if (postTokenRequest(form, tokens_, lastError_)) {
        state_ = OAuthState::Completed;
        return true;
    }
    state_ = OAuthState::Failed;
    return false;
}

bool ChatGPTOAuth::refreshTokens(const std::string& clientId, const std::string& refreshToken,
                                 OAuthTokens& outTokens, std::string& outError) {
    if (refreshToken.empty()) {
        outError = "No refresh token available";
        return false;
    }
    std::string form = "grant_type=refresh_token"
                       "&client_id=" + urlEncode(clientId.empty() ? "dynamic_agent_client" : clientId) +
                       "&refresh_token=" + urlEncode(refreshToken) +
                       "&resource=" + urlEncode("https://api.openai.com/v1");
    return postTokenRequest(form, outTokens, outError);
}

static size_t tokenWriteCb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* buf = static_cast<std::string*>(userdata);
    buf->append(ptr, size * nmemb);
    return size * nmemb;
}

bool ChatGPTOAuth::postTokenRequest(const std::string& formBody, OAuthTokens& outTokens, std::string& outError) {
    CURL* curl = curl_easy_init();
    if (!curl) {
        outError = "libcurl init failed";
        return false;
    }
    std::string resp;
    curl_slist* hdrs = curl_slist_append(nullptr, "Content-Type: application/x-www-form-urlencoded");
    curl_easy_setopt(curl, CURLOPT_URL, kTokenEndpoint);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, formBody.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &tokenWriteCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
#ifdef __3DS__
    std::ifstream caCheck("sdmc:/3ds/openui3ds/cacert.pem");
    if (caCheck.good()) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, "sdmc:/3ds/openui3ds/cacert.pem");
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    } else {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    }
#endif

    CURLcode res = curl_easy_perform(curl);
    long httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        outError = curl_easy_strerror(res);
        return false;
    }

    openui::Value doc;
    if (!openui::parseJson(resp, doc) || !doc.isObject()) {
        outError = "Invalid OAuth token response (HTTP " + std::to_string(httpCode) + ")";
        return false;
    }
    if (const auto* err = doc.getField("error_description"); err && err->isString()) {
        outError = err->strVal;
        return false;
    }
    if (const auto* err = doc.getField("error"); err && err->isString()) {
        outError = "OAuth error: " + err->strVal;
        return false;
    }
    const auto* at = doc.getField("access_token");
    if (!at || !at->isString() || at->strVal.empty()) {
        outError = "Missing access_token in OAuth response";
        return false;
    }
    outTokens.accessToken = at->strVal;
    if (const auto* rt = doc.getField("refresh_token"); rt && rt->isString() && !rt->strVal.empty()) {
        outTokens.refreshToken = rt->strVal;
    }
    uint64_t expIn = 3600;
    if (const auto* ei = doc.getField("expires_in"); ei && ei->isNumber()) {
        expIn = static_cast<uint64_t>(std::max(60.0, ei->numVal));
    }
    outTokens.expiresAtEpoch = static_cast<uint64_t>(std::time(nullptr)) + expIn;
    if (const auto* cid = doc.getField("client_id"); cid && cid->isString() && !cid->strVal.empty()) {
        outTokens.issuedClientId = cid->strVal;
    }
    return true;
}

} // namespace openui3ds
