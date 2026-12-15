#include "updater.hpp"

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <tuple>
#include <cstdio>
#include <vector>

namespace updater {
namespace {

namespace fs = std::filesystem;

constexpr wchar_t user_agent[] = L"gta6master-vodka-updater";
constexpr wchar_t latest_release_url[] = L"https://api.github.com/repos/ferdaber/gta6master-vodka/releases/latest";
// Only packages attached to this repository's releases are accepted.
constexpr std::wstring_view download_prefix = L"https://github.com/ferdaber/gta6master-vodka/releases/download/";
constexpr std::size_t max_metadata_bytes = 4u << 20;
constexpr std::uint64_t max_package_bytes = 64u << 20;
// Backups are named "<file>.gta6update-<n>.old"; remove_leftovers only touches that pattern.
constexpr std::wstring_view backup_marker = L".gta6update-";
constexpr std::wstring_view backup_extension = L".old";
// Files every package must contain before anything is replaced.
constexpr const wchar_t* required_files[]{L"gta6master.exe", L"gta6master-cli.exe", L"gta6master.dll"};

std::wstring widen(std::string_view text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size > 0 ? size : 0), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
    return result;
}

std::wstring win32_error(const wchar_t* what, DWORD code = GetLastError()) {
    return std::wstring(what) + L" (error " + std::to_wstring(code) + L")";
}

void append_utf8(std::string& out, std::uint32_t code) {
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xC0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xE0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

std::optional<std::uint32_t> read_hex4(std::string_view json, std::size_t at) {
    if (at + 4 > json.size()) return std::nullopt;
    unsigned code{};
    const auto [ptr, ec] = std::from_chars(json.data() + at, json.data() + at + 4, code, 16);
    if (ec != std::errc{} || ptr != json.data() + at + 4) return std::nullopt;
    return code;
}

// Reads one JSON string value starting at `quote` (the opening quote) as UTF-8. \u escapes,
// including surrogate pairs, are decoded; a lone surrogate becomes U+FFFD.
std::optional<std::string> read_string(std::string_view json, std::size_t quote, std::size_t* end = nullptr) {
    if (quote >= json.size() || json[quote] != '"') return std::nullopt;
    std::string value;
    for (std::size_t i = quote + 1; i < json.size(); ++i) {
        const char c = json[i];
        if (c == '"') {
            if (end) *end = i + 1;
            return value;
        }
        if (c != '\\') {
            value += c;
            continue;
        }
        if (++i >= json.size()) return std::nullopt;
        switch (json[i]) {
            case 'n': value += '\n'; break;
            case 't': value += '\t'; break;
            case 'r': value += '\r'; break;
            case 'b': value += '\b'; break;
            case 'f': value += '\f'; break;
            case 'u': {
                auto code = read_hex4(json, i + 1);
                if (!code) return std::nullopt;
                i += 4;
                if (*code >= 0xD800 && *code <= 0xDBFF && i + 2 < json.size() && json[i + 1] == '\\' &&
                        json[i + 2] == 'u') {
                    const auto low = read_hex4(json, i + 3);
                    if (low && *low >= 0xDC00 && *low <= 0xDFFF) {
                        code = 0x10000 + ((*code - 0xD800) << 10) + (*low - 0xDC00);
                        i += 6;
                    }
                }
                append_utf8(value, *code >= 0xD800 && *code <= 0xDFFF ? 0xFFFD : *code);
                break;
            }
            default: value += json[i]; break;
        }
    }
    return std::nullopt;
}

// Finds `"key"` at or after `from` and returns the position just after its colon.
std::size_t find_value(std::string_view json, std::string_view key, std::size_t from, std::size_t until) {
    const std::string needle = "\"" + std::string(key) + "\"";
    for (std::size_t at = json.find(needle, from); at != std::string_view::npos && at < until;
            at = json.find(needle, at + 1)) {
        std::size_t i = at + needle.size();
        while (i < json.size() && (json[i] == ' ' || json[i] == '\n' || json[i] == '\r' || json[i] == '\t')) ++i;
        if (i >= json.size() || json[i] != ':') continue;
        ++i;
        while (i < json.size() && (json[i] == ' ' || json[i] == '\n' || json[i] == '\r' || json[i] == '\t')) ++i;
        return i < until ? i : std::string_view::npos;
    }
    return std::string_view::npos;
}

struct Tag {
    int year{}, month{}, day{}, counter{1};
};

std::optional<Tag> parse_tag(std::wstring_view text) {
    Tag tag;
    wchar_t tail[2]{};
    // "2026-12-09" or "2026-12-09.2". The %1c catches anything after the counter.
    const int fields = swscanf_s(std::wstring(text).c_str(), L"%4d-%2d-%2d.%d%1c",
        &tag.year, &tag.month, &tag.day, &tag.counter, tail, 2u);
    if (fields == 3) {
        // Reject "2026-12-09x": the plain form must be exactly ten characters.
        if (text.size() != 10) return std::nullopt;
        tag.counter = 1;
    } else if (fields != 4) {
        return std::nullopt;
    }
    if (tag.month < 1 || tag.month > 12 || tag.day < 1 || tag.day > 31 || tag.counter < 1) return std::nullopt;
    return tag;
}

struct Url {
    std::wstring host;
    std::wstring path;
    INTERNET_PORT port{};
};

std::optional<Url> crack(const std::wstring& url) {
    URL_COMPONENTSW parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) return std::nullopt;
    Url result;
    result.host.assign(parts.lpszHostName, parts.dwHostNameLength);
    result.path.assign(parts.lpszUrlPath, parts.dwUrlPathLength);
    if (parts.lpszExtraInfo) result.path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    result.port = parts.nPort;
    return result;
}

class Handle {
public:
    explicit Handle(HINTERNET handle = nullptr) noexcept : handle_(handle) {}
    ~Handle() { if (handle_) WinHttpCloseHandle(handle_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HINTERNET get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr; }
private:
    HINTERNET handle_;
};

// HTTPS GET. Follows redirects (release downloads redirect to GitHub's asset host) but never to
// plain HTTP, which is WinHTTP's default redirect policy.
std::optional<std::string> http_get(const std::wstring& url, std::uint64_t max_bytes, const wchar_t* accept,
        std::wstring& error) {
    const auto parts = crack(url);
    if (!parts) {
        error = L"Not an HTTPS URL: " + url;
        return std::nullopt;
    }
    Handle session(WinHttpOpen(user_agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) {
        error = win32_error(L"WinHttpOpen failed");
        return std::nullopt;
    }
    WinHttpSetTimeouts(session.get(), 10000, 10000, 15000, 30000);
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    if (!WinHttpSetOption(session.get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
        protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2; // Windows 10 builds without TLS 1.3 support.
        WinHttpSetOption(session.get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
    }
    Handle connection(WinHttpConnect(session.get(), parts->host.c_str(), parts->port, 0));
    if (!connection) {
        error = win32_error(L"WinHttpConnect failed");
        return std::nullopt;
    }
    Handle request(WinHttpOpenRequest(connection.get(), L"GET", parts->path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!request) {
        error = win32_error(L"WinHttpOpenRequest failed");
        return std::nullopt;
    }
    const std::wstring headers = std::wstring(L"Accept: ") + accept + L"\r\n";
    if (!WinHttpSendRequest(request.get(), headers.c_str(), static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.get(), nullptr)) {
        error = win32_error(L"The request failed");
        return std::nullopt;
    }
    DWORD status{};
    DWORD status_size = sizeof(status);
    WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
        error = L"The server answered HTTP " + std::to_wstring(status) + L" for " + url;
        return std::nullopt;
    }
    std::string body;
    for (;;) {
        DWORD available{};
        if (!WinHttpQueryDataAvailable(request.get(), &available)) {
            error = win32_error(L"Reading the response failed");
            return std::nullopt;
        }
        if (available == 0) break;
        if (body.size() + available > max_bytes) {
            error = L"The response is larger than expected.";
            return std::nullopt;
        }
        const std::size_t offset = body.size();
        body.resize(offset + available);
        DWORD read{};
        if (!WinHttpReadData(request.get(), body.data() + offset, available, &read)) {
            error = win32_error(L"Reading the response failed");
            return std::nullopt;
        }
        body.resize(offset + read);
    }
    return body;
}

std::optional<std::string> sha256_hex(std::string_view data) {
    BCRYPT_ALG_HANDLE algorithm{};
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) return std::nullopt;
    std::array<unsigned char, 32> digest{};
    const NTSTATUS status = BCryptHash(algorithm, nullptr, 0,
        reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), static_cast<ULONG>(data.size()),
        digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!BCRYPT_SUCCESS(status)) return std::nullopt;
    std::string hex;
    constexpr char digits[] = "0123456789abcdef";
    for (const unsigned char byte : digest) {
        hex += digits[byte >> 4];
        hex += digits[byte & 15];
    }
    return hex;
}

// Extracts with .NET's ZipFile through Windows PowerShell. Windows' tar.exe cannot decode the UTF-8
// name of 使用说明.txt, and Expand-Archive breaks when PSModulePath points at PowerShell 7's
// modules (a loader started from pwsh). ExtractToDirectory refuses entries outside `destination`.
bool extract(const fs::path& archive, const fs::path& destination, std::wstring& error) {
    std::wstring system(MAX_PATH, L'\0');
    const UINT length = GetSystemDirectoryW(system.data(), static_cast<UINT>(system.size()));
    if (length == 0 || length >= system.size()) {
        error = win32_error(L"GetSystemDirectory failed");
        return false;
    }
    system.resize(length);
    const std::wstring powershell = system + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    // PowerShell single-quoted strings only need ' doubled.
    const auto quote = [](const fs::path& path) {
        std::wstring quoted = L"'";
        for (const wchar_t c : path.wstring()) {
            if (c == L'\'') quoted += L'\'';
            quoted += c;
        }
        return quoted + L"'";
    };
    std::wstring command = L"\"" + powershell + L"\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "
        L"\"$ErrorActionPreference='Stop'; Add-Type -AssemblyName System.IO.Compression.FileSystem; "
        L"[IO.Compression.ZipFile]::ExtractToDirectory(" + quote(archive) + L", " + quote(destination) + L")\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(powershell.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
            destination.c_str(), &startup, &process)) {
        error = win32_error(L"Could not start PowerShell to extract the package");
        return false;
    }
    CloseHandle(process.hThread);
    const DWORD wait = WaitForSingleObject(process.hProcess, 120000);
    DWORD exit_code = 1;
    if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &exit_code);
    else TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hProcess);
    if (exit_code != 0) {
        error = L"PowerShell could not extract the package (exit code " + std::to_wstring(exit_code) + L").";
        return false;
    }
    return true;
}

