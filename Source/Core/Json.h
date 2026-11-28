// Json.h: small, dependency-free JSON DOM (RFC 8259) used by Settings.
//
// Objects preserve insertion order, so saved files stay readable and diffable.
// The parser has a nesting limit and reports errors with line/column.

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Gfx
{
    class JsonValue
    {
    public:
        using Array  = std::vector<JsonValue>;
        using Object = std::vector<std::pair<std::string, JsonValue>>;
        enum class Type { Null, Bool, Number, String, Array, Object };

        JsonValue() noexcept = default;
        JsonValue(std::nullptr_t) noexcept {}
        JsonValue(bool v) : m_value(v) {}
        JsonValue(double v) : m_value(v) {}
        JsonValue(int v) : m_value(static_cast<double>(v)) {}
        JsonValue(unsigned v) : m_value(static_cast<double>(v)) {}
        JsonValue(float v) : m_value(static_cast<double>(v)) {}
        JsonValue(std::string v) : m_value(std::move(v)) {}
        JsonValue(std::string_view v) : m_value(std::string(v)) {}
        JsonValue(const char* v) : m_value(std::string(v)) {}
        JsonValue(Array v) : m_value(std::move(v)) {}
        JsonValue(Object v) : m_value(std::move(v)) {}

        [[nodiscard]] static JsonValue MakeObject() { return JsonValue(Object{}); }
        [[nodiscard]] static JsonValue MakeArray() { return JsonValue(Array{}); }

        [[nodiscard]] Type GetType() const noexcept { return static_cast<Type>(m_value.index()); }
        [[nodiscard]] bool IsNull() const noexcept   { return GetType() == Type::Null; }
        [[nodiscard]] bool IsBool() const noexcept   { return GetType() == Type::Bool; }
        [[nodiscard]] bool IsNumber() const noexcept { return GetType() == Type::Number; }
        [[nodiscard]] bool IsString() const noexcept { return GetType() == Type::String; }
        [[nodiscard]] bool IsArray() const noexcept  { return GetType() == Type::Array; }
        [[nodiscard]] bool IsObject() const noexcept { return GetType() == Type::Object; }

        // Typed accessors return nullopt/nullptr on type mismatch: no exceptions.
        [[nodiscard]] std::optional<bool> GetBool() const noexcept;
        [[nodiscard]] std::optional<double> GetNumber() const noexcept;
        [[nodiscard]] const std::string* GetString() const noexcept;
        [[nodiscard]] const Array* GetArray() const noexcept;
        [[nodiscard]] const Object* GetObject() const noexcept;
        [[nodiscard]] Array* GetArray() noexcept;
        [[nodiscard]] Object* GetObject() noexcept;

        // Object member lookup; nullptr if missing or not an object.
        [[nodiscard]] const JsonValue* Find(std::string_view key) const noexcept;
        // Inserts or replaces a member (converts a null value into an object first).
        JsonValue& Set(std::string_view key, JsonValue value);
        // Appends to an array (converts a null value into an array first).
        JsonValue& Push(JsonValue value);

        [[nodiscard]] std::string Serialize(int indent = 2) const;

        struct ParseError
        {
            std::string Message;
            std::size_t Line = 0, Column = 0;
        };
        [[nodiscard]] static std::optional<JsonValue> Parse(std::string_view text, ParseError* error = nullptr);

    private:
        void SerializeTo(std::string& out, int indent, int depth) const;

        std::variant<std::nullptr_t, bool, double, std::string, Array, Object> m_value{ nullptr };
    };
}
