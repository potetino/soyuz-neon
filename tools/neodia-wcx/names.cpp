#include "image.hpp"

namespace neodia {
namespace {

[[noreturn]] void invalid() {
    throw Error(Status::data, "Invalid path or name. DNFS uses 8.3 Latin/Cyrillic names, digits and '_'");
}

void append_utf8(std::string &out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
        return;
    }
    if (cp < 0x800) {
        out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
    } else {
        if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
        } else {
            out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
        }
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
    }
    out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
}

std::string codepage_name(const std::string &name) {
    const auto text = to_utf16(name);
    std::string result;
    unsigned count = 0;
    bool dot = false;
    for (size_t i = 0; i < text.size(); ++i) {
        auto c = text[i];
        if (c == u'.') {
            if (dot || count == 0) invalid();
            dot = true;
            count = 0;
            result.push_back('.');
            continue;
        }
        if (c >= u'a' && c <= u'z') c -= u'a' - u'A';
        if (c >= u'а' && c <= u'я') c -= u'а' - u'А';
        if (c == u'ё') c = u'Ё';
        // Finder may use a decomposed spelling of Ё.
        if (c == u'Е' && i + 1 < text.size() && text[i + 1] == 0x308) {
            c = u'Ё';
            ++i;
        }
        if (c == u'И' && i + 1 < text.size() && text[i + 1] == 0x306) {
            c = u'Й';
            ++i;
        }
        if (c >= u'А' && c <= u'Я') c = 0x80 + (c - u'А');
        else if (c == u'Ё') c = 0xf0;
        else if (!((c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9') || c == u'_'))
            invalid();
        if (++count > (dot ? 3U : 8U)) invalid();
        result.push_back(static_cast<char>(c));
    }
    if (count == 0) invalid();
    return result;
}

} // namespace

std::string from_utf16(const std::u16string &text) {
    std::string result;
    for (size_t i = 0; i < text.size(); ++i) {
        uint32_t c = text[i];
        if (c >= 0xd800 && c < 0xdc00) {
            if (++i == text.size() || text[i] < 0xdc00 || text[i] >= 0xe000) invalid();
            c = 0x10000 + ((c - 0xd800) << 10) + (text[i] - 0xdc00);
        } else if (c >= 0xdc00 && c < 0xe000) invalid();
        append_utf8(result, c);
    }
    return result;
}

std::u16string to_utf16(const std::string &text) {
    std::u16string result;
    for (size_t i = 0; i < text.size();) {
        uint32_t c = static_cast<unsigned char>(text[i++]);
        unsigned tail = 0;
        uint32_t minimum = 0;
        if (c >= 0xc2 && c <= 0xdf) { tail = 1; minimum = 0x80; c &= 0x1f; }
        else if (c >= 0xe0 && c <= 0xef) { tail = 2; minimum = 0x800; c &= 0x0f; }
        else if (c >= 0xf0 && c <= 0xf4) { tail = 3; minimum = 0x10000; c &= 0x07; }
        else if (c >= 0x80) invalid();
        if (tail > text.size() - i) invalid();
        while (tail--) {
            const auto byte = static_cast<unsigned char>(text[i++]);
            if ((byte & 0xc0) != 0x80) invalid();
            c = (c << 6) | (byte & 0x3f);
        }
        if (c < minimum || c > 0x10ffff || (c >= 0xd800 && c < 0xe000)) invalid();
        if (c >= 0x10000) {
            c -= 0x10000;
            result.push_back(static_cast<char16_t>(0xd800 | (c >> 10)));
            c = 0xdc00 | (c & 0x3ff);
        }
        result.push_back(static_cast<char16_t>(c));
    }
    return result;
}

std::string from_cp866(const std::string &bytes) {
    std::string result;
    for (unsigned char c : bytes) {
        if (c < 0x80) result.push_back(static_cast<char>(c));
        else if (c <= 0x9f) append_utf8(result, u'А' + (c - 0x80));
        else if (c == 0xf0) append_utf8(result, u'Ё');
        else invalid();
    }
    return result;
}

std::vector<std::string> relative_parts(const std::string &path) {
    std::vector<std::string> result;
    for (size_t pos = 0; pos < path.size();) {
        const auto next = path.find_first_of("/\\", pos);
        auto name = path.substr(pos, next == std::string::npos ? next : next - pos);
        if (name.empty() || name == "." || name == ".." || name.find('\0') != std::string::npos)
            invalid();
        result.push_back(std::move(name));
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    return result;
}

std::vector<std::string> archive_parts(const std::string &name) {
    const auto start = name.find_first_not_of("/\\");
    if (start == std::string::npos) return {};
    auto parts = relative_parts(name.substr(start));
    for (auto &part : parts) part = codepage_name(part);
    return parts;
}

std::string join(const std::string &directory, const std::string &name) {
    if (directory.empty() || name.empty()) return directory + name;
    return directory.back() == '/' ? directory + name : directory + "/" + name;
}

} // namespace neodia
