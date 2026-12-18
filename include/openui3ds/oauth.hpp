#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace openui3ds {

struct OAuthTokens {
    std::string accessToken;
    std::string refreshToken;
    std::string issuedClientId;
    uint64_t expiresAtEpoch = 0; // Unix timestamp in seconds
};

struct QrMatrix {
    int size = 0;
    std::vector<uint8_t> modules; // size * size, 1 = dark, 0 = light

    bool at(int x, int y) const {
        if (x < 0 || y < 0 || x >= size || y >= size) return false;
        return modules[static_cast<size_t>(y * size + x)] != 0;
    }
};

// RFC 7636 PKCE helpers: SHA-256 and Base64URL
std::string sha256Base64Url(const std::string& input);
std::string generateRandomUrlSafe(size_t len);
std::string generateUuidV4();
std::string urlEncode(const std::string& s);

// Byte-mode QR encoder: ECC level L, versions 1 to 15 (up to ~520 bytes). False if text is too long.
bool generateQrCode(const std::string& text, QrMatrix& out);

enum class OAuthState : uint8_t {
    Idle,
    WaitingForCallback,
    Completed,
    Failed
};

// "Sign in with ChatGPT": OAuth 2.0 with PKCE (S256). Listens for the redirect on port 1455
// (non-blocking, one request), shows the login URL as a QR code, and exchanges the code at
// auth.openai.com over libcurl + mbedTLS. Tokens can be refreshed.
class ChatGPTOAuth {
public:
    ChatGPTOAuth() = default;
    ~ChatGPTOAuth();

    static constexpr const char* kAuthEndpoint  = "https://auth.openai.com/api/accounts/authorize";
    static constexpr const char* kTokenEndpoint = "https://auth.openai.com/api/accounts/oauth/token";
    static constexpr int         kCallbackPort  = 1455;

    // Opens the callback socket and builds the login URL and its QR code
    bool startLogin(const std::string& clientId, const std::string& agentHostId);

    // Call once per frame. Exchanges the code as soon as the redirect arrives.
    void poll();

    // Fallback: finish with a pasted authorization code or full redirect URL
    bool submitManualCode(const std::string& codeOrUrl);

    void cancel();

    // Trades refreshToken for new tokens at auth.openai.com. Blocks until the request finishes.
    static bool refreshTokens(const std::string& clientId, const std::string& refreshToken,
                              OAuthTokens& outTokens, std::string& outError);

    OAuthState state() const { return state_; }
    const std::string& redirectUri() const { return redirectUri_; }
    const QrMatrix& qrCode() const { return qr_; }
    const std::string& resolvedClientId() const { return clientId_; }
    const OAuthTokens& tokens() const { return tokens_; }
    const std::string& lastError() const { return lastError_; }

private:
    OAuthState state_ = OAuthState::Idle;
    int listenFd_ = -1;
    std::string clientId_;
    std::string codeVerifier_;
    std::string stateNonce_;
    std::string redirectUri_;
    std::string authUrl_;
    QrMatrix qr_;
    OAuthTokens tokens_;
    std::string lastError_;

    void closeListener();
    bool exchangeCode(const std::string& code);
    static bool postTokenRequest(const std::string& formBody, OAuthTokens& outTokens, std::string& outError);
};

} // namespace openui3ds
