#pragma once

#include <string>

#if defined(__APPLE__) && !defined(__3DS__)
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace openui3ds {

// Opens an http(s) URL in the desktop browser (macOS simulator only). The URL can come
// from a model-generated @OpenUrl, so it's passed to `open` as an argument, never through
// a shell, and anything that isn't http(s) is refused.
inline bool openInBrowser(const std::string& url) {
#if defined(__APPLE__) && !defined(__3DS__)
    if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) return false;
    char* argv[] = {const_cast<char*>("open"), const_cast<char*>(url.c_str()), nullptr};
    pid_t pid = 0;
    if (posix_spawnp(&pid, "open", nullptr, nullptr, argv, environ) != 0) return false;
    int status = 0;
    waitpid(pid, &status, 0);  // `open` hands off to the browser and exits right away
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#else
    (void)url;
    return false;
#endif
}

} // namespace openui3ds