bool is_backup(const fs::path& path) {
    const std::wstring name = path.filename().wstring();
    return name.size() > backup_extension.size() && name.ends_with(backup_extension) &&
        name.find(backup_marker) != std::wstring::npos;
}

} // namespace

bool is_newer(std::wstring_view candidate, std::wstring_view installed) noexcept {
    try {
        const auto next = parse_tag(candidate);
        const auto current = parse_tag(installed);
        if (!next || !current) return false;
        return std::tie(next->year, next->month, next->day, next->counter) >
            std::tie(current->year, current->month, current->day, current->counter);
    } catch (...) {
        return false;
    }
}

std::optional<Release> parse_release(std::string_view json) {
    Release release;
    const auto tag_at = find_value(json, "tag_name", 0, json.size());
    const auto tag = tag_at == std::string_view::npos ? std::nullopt : read_string(json, tag_at);
    if (!tag || tag->empty()) return std::nullopt;
    release.tag = widen(*tag);

    // Find the asset whose "name" is the package, then read its fields up to its download URL,
    // which GitHub writes last in each asset object.
    for (std::size_t from = 0;;) {
        const auto name_at = find_value(json, "name", from, json.size());
        if (name_at == std::string_view::npos) return std::nullopt;
        std::size_t name_end{};
        const auto name = read_string(json, name_at, &name_end);
        from = name_at + 1;
        if (!name || *name != package_name) continue;

        const auto url_at = find_value(json, "browser_download_url", name_end, json.size());
        const auto url = url_at == std::string_view::npos ? std::nullopt : read_string(json, url_at);
        if (!url) return std::nullopt;
        release.download_url = widen(*url);
        if (!release.download_url.starts_with(download_prefix)) return std::nullopt;

        const auto size_at = find_value(json, "size", name_end, url_at);
        if (size_at != std::string_view::npos) {
            std::from_chars(json.data() + size_at, json.data() + json.size(), release.size);
        }
        const auto digest_at = find_value(json, "digest", name_end, url_at);
        if (digest_at != std::string_view::npos) {
            const auto digest = read_string(json, digest_at);
            if (digest && digest->starts_with("sha256:") && digest->size() == 7 + 64) {
                release.sha256 = digest->substr(7);
                for (auto& c : release.sha256) c = static_cast<char>(c >= 'A' && c <= 'F' ? c - 'A' + 'a' : c);
            }
        }
        const auto notes_at = find_value(json, "body", 0, json.size());
        if (notes_at != std::string_view::npos) {
            if (const auto notes = read_string(json, notes_at)) release.highlights = highlights(*notes);
        }
        return release;
    }
}

