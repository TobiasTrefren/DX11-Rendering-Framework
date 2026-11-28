#include "Json.h"

#include <cmath>
#include <cstdlib>
#include <format>

namespace Gfx
{
std::optional<bool> JsonValue::GetBool() const noexcept
{
    if (const bool* v = std::get_if<bool>(&m_value)) return *v;
    return std::nullopt;
}
std::optional<double> JsonValue::GetNumber() const noexcept
{
    if (const double* v = std::get_if<double>(&m_value)) return *v;
    return std::nullopt;
}
const std::string* JsonValue::GetString() const noexcept { return std::get_if<std::string>(&m_value); }
const JsonValue::Array* JsonValue::GetArray() const noexcept { return std::get_if<Array>(&m_value); }
const JsonValue::Object* JsonValue::GetObject() const noexcept { return std::get_if<Object>(&m_value); }
JsonValue::Array* JsonValue::GetArray() noexcept { return std::get_if<Array>(&m_value); }
JsonValue::Object* JsonValue::GetObject() noexcept { return std::get_if<Object>(&m_value); }

const JsonValue* JsonValue::Find(std::string_view key) const noexcept
{
    if (const Object* obj = GetObject())
        for (const auto& [k, v] : *obj)
            if (k == key)
                return &v;
    return nullptr;
}

JsonValue& JsonValue::Set(std::string_view key, JsonValue value)
{
    if (IsNull())
        m_value = Object{};
    Object& obj = std::get<Object>(m_value);
    for (auto& [k, v] : obj)
        if (k == key)
            return v = std::move(value);
    obj.emplace_back(std::string(key), std::move(value));
    return obj.back().second;
}

JsonValue& JsonValue::Push(JsonValue value)
{
    if (IsNull())
        m_value = Array{};
    Array& arr = std::get<Array>(m_value);
    arr.push_back(std::move(value));
    return arr.back();
}

// ---- Serialization ------------------------------------------------------

namespace
{
    void EscapeString(std::string& out, std::string_view s)
    {
        out += '"';
        for (const char ch : s)
        {
            const auto c = static_cast<unsigned char>(ch);
            switch (c)
            {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) out += std::format("\\u{:04x}", c);
                else          out += ch; // UTF-8 passes through unchanged
            }
        }
        out += '"';
    }

    void NewLine(std::string& out, int indent, int depth)
    {
        if (indent <= 0) return;
        out += '\n';
        out.append(static_cast<std::size_t>(indent * depth), ' ');
    }
}

void JsonValue::SerializeTo(std::string& out, int indent, int depth) const
{
    switch (GetType())
    {
    case Type::Null:   out += "null"; break;
    case Type::Bool:   out += std::get<bool>(m_value) ? "true" : "false"; break;
    case Type::Number:
    {
        const double d = std::get<double>(m_value);
        // JSON has no NaN/Inf; write null rather than producing an invalid file.
        out += std::isfinite(d) ? std::format("{}", d) : "null";
        break;
    }
    case Type::String: EscapeString(out, std::get<std::string>(m_value)); break;
    case Type::Array:
    {
        const Array& arr = std::get<Array>(m_value);
        out += '[';
        for (std::size_t i = 0; i < arr.size(); ++i)
        {
            if (i) out += ',';
            NewLine(out, indent, depth + 1);
            arr[i].SerializeTo(out, indent, depth + 1);
        }
        if (!arr.empty()) NewLine(out, indent, depth);
        out += ']';
        break;
    }
    case Type::Object:
    {
        const Object& obj = std::get<Object>(m_value);
        out += '{';
        for (std::size_t i = 0; i < obj.size(); ++i)
        {
            if (i) out += ',';
            NewLine(out, indent, depth + 1);
            EscapeString(out, obj[i].first);
            out += indent > 0 ? ": " : ":";
            obj[i].second.SerializeTo(out, indent, depth + 1);
        }
        if (!obj.empty()) NewLine(out, indent, depth);
        out += '}';
        break;
    }
    }
}

std::string JsonValue::Serialize(int indent) const
{
    std::string out;
    SerializeTo(out, indent, 0);
    if (indent > 0) out += '\n';
    return out;
}

