#include "openui3ds/llm_host.hpp"

#include "openui/lexer.hpp"
#include "openui/value.hpp"
#include "openui3ds/voice.hpp"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <curl/curl.h>
#include <fstream>
#include <sstream>

#ifdef __3DS__
#include <sys/stat.h>
#endif

namespace openui3ds {

LLMHost::LLMHost() {
#ifdef __3DS__
    configPath_ = "sdmc:/3ds/openui3ds/config.json";
#else
    configPath_ = "openui3ds_config.json";
#endif
    endpoint_ = "https://api.openai.com/v1/chat/completions";
    model_    = "gpt-4o-mini";
    clientId_ = "dynamic_agent_client";
    sttEndpoint_ = Transcriber::kDefaultEndpoint;
    sttModel_ = Transcriber::kDefaultModel;
#ifdef __3DS__
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/openui3ds", 0777);
#endif
    loadConfig();
    if (agentHostId_.empty()) {
        agentHostId_ = generateUuidV4();
    }
#ifndef __3DS__
    if (apiKey_.empty()) {
        if (const char* envKey = std::getenv("OPENAI_API_KEY")) {
            apiKey_ = envKey;
        }
    }
#endif
}

bool LLMHost::loadConfig() {
    std::ifstream ifs(configPath_);
    if (!ifs.is_open()) return false;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    openui::Value doc;
    if (!openui::parseJson(ss.str(), doc) || !doc.isObject()) return false;
    if (const auto* ep = doc.getField("endpoint"); ep && ep->isString() && !ep->strVal.empty()) {
        endpoint_ = ep->strVal;
    }
    if (const auto* m = doc.getField("model"); m && m->isString() && !m->strVal.empty()) {
        model_ = m->strVal;
    }
    if (const auto* key = doc.getField("apiKey"); key && key->isString()) {
        apiKey_ = key->strVal;
    }
    if (const auto* cid = doc.getField("clientId"); cid && cid->isString() && !cid->strVal.empty()) {
        clientId_ = cid->strVal;
    }
    if (const auto* hid = doc.getField("agentHostId"); hid && hid->isString() && !hid->strVal.empty()) {
        agentHostId_ = hid->strVal;
    }
    if (const auto* at = doc.getField("accessToken"); at && at->isString()) {
        oauthTokens_.accessToken = at->strVal;
    }
    if (const auto* rt = doc.getField("refreshToken"); rt && rt->isString()) {
        oauthTokens_.refreshToken = rt->strVal;
    }
    if (const auto* exp = doc.getField("tokenExpiresAt"); exp && exp->isNumber()) {
        oauthTokens_.expiresAtEpoch = static_cast<uint64_t>(exp->numVal);
    }
    if (const auto* k = doc.getField("sttApiKey"); k && k->isString()) sttApiKey_ = k->strVal;
    if (const auto* e = doc.getField("sttEndpoint"); e && e->isString() && !e->strVal.empty()) sttEndpoint_ = e->strVal;
    if (const auto* m = doc.getField("sttModel"); m && m->isString() && !m->strVal.empty()) sttModel_ = m->strVal;
    if (const auto* sc = doc.getField("setupComplete"); sc && sc->isBool()) setupComplete_ = sc->boolVal;
    return true;
}

bool LLMHost::saveConfig() const {
    std::ofstream ofs(configPath_);
    if (!ofs.is_open()) return false;
    ofs << "{\n"
        << "  \"endpoint\": " << openui::escapeJsonString(endpoint_) << ",\n"
        << "  \"model\": " << openui::escapeJsonString(model_) << ",\n"
        << "  \"apiKey\": " << openui::escapeJsonString(apiKey_) << ",\n"
        << "  \"clientId\": " << openui::escapeJsonString(clientId_) << ",\n"
        << "  \"agentHostId\": " << openui::escapeJsonString(agentHostId_) << ",\n"
        << "  \"accessToken\": " << openui::escapeJsonString(oauthTokens_.accessToken) << ",\n"
        << "  \"refreshToken\": " << openui::escapeJsonString(oauthTokens_.refreshToken) << ",\n"
        << "  \"tokenExpiresAt\": " << oauthTokens_.expiresAtEpoch << ",\n"
        << "  \"sttEndpoint\": " << openui::escapeJsonString(sttEndpoint_) << ",\n"
        << "  \"sttModel\": " << openui::escapeJsonString(sttModel_) << ",\n"
        << "  \"sttApiKey\": " << openui::escapeJsonString(sttApiKey_) << ",\n"
        << "  \"setupComplete\": " << (setupComplete_ ? "true" : "false") << "\n"
        << "}\n";
    return true;
}

void LLMHost::setEndpoint(const std::string& url) {
    if (url.empty()) return;
    endpoint_ = url;
    saveConfig();
}

void LLMHost::setModel(const std::string& model) {
    if (model.empty()) return;
    model_ = model;
    saveConfig();
}

static size_t modelsWriteCb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* buf = static_cast<std::string*>(userdata);
    buf->append(ptr, size * nmemb);
    return size * nmemb;
}