std::vector<std::wstring> highlights(std::string_view notes, std::size_t limit) {
    const auto trim = [](std::string_view text) {
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
        while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) text.remove_suffix(1);
        return text;
    };
    // Drops **, __ and ` and turns [text](url) into text.
    const auto plain = [](std::string_view text) {
        std::string out;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if ((text[i] == '*' || text[i] == '_') && i + 1 < text.size() && text[i + 1] == text[i]) {
                ++i;
            } else if (text[i] == '`') {
            } else if (text[i] == ']' && i + 1 < text.size() && text[i + 1] == '(') {
                const auto close = text.find(')', i);
                if (close == std::string_view::npos) {
                    out += text[i];
                } else {
                    i = close;
                }
            } else if (text[i] != '[') {
                out += text[i];
            }
        }
        return out;
    };
    const auto shorten = [&](std::string_view bullet) {
        std::string line;
        if (bullet.starts_with("**")) {
            const auto close = bullet.find("**", 2);
            if (close != std::string_view::npos) {
                line = plain(bullet.substr(2, close - 2));
                const auto rest = trim(bullet.substr(close + 2));
                const auto paren = rest.find(')');
                if (rest.starts_with('(') && paren != std::string_view::npos) {
                    line += ' ';
                    line += plain(rest.substr(0, paren + 1));
                }
            }
        }
        if (line.empty()) {
            line = plain(bullet);
            const auto stop = line.find(". ");
            if (stop != std::string::npos) line.resize(stop);
        }
        while (!line.empty() && (line.back() == '.' || line.back() == ':' || line.back() == ' ')) line.pop_back();
        std::wstring wide = widen(line);
        constexpr std::size_t max_chars = 140;
        if (wide.size() > max_chars) {
            auto cut = wide.rfind(L' ', max_chars);
            wide.resize(cut == std::wstring::npos || cut < max_chars / 2 ? max_chars : cut);
            while (!wide.empty() && (wide.back() == L',' || wide.back() == L' ')) wide.pop_back();
            wide += L'\u2026';
        }
        return wide;
    };

    std::vector<std::string> bullets;
    bool in_section = false;
    bool in_bullet = false;
    for (std::size_t start = 0; start <= notes.size();) {
        auto end = notes.find('\n', start);
        if (end == std::string_view::npos) end = notes.size();
        const std::string_view raw = notes.substr(start, end - start);
        start = end + 1;
        const auto line = trim(raw);
        if (line.starts_with('#')) {
            if (in_section) break;
            std::string title; // "## What's new" in lower case, without the hashes.
            for (const char c : trim(line.substr((std::min)(line.find_first_not_of('#'), line.size())))) {
                title += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
            }
            in_section = title.starts_with("what") && title.find("new") != std::string::npos;
            continue;
        }
        if (!in_section) continue;
        const bool top_level = !raw.empty() && raw.front() != ' ' && raw.front() != '\t';
        if (top_level && (line.starts_with("- ") || line.starts_with("* "))) {
            bullets.emplace_back(trim(line.substr(2)));
            in_bullet = true;
        } else if (line.empty() || top_level) {
            in_bullet = false; // Paragraphs and nested lists are not summarized.
        } else if (in_bullet && !line.starts_with("- ") && !line.starts_with("* ")) {
            bullets.back() += ' ';
            bullets.back() += line;
        } else {
            in_bullet = false;
        }
    }

    std::vector<std::wstring> result;
    for (const auto& bullet : bullets) {
        if (result.size() == limit) {
            result.emplace_back(L"\u2026");
            break;
        }
        auto line = shorten(bullet);
        if (!line.empty()) result.push_back(std::move(line));
    }
    return result;
}

