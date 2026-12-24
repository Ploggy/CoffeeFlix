#include "screens/homebrew.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <functional>
#include <strings.h>
#include <sys/stat.h>

#include "core/gunzip.hpp"

namespace homebrew {
namespace {

// A .wuhb is a big-endian RomFS image starting with "WUHB"; its name and icon are meta/meta.ini and meta/iconTex.tga(.gz).
uint64_t Number(const std::string& data, size_t at, size_t bytes) {
    if (at > data.size() || data.size() - at < bytes) return UINT64_MAX;
    uint64_t value = 0;
    for (size_t i = 0; i < bytes; ++i) value = (value << 8) | static_cast<unsigned char>(data[at + i]);
    return value;
}

bool Read(FILE* file, uint64_t at, uint64_t size, std::string& out) {
    if (size > 1024 * 1024 || at > 0x7FFFFFFF || std::fseek(file, static_cast<long>(at), SEEK_SET) != 0) return false;
    out.resize(static_cast<size_t>(size));
    return std::fread(out.data(), 1, out.size(), file) == out.size();
}

void ReadBundle(const std::string& path, std::string& ini, std::string& icon) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return;
    std::string header, dirs, files;
    if (Read(file, 0, 80, header) && header.compare(0, 4, "WUHB") == 0 &&
        Read(file, Number(header, 24, 8), Number(header, 32, 8), dirs) &&
        Read(file, Number(header, 56, 8), Number(header, 64, 8), files)) {
        const uint64_t partition = Number(header, 72, 8);
        // The root folder is the first entry; find "meta" among its children.
        uint64_t dir = Number(dirs, 8, 4);
        for (int n = 0; n < 256 && dir < dirs.size(); ++n, dir = Number(dirs, dir + 4, 4)) {
            const uint64_t length = Number(dirs, dir + 20, 4);
            if (length != 4 || dirs.size() < dir + 28 || dirs.compare(dir + 24, 4, "meta") != 0) continue;
            uint64_t entry = Number(dirs, dir + 12, 4);
            for (int m = 0; m < 256 && entry < files.size(); ++m, entry = Number(files, entry + 4, 4)) {
                const uint64_t len = Number(files, entry + 28, 4);
                if (len > 64 || files.size() < entry + 32 + len) break;
                const std::string name = files.substr(entry + 32, len);
                const bool isIcon = name == "iconTex.tga" || name == "iconTex.tga.gz";
                std::string data;
                if ((!isIcon && name != "meta.ini") ||
                    !Read(file, partition + Number(files, entry + 8, 8), Number(files, entry + 16, 8), data)) continue;
                if (!isIcon) {
                    ini = std::move(data);
                    continue;
                }
                // Plain bytes go through as they are; a gzip is unpacked, up to a sane size.
                std::string plain;
                gunzip::Stream stream([&plain](const char* bytes, size_t size) {
                    if (plain.size() + size <= 1024 * 1024) plain.append(bytes, size);
                });
                if (stream.feed(data.data(), data.size())) icon = std::move(plain);
            }
            break;
        }
    }
    std::fclose(file);
}

std::string IniValue(const std::string& ini, const std::string& key) {
    size_t at = 0;
    while (at < ini.size()) {
        size_t end = ini.find('\n', at);
        if (end == std::string::npos) end = ini.size();
        std::string line = ini.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.compare(0, key.size() + 1, key + "=") == 0) return line.substr(key.size() + 1);
    }
    return {};
}

bool EndsWith(const std::string& name, const char* suffix) {
    const size_t length = std::strlen(suffix);
    return name.size() > length && strcasecmp(name.c_str() + name.size() - length, suffix) == 0;
}

}

std::vector<game_library::Game> scan(const std::string& sd, const std::string& icons, const std::string& skip) {
    std::vector<game_library::Game> found;
    mkdir(icons.c_str(), 0777);
    // wiiu/apps itself and one folder below it.
    std::function<void(const std::string&, int)> walk = [&](const std::string& folder, int depth) {
        DIR* dir = opendir((sd + "/" + folder).c_str());
        if (!dir) return;
        while (dirent* item = readdir(dir)) {
            const std::string name = item->d_name;
            if (name.empty() || name[0] == '.') continue;  // also the ._ files macOS leaves
            const std::string relative = folder + "/" + name;
            const std::string full = sd + "/" + relative;
            struct stat st{};
            if (stat(full.c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) {
                if (depth < 1) walk(relative, depth + 1);
                continue;
            }
            const bool wuhb = EndsWith(name, ".wuhb");
            if ((!wuhb && !EndsWith(name, ".rpx")) || full == skip) continue;
            game_library::Game game;
            game.file = relative;
            game.name = name.substr(0, name.rfind('.'));
            // A bare code.rpx or boot.rpx says nothing: its folder's name does.
            if (depth > 0 && !wuhb) game.name = folder.substr(folder.rfind('/') + 1);
            if (wuhb) {
                std::string ini, icon;
                ReadBundle(full, ini, icon);
                std::string title = IniValue(ini, "longname");
                if (title.empty()) title = IniValue(ini, "shortname");
                if (!title.empty()) game.name = title;
                if (!icon.empty()) {
                    const std::string cached = icons + "/" + std::to_string(std::hash<std::string>{}(relative)) + "-" +
                        std::to_string(static_cast<long long>(st.st_mtime)) + ".tga";
                    struct stat old{};
                    bool ok = stat(cached.c_str(), &old) == 0 && static_cast<size_t>(old.st_size) == icon.size();
                    if (!ok) {
                        if (FILE* out = std::fopen(cached.c_str(), "wb")) {
                            ok = std::fwrite(icon.data(), 1, icon.size(), out) == icon.size();
                            if (std::fclose(out) != 0) ok = false;
                        }
                    }
                    if (ok) game.icon = cached;
                }
            }
            found.push_back(std::move(game));
        }
        closedir(dir);
    };
    walk("wiiu/apps", 0);
    std::sort(found.begin(), found.end(), [](const game_library::Game& a, const game_library::Game& b) { return a.name < b.name; });
    return found;
}

}
