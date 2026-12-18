#pragma once

#include "openui/runtime.hpp"
#include "openui3ds/oauth.hpp"
#include "openui3ds/stream_client.hpp"

#include <string>
#include <vector>

namespace openui3ds {

struct ChatMessage {
    std::string role;    // "user" or "assistant"
    std::string content; // OpenUI Lang or user text (]]>openui: markers stripped per spec)
};

struct ModelInfo {
    std::string id;          // e.g. slug or model id
    std::string displayName; // friendly name
};

// Multi-turn host (spec/overview.md section 1.3, language.md section 6.3). Keeps the conversation
// history, saves the endpoint config to the SD card (or local disk), sends prompts and
// @ToAssistant follow-ups with their context and formState, and streams responses into a Session.
class LLMHost {
public:
    LLMHost();

    bool loadConfig();
    bool saveConfig() const;

    void setEndpoint(const std::string& url);
    const std::string& endpoint() const { return endpoint_; }

    void setModel(const std::string& model);
    const std::string& model() const { return model_; }

    // Lists the models the signed-in account or API key can use (/v1/models)
    bool fetchAvailableModels();
    const std::vector<ModelInfo>& availableModels() const { return availableModels_; }
    void selectNextModel();

    void setApiKey(const std::string& key);
    const std::string& apiKey() const { return apiKey_; }

    // Sign in with ChatGPT (OAuth 2.0 + PKCE + auto-refresh)
    void setClientId(const std::string& id);
    const std::string& clientId() const { return clientId_; }
    bool startChatGPTLogin();
    bool submitManualOAuthCode(const std::string& codeOrUrl);
    void cancelLogin();
    void signOut();
    bool isSignedInWithChatGPT() const { return !oauthTokens_.accessToken.empty(); }
    const ChatGPTOAuth& oauth() const { return oauth_; }

    // Speech-to-text (OpenAI-compatible /audio/transcriptions; default Groq free tier)
    void setSttApiKey(const std::string& key) { sttApiKey_ = key; saveConfig(); }
    const std::string& sttApiKey() const { return sttApiKey_; }
    const std::string& sttEndpoint() const { return sttEndpoint_; }
    const std::string& sttModel() const { return sttModel_; }

    // First-run setup wizard state
    bool setupComplete() const { return setupComplete_; }
    void setSetupComplete(bool done) { setupComplete_ = done; saveConfig(); }

    void setWebSearchEnabled(bool enabled) { webSearchEnabled_ = enabled; }
    bool webSearchEnabled() const { return webSearchEnabled_; }

    void setExtraSystemInstructions(const std::string& extra) { extraSystem_ = extra; }

    void clearHistory();
    const std::vector<ChatMessage>& history() const { return history_; }
    bool isLiveConversation() const { return !history_.empty(); }
    bool isStreaming() const { return http_.isActive(); }
    const std::string& activityStatus() const { return http_.statusText(); }
    const std::string& lastError() const { return lastError_; }

    // Starts a turn and streams the response into session
    bool sendUserPrompt(const std::string& prompt, openui::Session& session);

    // Sends a follow-up turn for a continue_conversation event (@ToAssistant, Form submit)
    bool sendActionFollowUp(const openui::HostEvent& ev, openui::Session& session);

    // Call once per frame. Adds the assistant turn to the history when the stream ends.
    void poll(openui::Session& session);
    void cancel();

private:
    std::string configPath_;
    std::string endpoint_;
    std::string model_;
    std::string apiKey_;
    std::string clientId_;
    std::string agentHostId_;
    OAuthTokens oauthTokens_;
    ChatGPTOAuth oauth_;
    std::string sttApiKey_;
    std::string sttEndpoint_;
    std::string sttModel_;
    bool setupComplete_ = false;
    std::string extraSystem_;
    std::vector<ModelInfo> availableModels_;
    std::vector<ChatMessage> history_;
    HttpStreamClient http_;
    bool awaitingResponse_ = false;
    bool webSearchEnabled_ = true;
    std::string lastError_;

    std::string resolveBearerToken();
    bool dispatchTurn(openui::Session& session);
    std::string buildRequestJson(const openui::LibrarySpec& lib) const;
};

} // namespace openui3ds
