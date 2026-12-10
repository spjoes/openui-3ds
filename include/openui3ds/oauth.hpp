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

// Self-contained RFC 7636 PKCE + SHA-256 + Base64URL helpers
std::string sha256Base64Url(const std::string& input);
std::string generateRandomUrlSafe(size_t len);
std::string generateUuidV4();
std::string urlEncode(const std::string& s);

// Pure-C++ Byte-mode QR Code generator (ECC Level L, Versions 1..15, up to ~520 bytes)
bool generateQrCode(const std::string& text, QrMatrix& out);

enum class OAuthState : uint8_t {
    Idle,
    WaitingForCallback,
    Completed,
    Failed
};

// On-device OpenAI "Sign in with ChatGPT" OAuth 2.0 + PKCE (S256) client.
// Runs a non-blocking one-shot HTTP callback listener on port 1455 (3DS Wi-Fi or localhost),
// generates a scannable QR code for the 3DS Top Screen, exchanges the authorization code
// directly at https://auth.openai.com/api/accounts/oauth/token via libcurl + mbedTLS,
// and supports automatic refresh_token renewal.
class ChatGPTOAuth {
public:
    ChatGPTOAuth() = default;
    ~ChatGPTOAuth();

    static constexpr const char* kAuthEndpoint  = "https://auth.openai.com/api/accounts/authorize";
    static constexpr const char* kTokenEndpoint = "https://auth.openai.com/api/accounts/oauth/token";
    static constexpr int         kCallbackPort  = 1455;

    // Start OAuth 2.0 + PKCE login session, open local callback socket, and build QR code.
    bool startLogin(const std::string& clientId, const std::string& agentHostId);

    // Poll non-blocking callback listener once per frame. Exchanges code automatically when received.
    void poll();

    // Manual fallback: complete login by pasting the authorization code (or full redirect URL)
    bool submitManualCode(const std::string& codeOrUrl);

    void cancel();

    // Refresh an expired access_token using refresh_token via https://auth.openai.com/api/accounts/oauth/token
    static bool refreshTokens(const std::string& clientId, const std::string& refreshToken,
                              OAuthTokens& outTokens, std::string& outError);

    OAuthState state() const { return state_; }
    const std::string& authUrl() const { return authUrl_; }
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
