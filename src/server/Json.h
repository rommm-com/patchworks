#ifndef SMAS_SERVER_JSON_H
#define SMAS_SERVER_JSON_H

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace smas {
namespace server {

// A JSON value: just what the level server's messages need. Objects keep the
// order their fields were added in.
class Json {
public:
    enum class Kind { Null, Bool, Number, Text, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool value) : kind_(Kind::Bool), bool_(value) {}
    Json(int value) : kind_(Kind::Number), number_(value) {}
    Json(size_t value) : kind_(Kind::Number), number_(static_cast<double>(value)) {}
    Json(double value) : kind_(Kind::Number), number_(value) {}
    Json(const char* value) : kind_(Kind::Text), text_(value) {}
    Json(std::string value) : kind_(Kind::Text), text_(std::move(value)) {}

    static Json array(std::vector<Json> items = {});
    static Json object(std::vector<std::pair<std::string, Json>> fields = {});

    Kind kind() const { return kind_; }
    bool isNull() const { return kind_ == Kind::Null; }
    bool isObject() const { return kind_ == Kind::Object; }
    bool isArray() const { return kind_ == Kind::Array; }
    bool isText() const { return kind_ == Kind::Text; }
    bool isNumber() const { return kind_ == Kind::Number; }

    bool asBool(bool fallback = false) const { return kind_ == Kind::Bool ? bool_ : fallback; }
    int asInt(int fallback = 0) const;
    double asNumber(double fallback = 0.0) const { return kind_ == Kind::Number ? number_ : fallback; }
    const std::string& text() const { return text_; }
    const std::vector<Json>& items() const { return items_; }
    const std::vector<std::pair<std::string, Json>>& fields() const { return fields_; }

    bool has(const std::string& key) const;
    // Field of an object; a null value when there is none.
    const Json& operator[](const std::string& key) const;

    Json& add(const std::string& key, Json value);
    Json& push(Json value);

    // On one line, as the transport needs it.
    std::string dump() const;

    // Reads a text completely; false for anything that is not JSON.
    static bool parse(const std::string& text, Json& out);

private:
    void write(std::string& out) const;

    Kind kind_ = Kind::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string text_;
    std::vector<Json> items_;
    std::vector<std::pair<std::string, Json>> fields_;
};

} // namespace server
} // namespace smas

#endif // SMAS_SERVER_JSON_H
