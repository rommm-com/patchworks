#include "Json.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace smas {
namespace server {

namespace {

constexpr int kDeepest = 64;   // nesting a message may have
constexpr double kLargestWhole = 1e15;

void writeText(const std::string& text, std::string& out) {
    out += '"';
    for (const char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char code[8];
                    std::snprintf(code, sizeof(code), "\\u%04x", c);
                    out += code;
                } else {
                    out += c;
                }
        }
    }
    out += '"';
}

void appendUtf8(uint32_t code, std::string& out) {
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

class Reader {
public:
    explicit Reader(const std::string& text) : text_(text) {}

    bool whole(Json& out) {
        if (!value(out, 0)) return false;
        skip();
        return at_ == text_.size();
    }

private:
    const std::string& text_;
    size_t at_ = 0;

    void skip() {
        while (at_ < text_.size() && (text_[at_] == ' ' || text_[at_] == '\t' || text_[at_] == '\n' || text_[at_] == '\r')) ++at_;
    }

    bool take(char wanted) {
        skip();
        if (at_ >= text_.size() || text_[at_] != wanted) return false;
        ++at_;
        return true;
    }

    bool word(const char* wanted) {
        const std::string expected(wanted);
        if (text_.compare(at_, expected.size(), expected) != 0) return false;
        at_ += expected.size();
        return true;
    }

    bool hex(uint32_t& code) {
        if (at_ + 4 > text_.size()) return false;
        code = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = text_[at_++];
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0) return false;
            code = code * 16 + static_cast<uint32_t>(digit);
        }
        return true;
    }

    bool string(std::string& out) {
        if (!take('"')) return false;
        while (at_ < text_.size()) {
            const char c = text_[at_++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at_ >= text_.size()) return false;
            switch (text_[at_++]) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t code = 0;
                    if (!hex(code)) return false;
                    if (code >= 0xD800 && code < 0xDC00 && word("\\u")) {
                        uint32_t low = 0;
                        if (!hex(low) || low < 0xDC00 || low > 0xDFFF) return false;
                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                    }
                    appendUtf8(code, out);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }

    bool value(Json& out, int depth) {
        if (depth > kDeepest) return false;
        skip();
        if (at_ >= text_.size()) return false;
        switch (text_[at_]) {
            case 'n': out = Json(); return word("null");
            case 't': out = Json(true); return word("true");
            case 'f': out = Json(false); return word("false");
            case '"': {
                std::string text;
                if (!string(text)) return false;
                out = Json(std::move(text));
                return true;
            }
            case '[': return list(out, depth);
            case '{': return map(out, depth);
            default: return number(out);
        }
    }

    bool number(Json& out) {
        const char* begin = text_.c_str() + at_;
        if (*begin != '-' && (*begin < '0' || *begin > '9')) return false;
        char* end = nullptr;
        const double found = std::strtod(begin, &end);
        if (end == begin || !std::isfinite(found)) return false;
        at_ += static_cast<size_t>(end - begin);
        out = Json(found);
        return true;
    }

    bool list(Json& out, int depth) {
        out = Json::array();
        take('[');
        if (take(']')) return true;
        do {
            Json item;
            if (!value(item, depth + 1)) return false;
            out.push(std::move(item));
        } while (take(','));
        return take(']');
    }

    bool map(Json& out, int depth) {
        out = Json::object();
        take('{');
        if (take('}')) return true;
        do {
            std::string key;
            Json item;
            if (!string(key) || !take(':') || !value(item, depth + 1)) return false;
            out.add(key, std::move(item));
        } while (take(','));
        return take('}');
    }
};

} // namespace

Json Json::array(std::vector<Json> items) {
    Json value;
    value.kind_ = Kind::Array;
    value.items_ = std::move(items);
    return value;
}

Json Json::object(std::vector<std::pair<std::string, Json>> fields) {
    Json value;
    value.kind_ = Kind::Object;
    value.fields_ = std::move(fields);
    return value;
}

int Json::asInt(int fallback) const {
    if (kind_ != Kind::Number || std::fabs(number_) > 2e9) return fallback;
    return static_cast<int>(std::lround(number_));
}

bool Json::has(const std::string& key) const {
    return !(*this)[key].isNull();
}

const Json& Json::operator[](const std::string& key) const {
    static const Json kNothing;
    for (const auto& field : fields_) {
        if (field.first == key) return field.second;
    }
    return kNothing;
}

Json& Json::add(const std::string& key, Json value) {
    fields_.emplace_back(key, std::move(value));
    return *this;
}

Json& Json::push(Json value) {
    items_.push_back(std::move(value));
    return *this;
}

void Json::write(std::string& out) const {
    switch (kind_) {
        case Kind::Null: out += "null"; break;
        case Kind::Bool: out += bool_ ? "true" : "false"; break;
        case Kind::Number: {
            char digits[40];
            if (number_ == std::floor(number_) && std::fabs(number_) < kLargestWhole) std::snprintf(digits, sizeof(digits), "%.0f", number_);
            else std::snprintf(digits, sizeof(digits), "%.6g", number_);
            out += digits;
            break;
        }
        case Kind::Text: writeText(text_, out); break;
        case Kind::Array: {
            out += '[';
            for (size_t k = 0; k < items_.size(); ++k) {
                if (k > 0) out += ',';
                items_[k].write(out);
            }
            out += ']';
            break;
        }
        case Kind::Object: {
            out += '{';
            for (size_t k = 0; k < fields_.size(); ++k) {
                if (k > 0) out += ',';
                writeText(fields_[k].first, out);
                out += ':';
                fields_[k].second.write(out);
            }
            out += '}';
            break;
        }
    }
}

std::string Json::dump() const {
    std::string out;
    write(out);
    return out;
}

bool Json::parse(const std::string& text, Json& out) {
    return Reader(text).whole(out);
}

} // namespace server
} // namespace smas
