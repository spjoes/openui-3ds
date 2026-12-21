#include "openui3ds/image_cache.hpp"

#include "openui3ds/stream_client.hpp"
#include "openui3ds/version.hpp"

#include <algorithm>
#include <cctype>
#include <curl/curl.h>
#include <fstream>
#include <sstream>

// stb_image is third-party code; keep its warnings out of our -Wall -Wextra build.
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_GIF
#define STBI_ONLY_BMP
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_MAX_DIMENSIONS 8192
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wtype-limits"
#pragma GCC diagnostic ignored "-Wshadow"
#endif
#include "third_party/stb/stb_image.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace openui3ds {

namespace {

// Largest decoded image we accept before downscaling (about 24 MB of RGBA).
constexpr long long MAX_SOURCE_PIXELS = 6LL * 1000LL * 1000LL;

bool startsWith(const std::string& s, const char* prefix) {
    return s.rfind(prefix, 0) == 0;
}

bool isNetworkSource(const std::string& src) {
    return startsWith(src, "http://") || startsWith(src, "https://");
}

std::string resolveFilePath(const std::string& src) {
    std::string path = startsWith(src, "file://") ? src.substr(7) : src;
#ifdef __3DS__
    if (!startsWith(path, "sdmc:/") && !startsWith(path, "romfs:/") && !startsWith(path, "/")) {
        path = "sdmc:/3ds/openui3ds/" + path;
    }
#endif
    return path;
}

// An offline copy of an image URL lives in the offline/ folder next to the app's other files:
// sdmc:/3ds/openui3ds/offline/ on a 3DS. Its name is the URL without the scheme, with each
// character other than a letter, a digit, '.' or '-' replaced by '_'. The browser demo puts the
// demo photos there, since the emulator has no network.
std::string offlinePath(const std::string& url) {
    size_t at = url.find("://");
    std::string name = at == std::string::npos ? url : url.substr(at + 3);
    if (name.empty() || name.size() > 200) return "";
    for (char& c : name) {
        unsigned char u = static_cast<unsigned char>(c);
        if (!std::isalnum(u) && c != '.' && c != '-') c = '_';
    }
    return resolveFilePath("offline/" + name);
}

bool readWholeFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

// Box-filter downscale so the longest side is at most maxSide. Returns the new size.
void downscale(std::vector<uint8_t>& rgba, int& w, int& h, int maxSide) {
    if (w <= maxSide && h <= maxSide) return;
    float f = static_cast<float>(maxSide) / static_cast<float>(std::max(w, h));
    int nw = std::max(1, static_cast<int>(static_cast<float>(w) * f));
    int nh = std::max(1, static_cast<int>(static_cast<float>(h) * f));
    std::vector<uint8_t> out(static_cast<size_t>(nw) * static_cast<size_t>(nh) * 4u);
    for (int y = 0; y < nh; ++y) {
        int sy0 = y * h / nh;
        int sy1 = std::max(sy0 + 1, (y + 1) * h / nh);
        for (int x = 0; x < nw; ++x) {
            int sx0 = x * w / nw;
            int sx1 = std::max(sx0 + 1, (x + 1) * w / nw);
            uint32_t acc[4] = {0, 0, 0, 0};
            uint32_t n = 0;
            for (int sy = sy0; sy < sy1; ++sy) {
                const uint8_t* row = &rgba[(static_cast<size_t>(sy) * static_cast<size_t>(w) + static_cast<size_t>(sx0)) * 4u];
                for (int sx = sx0; sx < sx1; ++sx, row += 4) {
                    acc[0] += row[0]; acc[1] += row[1]; acc[2] += row[2]; acc[3] += row[3];
                    ++n;
                }
            }
            uint8_t* d = &out[(static_cast<size_t>(y) * static_cast<size_t>(nw) + static_cast<size_t>(x)) * 4u];
            for (int k = 0; k < 4; ++k) d[k] = static_cast<uint8_t>(acc[k] / n);
        }
    }
    rgba.swap(out);
    w = nw;
    h = nh;
}

} // namespace

bool decodeBase64(const std::string& in, std::string& out) {
    out.clear();
    out.reserve(in.size() * 3 / 4);
    uint32_t buf = 0;
    int bits = 0;
    for (char ch : in) {
        int v;
        if (ch >= 'A' && ch <= 'Z') v = ch - 'A';
        else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
        else if (ch >= '0' && ch <= '9') v = ch - '0' + 52;
        else if (ch == '+' || ch == '-') v = 62;
        else if (ch == '/' || ch == '_') v = 63;
        else if (ch == '=') break;
        else if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') continue;
        else return false;
        buf = (buf << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((buf >> bits) & 0xFF));
        }
    }
    return !out.empty();
}