// ---- Parsing --------------------------------------------------------------

namespace
{
    class Parser
    {
    public:
        explicit Parser(std::string_view text) noexcept : m_text(text) {}

        std::optional<JsonValue> Run(JsonValue::ParseError* error)
        {
            SkipWhitespace();
            std::optional<JsonValue> v = ParseValue(0);
            if (v)
            {
                SkipWhitespace();
                if (m_pos != m_text.size()) { Fail("unexpected trailing characters"); v.reset(); }
            }
            if (!v && error)
            {
                *error = { m_error, 1, 1 };
                for (std::size_t i = 0; i < m_errorPos && i < m_text.size(); ++i)
                {
                    if (m_text[i] == '\n') { ++error->Line; error->Column = 1; }
                    else ++error->Column;
                }
            }
            return v;
        }

    private:
        static constexpr int kMaxDepth = 64;

        void Fail(std::string_view msg)
        {
            if (m_error.empty()) { m_error = msg; m_errorPos = m_pos; }
        }
        [[nodiscard]] bool AtEnd() const noexcept { return m_pos >= m_text.size(); }
        [[nodiscard]] char Peek() const noexcept { return AtEnd() ? '\0' : m_text[m_pos]; }

        void SkipWhitespace() noexcept
        {
            while (!AtEnd() && (Peek() == ' ' || Peek() == '\t' || Peek() == '\n' || Peek() == '\r'))
                ++m_pos;
        }

        bool Consume(std::string_view literal) noexcept
        {
            if (m_text.substr(m_pos, literal.size()) != literal) return false;
            m_pos += literal.size();
            return true;
        }

        std::optional<JsonValue> ParseValue(int depth)
        {
            if (depth > kMaxDepth) { Fail("nesting too deep"); return std::nullopt; }
            switch (Peek())
            {
            case '{': return ParseObject(depth);
            case '[': return ParseArray(depth);
            case '"': { auto s = ParseString(); if (!s) return std::nullopt; return JsonValue(std::move(*s)); }
            case 't': if (Consume("true"))  return JsonValue(true);  break;
            case 'f': if (Consume("false")) return JsonValue(false); break;
            case 'n': if (Consume("null"))  return JsonValue(nullptr); break;
            default:
                if (Peek() == '-' || (Peek() >= '0' && Peek() <= '9')) return ParseNumber();
                break;
            }
            Fail(AtEnd() ? "unexpected end of input" : "unexpected character");
            return std::nullopt;
        }

        std::optional<JsonValue> ParseObject(int depth)
        {
            ++m_pos; // '{'
            JsonValue obj = JsonValue::MakeObject();
            SkipWhitespace();
            if (Peek() == '}') { ++m_pos; return obj; }
            for (;;)
            {
                SkipWhitespace();
                if (Peek() != '"') { Fail("expected string key"); return std::nullopt; }
                std::optional<std::string> key = ParseString();
                if (!key) return std::nullopt;
                SkipWhitespace();
                if (Peek() != ':') { Fail("expected ':'"); return std::nullopt; }
                ++m_pos;
                SkipWhitespace();
                std::optional<JsonValue> v = ParseValue(depth + 1);
                if (!v) return std::nullopt;
                obj.Set(*key, std::move(*v)); // duplicate keys: last one wins
                SkipWhitespace();
                if (Peek() == ',') { ++m_pos; continue; }
                if (Peek() == '}') { ++m_pos; return obj; }
                Fail("expected ',' or '}'");
                return std::nullopt;
            }
        }

        std::optional<JsonValue> ParseArray(int depth)
        {
            ++m_pos; // '['
            JsonValue arr = JsonValue::MakeArray();
            SkipWhitespace();
            if (Peek() == ']') { ++m_pos; return arr; }
            for (;;)
            {
                SkipWhitespace();
                std::optional<JsonValue> v = ParseValue(depth + 1);
                if (!v) return std::nullopt;
                arr.Push(std::move(*v));
                SkipWhitespace();
                if (Peek() == ',') { ++m_pos; continue; }
                if (Peek() == ']') { ++m_pos; return arr; }
                Fail("expected ',' or ']'");
                return std::nullopt;
            }
        }