std::optional<Release> fetch_latest(std::wstring& error) {
    const auto body = http_get(latest_release_url, max_metadata_bytes, L"application/vnd.github+json", error);
    if (!body) return std::nullopt;
    auto release = parse_release(*body);
    if (!release) error = L"The latest release has no usable gta6master-vodka-x64.zip package.";
    return release;
}

fs::path work_directory() {
    std::wstring temp(MAX_PATH + 1, L'\0');
    const DWORD length = GetTempPathW(static_cast<DWORD>(temp.size()), temp.data());
    temp.resize(length > 0 && length < temp.size() ? length : 0);
    return fs::path(temp) / L"gta6master-update";
}

std::optional<fs::path> download(const Release& release, std::wstring& error) {
    if (!release.download_url.starts_with(download_prefix)) {
        error = L"Refusing to download from " + release.download_url;
        return std::nullopt;
    }
    const auto body = http_get(release.download_url, max_package_bytes, L"application/octet-stream", error);
    if (!body) return std::nullopt;
    if (release.size && body->size() != release.size) {
        error = L"The download is " + std::to_wstring(body->size()) + L" bytes, but the release lists " +
            std::to_wstring(release.size) + L".";
        return std::nullopt;
    }
    if (!release.sha256.empty()) {
        const auto hash = sha256_hex(*body);
        if (!hash || *hash != release.sha256) {
            error = L"The download does not match the SHA-256 digest of the release.";
            return std::nullopt;
        }
    }

    std::error_code ec;
    const fs::path root = work_directory();
    fs::remove_all(root, ec);
    const fs::path files = root / L"files";
    fs::create_directories(files, ec);
    if (ec) {
        error = L"Could not create " + files.wstring();
        return std::nullopt;
    }
    const fs::path archive = root / widen(package_name);
    {
        FILE* file{};
        if (_wfopen_s(&file, archive.c_str(), L"wb") != 0 || !file) {
            error = L"Could not write " + archive.wstring();
            return std::nullopt;
        }
        const bool written = std::fwrite(body->data(), 1, body->size(), file) == body->size();
        const bool closed = std::fclose(file) == 0;
        if (!written || !closed) {
            error = L"Could not write " + archive.wstring();
            return std::nullopt;
        }
    }
    if (!extract(archive, files, error)) return std::nullopt;
    for (const auto* required : required_files) {
        if (!fs::is_regular_file(files / required, ec)) {
            error = std::wstring(L"The package has no ") + required + L".";
            return std::nullopt;
        }
    }
    return files;
}