bool LLMHost::fetchAvailableModels() {
    std::string bearer = resolveBearerToken();
    if (bearer.empty()) {
        lastError_ = "Sign in or set API key first";
        return false;
    }

    // Derive /v1/models URL from endpoint_
    std::string modelsUrl = "https://api.openai.com/v1/models";
    size_t v1Pos = endpoint_.find("/v1/");
    if (v1Pos != std::string::npos) {
        modelsUrl = endpoint_.substr(0, v1Pos) + "/v1/models";
    }

    CURL* curl = curl_easy_init();
    if (!curl) return false;

    std::string resp;
    curl_slist* hdrs = nullptr;
    std::string auth = "Authorization: Bearer " + bearer;
    hdrs = curl_slist_append(hdrs, auth.c_str());
    hdrs = curl_slist_append(hdrs, "Accept: application/json");

    curl_easy_setopt(curl, CURLOPT_URL, modelsUrl.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &modelsWriteCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "OpenUI-3DS/1.0");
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

    if (res != CURLE_OK || httpCode >= 400) {
        lastError_ = (res != CURLE_OK) ? curl_easy_strerror(res)
                                       : ("Models HTTP " + std::to_string(httpCode));
        return false;
    }

    openui::Value doc;
    if (!openui::parseJson(resp, doc) || !doc.isObject()) {
        lastError_ = "Invalid /v1/models JSON";
        return false;
    }

    std::vector<ModelInfo> parsed;

    // Format 1: Sign in with ChatGPT Plan Usage (`models: [{slug, display_name, visibility}]`)
    if (const auto* models = doc.getField("models"); models && models->isArray() && models->arrVal) {
        for (const auto& m : *models->arrVal) {
            const auto* slug = m.getField("slug");
            if (!slug || !slug->isString() || slug->strVal.empty()) continue;
            const auto* vis = m.getField("visibility");
            if (vis && vis->isString() && vis->strVal != "list") continue;
            std::string disp = slug->strVal;
            if (const auto* dn = m.getField("display_name"); dn && dn->isString() && !dn->strVal.empty()) {
                disp = dn->strVal;
            }
            parsed.push_back({slug->strVal, disp});
        }
        // If visibility filter was empty, include all slugs
        if (parsed.empty()) {
            for (const auto& m : *models->arrVal) {
                const auto* slug = m.getField("slug");
                if (slug && slug->isString() && !slug->strVal.empty()) {
                    parsed.push_back({slug->strVal, slug->strVal});
                }
            }
        }
    }

    // Format 2: Standard OpenAI API (`data: [{id}]`)
    if (parsed.empty()) {
        if (const auto* data = doc.getField("data"); data && data->isArray() && data->arrVal) {
            for (const auto& m : *data->arrVal) {
                const auto* id = m.getField("id");
                if (!id || !id->isString() || id->strVal.empty()) continue;
                const std::string& s = id->strVal;
                if (s.rfind("gpt-", 0) == 0 || s.rfind("o1", 0) == 0 ||
                    s.rfind("o3", 0) == 0 || s.rfind("o4", 0) == 0 ||
                    s.find("codex") != std::string::npos) {
                    parsed.push_back({s, s});
                }
            }
        }
    }

    if (parsed.empty()) {
        lastError_ = "No models returned by account";
        return false;
    }

    availableModels_ = std::move(parsed);

    // Auto-select first supported model if current model_ is not in the returned list
    bool curSupported = false;
    for (const auto& m : availableModels_) {
        if (m.id == model_) { curSupported = true; break; }
    }
    if (!curSupported) {
        model_ = availableModels_[0].id;
        saveConfig();
    }
    lastError_.clear();
    return true;
}

