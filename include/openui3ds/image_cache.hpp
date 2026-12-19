#pragma once

#include "openui3ds/canvas.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

typedef void CURLM;

namespace openui3ds {

// Loads the images that Image, ImageBlock and ImageGallery point at and keeps them as GPU
// textures. Sources can be http(s) URLs (downloaded in the background over curl_multi),
// data: URIs, or file paths (relative paths resolve against the app's SD card folder on 3DS).
// JPEG, PNG, GIF (first frame) and BMP are decoded with stb_image and downscaled to fit
// MAX_SIDE, so a texture never needs more than 1 MB.
class ImageCache {
public:
    enum class State : uint8_t { Loading, Ready, Failed };

    struct Image {
        State state = State::Loading;
        int width = 0;   // decoded size after downscaling
        int height = 0;
        uint32_t texture = 0;
        std::string error;
    };

    static constexpr int MAX_SIDE = 512;
    static constexpr size_t MAX_DOWNLOAD_BYTES = 6u * 1024u * 1024u;
    static constexpr size_t MAX_TEXTURES = 12;
    static constexpr int MAX_CONCURRENT_DOWNLOADS = 3;

    ImageCache() = default;
    ~ImageCache();
    ImageCache(const ImageCache&) = delete;
    ImageCache& operator=(const ImageCache&) = delete;

    // Tests turn the network off so http(s) images fail at once instead of arriving at a
    // time that depends on the connection.
    static void setNetworkEnabled(bool enabled) { networkEnabled_ = enabled; }

    // Look up an image, queueing it the first time it is seen. Never blocks.
    const Image& request(const std::string& src);

    // Once per frame, with the real canvas: advance downloads, decode at most one image,
    // upload it, and free textures that haven't been drawn for a while.
    void update(Canvas& canvas);

    // Drop every texture (e.g. when the canvas shuts down).
    void clear(Canvas& canvas);

    // Images that failed for a reason other than the network (bad data: URI, missing file,
    // undecodable bytes). The render check treats these as errors.
    std::vector<std::string> localFailures() const;

private:
    static inline bool networkEnabled_ = true;
    struct Entry {
        Image image;
        std::string bytes;        // raw file bytes waiting to be decoded
        bool needsDecode = false;
        bool queued = false;      // http(s), waiting for a free download slot
        bool isNetwork = false;
        uint64_t lastUsedFrame = 0;
        void* easy = nullptr;     // CURL* while downloading
    };

    std::unordered_map<std::string, Entry> entries_;
    CURLM* multi_ = nullptr;
    int activeDownloads_ = 0;
    uint64_t frame_ = 0;

    void startDownload(const std::string& src, Entry& e);
    void pumpDownloads();
    void decode(Entry& e, Canvas& canvas);
    void evict(Canvas& canvas);
    void fail(Entry& e, const std::string& why);

    static size_t writeCallback(char* ptr, size_t size, size_t nmemb, void* userdata);
};

// Exposed for tests.
bool decodeBase64(const std::string& in, std::string& out);
bool decodeDataUri(const std::string& uri, std::string& out);

} // namespace openui3ds