bool decodeDataUri(const std::string& uri, std::string& out) {
    if (!startsWith(uri, "data:")) return false;
    size_t comma = uri.find(',');
    if (comma == std::string::npos) return false;
    std::string meta = uri.substr(5, comma - 5);
    if (meta.find(";base64") == std::string::npos) return false; // images are always base64
    return decodeBase64(uri.substr(comma + 1), out);
}

ImageCache::~ImageCache() {
    for (auto& kv : entries_) {
        if (kv.second.easy) {
            if (multi_) curl_multi_remove_handle(multi_, kv.second.easy);
            curl_easy_cleanup(kv.second.easy);
            kv.second.easy = nullptr;
        }
    }
    if (multi_) curl_multi_cleanup(multi_);
    multi_ = nullptr;
}

void ImageCache::fail(Entry& e, const std::string& why) {
    e.image.state = State::Failed;
    e.image.error = why;
    e.bytes.clear();
    e.bytes.shrink_to_fit();
    e.needsDecode = false;
}

const ImageCache::Image& ImageCache::request(const std::string& src) {
    auto it = entries_.find(src);
    if (it != entries_.end()) {
        it->second.lastUsedFrame = frame_;
        return it->second.image;
    }
    Entry& e = entries_[src];
    e.lastUsedFrame = frame_;
    if (src.empty()) {
        fail(e, "No image source");
    } else if (isNetworkSource(src)) {
        std::string offline = offlinePath(src);
        if (!offline.empty() && readWholeFile(offline, e.bytes)) {
            e.needsDecode = true;
        } else {
            e.isNetwork = true;
            if (networkEnabled_) e.queued = true;
            else fail(e, "Network disabled");
        }
    } else if (startsWith(src, "data:")) {
        if (decodeDataUri(src, e.bytes)) e.needsDecode = true;
        else fail(e, "Bad data: URI");
    } else if (readWholeFile(resolveFilePath(src), e.bytes)) {
        e.needsDecode = true;
    } else {
        fail(e, "File not found");
    }
    return e.image;
}

size_t ImageCache::writeCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* e = static_cast<Entry*>(userdata);
    size_t n = size * nmemb;
    if (e->bytes.size() + n > MAX_DOWNLOAD_BYTES) return 0; // aborts the transfer
    e->bytes.append(ptr, n);
    return n;
}

void ImageCache::startDownload(const std::string& src, Entry& e) {
    if (!multi_) multi_ = curl_multi_init();
    CURL* easy = curl_easy_init();
    if (!multi_ || !easy) {
        if (easy) curl_easy_cleanup(easy);
        fail(e, "Network unavailable");
        return;
    }
    curl_easy_setopt(easy, CURLOPT_URL, src.c_str());
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &ImageCache::writeCallback);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, &e); // unordered_map nodes don't move
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(easy, CURLOPT_TIMEOUT, 40L);
    curl_easy_setopt(easy, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(easy, CURLOPT_USERAGENT, OPENUI3DS_USER_AGENT);
    // Ask for formats we can decode; servers that negotiate (CDNs) then skip WebP and AVIF.
    static curl_slist* acceptHeader = curl_slist_append(nullptr, "Accept: image/jpeg,image/png,image/gif,image/bmp;q=0.9,*/*;q=0.1");
    curl_easy_setopt(easy, CURLOPT_HTTPHEADER, acceptHeader);
    applyTlsOptions(easy);
    curl_multi_add_handle(multi_, easy);
    e.easy = easy;
    e.queued = false;
    ++activeDownloads_;
}