void LLMHost::selectNextModel() {
    if (availableModels_.empty()) return;
    size_t nextIdx = 0;
    for (size_t i = 0; i < availableModels_.size(); ++i) {
        if (availableModels_[i].id == model_) {
            nextIdx = (i + 1) % availableModels_.size();
            break;
        }
    }
    setModel(availableModels_[nextIdx].id);
}

void LLMHost::setApiKey(const std::string& key) {
    apiKey_ = key;
    saveConfig();
}

void LLMHost::setClientId(const std::string& id) {
    if (id.empty()) return;
    clientId_ = id;
    saveConfig();
}

bool LLMHost::startChatGPTLogin() {
    lastError_.clear();
    return oauth_.startLogin(clientId_, agentHostId_);
}

bool LLMHost::submitManualOAuthCode(const std::string& codeOrUrl) {
    if (oauth_.submitManualCode(codeOrUrl)) {
        oauthTokens_ = oauth_.tokens();
        saveConfig();
        return true;
    }
    lastError_ = oauth_.lastError();
    return false;
}

void LLMHost::cancelLogin() {
    oauth_.cancel();
}

void LLMHost::signOut() {
    oauth_.cancel();
    oauthTokens_ = OAuthTokens{};
    saveConfig();
}

std::string LLMHost::resolveBearerToken() {
    // Prefer ChatGPT OAuth access token (auto-refreshing if within 60s of expiry)
    if (!oauthTokens_.accessToken.empty()) {
        uint64_t now = static_cast<uint64_t>(std::time(nullptr));
        if (oauthTokens_.expiresAtEpoch > 0 && now + 60 >= oauthTokens_.expiresAtEpoch &&
            !oauthTokens_.refreshToken.empty()) {
            OAuthTokens refreshed = oauthTokens_;
            std::string refErr;
            if (ChatGPTOAuth::refreshTokens(clientId_, oauthTokens_.refreshToken, refreshed, refErr)) {
                oauthTokens_ = std::move(refreshed);
                saveConfig();
            }
        }
        return oauthTokens_.accessToken;
    }
    return apiKey_;
}

void LLMHost::clearHistory() {
    cancel();
    history_.clear();
}

void LLMHost::cancel() {
    http_.cancel();
    awaitingResponse_ = false;
}

bool LLMHost::sendUserPrompt(const std::string& prompt, openui::Session& session) {
    if (prompt.empty()) return false;
    history_.push_back({"user", prompt});
    return dispatchTurn(session);
}

bool LLMHost::sendActionFollowUp(const openui::HostEvent& ev, openui::Session& session) {
    if (ev.type != "continue_conversation") return false;

    // Format follow-up turn per OpenUI 1.0 spec (overview.md 1.3 & language.md 6.3):
    // includes humanFriendlyMessage, optional context, and formState snapshot.
    std::ostringstream msg;
    msg << ev.humanFriendlyMessage;
    if (const auto* ctx = ev.params.getField("context"); ctx && !ctx->isNull()) {
        msg << "\nContext: " << ctx->toJson();
    }
    if (!ev.formName.empty()) {
        msg << "\nForm (" << ev.formName << ") state: " << ev.formState.toJson();
    } else if (ev.formState.isObject() && ev.formState.objVal && !ev.formState.objVal->empty()) {
        msg << "\nState: " << ev.formState.toJson();
    }

    history_.push_back({"user", msg.str()});
    return dispatchTurn(session);
}