bool install(const fs::path& package, const fs::path& install_dir, std::wstring& error) {
    struct Step {
        fs::path target;
        fs::path backup; // Empty when the file is new.
    };
    std::vector<Step> done;
    const auto roll_back = [&] {
        for (auto step = done.rbegin(); step != done.rend(); ++step) {
            DeleteFileW(step->target.c_str());
            if (!step->backup.empty()) MoveFileExW(step->backup.c_str(), step->target.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    };

    std::error_code ec;
    std::vector<fs::path> sources;
    for (fs::recursive_directory_iterator it(package, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_symlink(ec)) {
            if (it->is_directory(ec)) it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec)) sources.push_back(it->path());
    }
    if (ec || sources.empty()) {
        error = L"Could not read the extracted package.";
        return false;
    }

    const ULONGLONG stamp = GetTickCount64();
    for (const auto& source : sources) {
        const fs::path target = install_dir / source.lexically_relative(package);
        fs::create_directories(target.parent_path(), ec);
        Step step{target, {}};
        if (fs::exists(target, ec)) {
            step.backup = target;
            step.backup += std::wstring(backup_marker) + std::to_wstring(stamp) + std::wstring(backup_extension);
            if (!MoveFileExW(target.c_str(), step.backup.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                error = win32_error((L"Could not rename " + target.wstring()).c_str());
                roll_back();
                return false;
            }
        }
        if (!MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) {
            error = win32_error((L"Could not write " + target.wstring()).c_str());
            if (!step.backup.empty()) MoveFileExW(step.backup.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING);
            roll_back();
            return false;
        }
        done.push_back(std::move(step));
    }
    return true;
}

bool remove_leftovers(const fs::path& install_dir) noexcept {
    try {
        bool clean = true;
        std::error_code ec;
        // Only the folders a package writes to: the install folder and its direct subfolders.
        std::vector<fs::path> folders{install_dir};
        for (fs::directory_iterator it(install_dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_directory(ec) && !it->is_symlink(ec)) folders.push_back(it->path());
        }
        for (const auto& folder : folders) {
            for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                if (!it->is_regular_file(ec) || !is_backup(it->path())) continue;
                if (!DeleteFileW(it->path().c_str())) clean = false;
            }
        }
        return clean;
    } catch (...) {
        return false;
    }
}

} // namespace updater