        std::optional<JsonValue> ParseNumber()
        {
            const std::size_t start = m_pos;
            auto digits = [&] { std::size_t n = 0; while (Peek() >= '0' && Peek() <= '9') { ++m_pos; ++n; } return n; };
            if (Peek() == '-') ++m_pos;
            if (Peek() == '0') ++m_pos;
            else if (digits() == 0) { Fail("invalid number"); return std::nullopt; }
            if (Peek() == '.') { ++m_pos; if (digits() == 0) { Fail("invalid fraction"); return std::nullopt; } }
            if (Peek() == 'e' || Peek() == 'E')
            {
                ++m_pos;
                if (Peek() == '+' || Peek() == '-') ++m_pos;
                if (digits() == 0) { Fail("invalid exponent"); return std::nullopt; }
            }
            // strtod needs a terminated buffer; the token was validated above.
            const std::string token(m_text.substr(start, m_pos - start));
            const double value = std::strtod(token.c_str(), nullptr);
            if (!std::isfinite(value)) { Fail("number out of range"); return std::nullopt; }
            return JsonValue(value);
        }

        static void AppendUtf8(std::string& out, std::uint32_t cp)
        {
            if (cp < 0x80) out += static_cast<char>(cp);
            else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
            else if (cp < 0x10000)
            {
                out += static_cast<char>(0xE0 | (cp >> 12));
                out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
            else
            {
                out += static_cast<char>(0xF0 | (cp >> 18));
                out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
        }

        std::optional<std::uint32_t> ParseHex4()
        {
            if (m_pos + 4 > m_text.size()) { Fail("truncated \\u escape"); return std::nullopt; }
            std::uint32_t v = 0;
            for (int i = 0; i < 4; ++i)
            {
                const char c = m_text[m_pos++];
                v <<= 4;
                if (c >= '0' && c <= '9') v |= static_cast<std::uint32_t>(c - '0');
                else if (c >= 'a' && c <= 'f') v |= static_cast<std::uint32_t>(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') v |= static_cast<std::uint32_t>(c - 'A' + 10);
                else { Fail("invalid \\u escape"); return std::nullopt; }
            }
            return v;
        }

        std::optional<std::string> ParseString()
        {
            ++m_pos; // opening quote
            std::string out;
            for (;;)
            {
                if (AtEnd()) { Fail("unterminated string"); return std::nullopt; }
                const char c = m_text[m_pos++];
                if (c == '"') return out;
                if (static_cast<unsigned char>(c) < 0x20) { Fail("control character in string"); return std::nullopt; }
                if (c != '\\') { out += c; continue; }
                if (AtEnd()) { Fail("unterminated escape"); return std::nullopt; }
                switch (const char e = m_text[m_pos++])
                {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u':
                {
                    std::optional<std::uint32_t> cp = ParseHex4();
                    if (!cp) return std::nullopt;
                    if (*cp >= 0xD800 && *cp <= 0xDBFF) // high surrogate: expect a low one
                    {
                        if (!Consume("\\u")) { Fail("unpaired surrogate"); return std::nullopt; }
                        std::optional<std::uint32_t> lo = ParseHex4();
                        if (!lo || *lo < 0xDC00 || *lo > 0xDFFF) { Fail("invalid surrogate pair"); return std::nullopt; }
                        *cp = 0x10000 + ((*cp - 0xD800) << 10) + (*lo - 0xDC00);
                    }
                    else if (*cp >= 0xDC00 && *cp <= 0xDFFF) { Fail("unpaired surrogate"); return std::nullopt; }
                    AppendUtf8(out, *cp);
                    break;
                }
                default:
                    (void)e;
                    Fail("invalid escape");
                    return std::nullopt;
                }
            }
        }

        std::string_view m_text;
        std::size_t m_pos = 0;
        std::string m_error;
        std::size_t m_errorPos = 0;
    };
}

std::optional<JsonValue> JsonValue::Parse(std::string_view text, ParseError* error)
{
    // Tolerate a UTF-8 BOM written by some editors.
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        text.remove_prefix(3);
    return Parser(text).Run(error);
}
}