std::string LLMHost::buildRequestJson(const openui::LibrarySpec& lib) const {
    std::string sysPrompt = lib.generateSystemPrompt();
    if (!extraSystem_.empty()) {
        sysPrompt += "\n" + extraSystem_;
    }

    bool useResponsesApi = isSignedInWithChatGPT() ||
                           (endpoint_.find("/v1/responses") != std::string::npos);

    std::ostringstream os;
    if (useResponsesApi) {
        // OpenAI Responses API (/v1/responses) required for Sign in with ChatGPT plan usage:
        // store=false, stream=true, instructions=..., input=[{role, content:[{type, text}]}]
        os << "{\"model\":" << openui::escapeJsonString(model_)
           << ",\"instructions\":" << openui::escapeJsonString(sysPrompt)
           << ",\"store\":false,\"stream\":true";
        if (webSearchEnabled_) {
            os << ",\"tools\":[{\"type\":\"web_search\"}]";
        }
        os << ",\"input\":[";
        for (size_t i = 0; i < history_.size(); ++i) {
            if (i > 0) os << ",";
            std::string partType = (history_[i].role == "assistant") ? "output_text" : "input_text";
            os << "{\"role\":" << openui::escapeJsonString(history_[i].role)
               << ",\"content\":[{\"type\":" << openui::escapeJsonString(partType)
               << ",\"text\":" << openui::escapeJsonString(history_[i].content) << "}]}";
        }
        os << "]}";
    } else {
        os << "{\"model\":" << openui::escapeJsonString(model_)
           << ",\"stream\":true,\"messages\":["
           << "{\"role\":\"system\",\"content\":" << openui::escapeJsonString(sysPrompt) << "}";
        for (size_t i = 0; i < history_.size(); ++i) {
            os << ",{\"role\":" << openui::escapeJsonString(history_[i].role)
               << ",\"content\":" << openui::escapeJsonString(history_[i].content) << "}";
        }
        os << "]}";
    }
    return os.str();
}

bool LLMHost::dispatchTurn(openui::Session& session) {
    lastError_.clear();
    session.reset();
    std::string body = buildRequestJson(session.library());
    std::string bearer = resolveBearerToken();
    std::string targetUrl = endpoint_;
    if (isSignedInWithChatGPT() && targetUrl == "https://api.openai.com/v1/chat/completions") {
        targetUrl = "https://api.openai.com/v1/responses";
    }
    if (!http_.startPost(targetUrl, body, bearer)) {
        lastError_ = http_.lastError();
        if (!history_.empty() && history_.back().role == "user") {
            history_.pop_back();
        }
        return false;
    }
    awaitingResponse_ = true;
    return true;
}

void LLMHost::poll(openui::Session& session) {
    // Poll active Sign in with ChatGPT OAuth callback listener
    if (oauth_.state() == OAuthState::WaitingForCallback) {
        oauth_.poll();
        if (oauth_.state() == OAuthState::Completed) {
            oauthTokens_ = oauth_.tokens();
            if (!oauthTokens_.issuedClientId.empty()) {
                clientId_ = oauthTokens_.issuedClientId;
            } else if (!oauth_.resolvedClientId().empty()) {
                clientId_ = oauth_.resolvedClientId();
            }
            saveConfig();
            fetchAvailableModels();
        } else if (oauth_.state() == OAuthState::Failed) {
            lastError_ = oauth_.lastError();
        }
    }

    if (!awaitingResponse_) return;
    http_.poll(session);
    if (!http_.isActive()) {
        awaitingResponse_ = false;
        std::string clean = openui::prepareSourceText(session.rawSource());
        if (!clean.empty()) {
            history_.push_back({"assistant", clean});
        }
#ifndef __3DS__
        std::fprintf(stderr, "\n[OpenUI AI Stream Finished] %zu bytes, %zu errors\n%s\n",
                     session.rawSource().size(), session.lastEval().errors.size(),
                     session.rawSource().c_str());
        for (const auto& e : session.lastEval().errors) {
            std::fprintf(stderr, "  [Err %s] %s: %s\n", e.code.c_str(), e.statementId.c_str(), e.message.c_str());
        }
#endif
        if (!http_.lastError().empty()) {
            lastError_ = http_.lastError();
        }
    }
}

} // namespace openui3ds