void ImageCache::pumpDownloads() {
    // Start queued downloads, most recently requested first.
    if (activeDownloads_ < MAX_CONCURRENT_DOWNLOADS) {
        std::vector<std::pair<uint64_t, std::string>> queued;
        for (auto& kv : entries_) {
            if (kv.second.queued) queued.emplace_back(kv.second.lastUsedFrame, kv.first);
        }
        std::sort(queued.begin(), queued.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (const auto& q : queued) {
            if (activeDownloads_ >= MAX_CONCURRENT_DOWNLOADS) break;
            startDownload(q.second, entries_[q.second]);
        }
    }
    if (!multi_ || activeDownloads_ == 0) return;

    int running = 0;
    curl_multi_perform(multi_, &running);
    int left = 0;
    while (CURLMsg* msg = curl_multi_info_read(multi_, &left)) {
        if (msg->msg != CURLMSG_DONE) continue;
        CURL* easy = msg->easy_handle;
        for (auto& kv : entries_) {
            Entry& e = kv.second;
            if (e.easy != easy) continue;
            long code = 0;
            curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &code);
            CURLcode res = msg->data.result;
            curl_multi_remove_handle(multi_, easy);
            curl_easy_cleanup(easy);
            e.easy = nullptr;
            --activeDownloads_;
            if (res == CURLE_WRITE_ERROR && e.bytes.size() >= MAX_DOWNLOAD_BYTES / 2) {
                fail(e, "Image too large");
            } else if (res != CURLE_OK) {
                fail(e, code >= 400 ? ("HTTP " + std::to_string(code)) : curlErrorText(res));
            } else {
                e.needsDecode = true;
            }
            break;
        }
    }
}

void ImageCache::decode(Entry& e, Canvas& canvas) {
    e.needsDecode = false;
    const auto* data = reinterpret_cast<const stbi_uc*>(e.bytes.data());
    int len = static_cast<int>(e.bytes.size());
    int w = 0, h = 0, comp = 0;
    if (!stbi_info_from_memory(data, len, &w, &h, &comp)) {
        bool webp = e.bytes.size() > 12 && e.bytes.compare(8, 4, "WEBP") == 0;
        fail(e, webp ? "WebP isn't supported" : "Not a JPEG, PNG, GIF or BMP");
        return;
    }
    if (static_cast<long long>(w) * h > MAX_SOURCE_PIXELS) {
        fail(e, "Image too large (" + std::to_string(w) + "x" + std::to_string(h) + ")");
        return;
    }
    stbi_uc* px = stbi_load_from_memory(data, len, &w, &h, &comp, 4);
    e.bytes.clear();
    e.bytes.shrink_to_fit();
    if (!px) {
        fail(e, "Couldn't decode image");
        return;
    }
    std::vector<uint8_t> rgba(px, px + static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    stbi_image_free(px);
    downscale(rgba, w, h, MAX_SIDE);

    uint32_t tex = canvas.createTexture(rgba.data(), w, h);
    if (!tex) {
        fail(e, "Out of texture memory");
        return;
    }
    e.image.texture = tex;
    e.image.width = w;
    e.image.height = h;
    e.image.state = State::Ready;
}

void ImageCache::evict(Canvas& canvas) {
    std::vector<std::pair<uint64_t, std::string>> live;
    for (auto& kv : entries_) {
        if (kv.second.image.texture) live.emplace_back(kv.second.lastUsedFrame, kv.first);
    }
    if (live.size() <= MAX_TEXTURES) return;
    std::sort(live.begin(), live.end());
    size_t excess = live.size() - MAX_TEXTURES;
    for (size_t i = 0; i < excess; ++i) {
        // Never free something drawn in the last frame; it may still be on screen.
        if (live[i].first + 1 >= frame_) break;
        auto it = entries_.find(live[i].second);
        canvas.destroyTexture(it->second.image.texture);
        entries_.erase(it); // requested again later, it reloads
    }
}

void ImageCache::update(Canvas& canvas) {
    ++frame_;
    pumpDownloads();
    // Decode one image per frame so a burst of images doesn't stall a single frame for long.
    for (auto& kv : entries_) {
        if (kv.second.needsDecode) {
            decode(kv.second, canvas);
            break;
        }
    }
    evict(canvas);
}

void ImageCache::clear(Canvas& canvas) {
    for (auto& kv : entries_) {
        Entry& e = kv.second;
        if (e.easy) {
            if (multi_) curl_multi_remove_handle(multi_, e.easy);
            curl_easy_cleanup(e.easy);
            e.easy = nullptr;
        }
        if (e.image.texture) canvas.destroyTexture(e.image.texture);
    }
    entries_.clear();
    activeDownloads_ = 0;
    if (multi_) curl_multi_cleanup(multi_);
    multi_ = nullptr;
}

std::vector<std::string> ImageCache::localFailures() const {
    std::vector<std::string> out;
    for (const auto& kv : entries_) {
        if (kv.second.isNetwork || kv.second.image.state != State::Failed) continue;
        std::string name = kv.first.size() > 48 ? kv.first.substr(0, 45) + "..." : kv.first;
        out.push_back(name + ": " + kv.second.image.error);
    }
    return out;
}

} // namespace openui3ds
