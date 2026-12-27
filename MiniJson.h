#pragma once
#include <string>
#include <vector>
#include <map>
#include <cstdint>

namespace minijson {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Value> array;
    std::map<std::string, Value> object;

    bool IsObject() const { return type == Type::Object; }
    bool IsArray() const { return type == Type::Array; }
    bool IsString() const { return type == Type::String; }
    bool IsNumber() const { return type == Type::Number; }

    const Value* Find(const char* key) const
    {
        if (type != Type::Object)
            return nullptr;
        auto it = object.find(key);
        return it == object.end() ? nullptr : &it->second;
    }
};

class Parser {
public:
    explicit Parser(const std::string& text) : s_(text) {}

    bool Parse(Value& out)
    {
        SkipWs();
        if (!ParseValue(out, 0))
            return false;
        SkipWs();
        return pos_ == s_.size();
    }

private:
    const std::string& s_;
    size_t pos_ = 0;

    void SkipWs()
    {
        while (pos_ < s_.size())
        {
            char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                ++pos_;
            else
                break;
        }
    }

    bool Consume(const char* literal)
    {
        size_t n = 0;
        while (literal[n] != '\0')
            ++n;
        if (s_.compare(pos_, n, literal) != 0)
            return false;
        pos_ += n;
        return true;
    }

    static void AppendUtf8(std::string& out, uint32_t cp)
    {
        if (cp <= 0x7F)
        {
            out.push_back(static_cast<char>(cp));
        }
        else if (cp <= 0x7FF)
        {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else if (cp <= 0xFFFF)
        {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool ParseHex4(uint32_t& out)
    {
        if (pos_ + 4 > s_.size())
            return false;
        out = 0;
        for (int i = 0; i < 4; ++i)
        {
            char c = s_[pos_++];
            out <<= 4;
            if (c >= '0' && c <= '9')
                out |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f')
                out |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F')
                out |= static_cast<uint32_t>(c - 'A' + 10);
            else
                return false;
        }
        return true;
    }

    bool ParseString(std::string& out)
    {
        if (pos_ >= s_.size() || s_[pos_] != '"')
            return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size())
        {
            char c = s_[pos_++];
            if (c == '"')
                return true;
            if (c != '\\')
            {
                out.push_back(c);
                continue;
            }
            if (pos_ >= s_.size())
                return false;
            char esc = s_[pos_++];
            switch (esc)
            {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u':
            {
                uint32_t cp = 0;
                if (!ParseHex4(cp))
                    return false;
                if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 2 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u')
                {
                    pos_ += 2;
                    uint32_t low = 0;
                    if (!ParseHex4(low))
                        return false;
                    if (low >= 0xDC00 && low <= 0xDFFF)
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    else
                        cp = 0xFFFD;
                }
                AppendUtf8(out, cp);
                break;
            }
            default:
                return false;
            }
        }
        return false;
    }

    bool ParseNumber(double& out)
    {
        size_t start = pos_;
        bool neg = false;
        if (pos_ < s_.size() && s_[pos_] == '-')
        {
            neg = true;
            ++pos_;
        }
        if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9')
            return false;
        double value = 0.0;
        while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9')
            value = value * 10.0 + (s_[pos_++] - '0');
        if (pos_ < s_.size() && s_[pos_] == '.')
        {
            ++pos_;
            double scale = 0.1;
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9')
                return false;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9')
            {
                value += (s_[pos_++] - '0') * scale;
                scale *= 0.1;
            }
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E'))
        {
            ++pos_;
            bool exp_neg = false;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-'))
            {
                exp_neg = s_[pos_] == '-';
                ++pos_;
            }
            if (pos_ >= s_.size() || s_[pos_] < '0' || s_[pos_] > '9')
                return false;
            int exp = 0;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9')
            {
                if (exp < 1000)
                    exp = exp * 10 + (s_[pos_] - '0');
                ++pos_;
            }
            double factor = 1.0;
            for (int i = 0; i < exp; ++i)
                factor *= 10.0;
            if (exp_neg)
                value /= factor;
            else
                value *= factor;
        }
        (void)start;
        out = neg ? -value : value;
        return true;
    }

    bool ParseValue(Value& out, int depth)
    {
        if (depth > 64 || pos_ >= s_.size())
            return false;
        char c = s_[pos_];
        if (c == '{')
        {
            ++pos_;
            out = Value();
            out.type = Value::Type::Object;
            SkipWs();
            if (pos_ < s_.size() && s_[pos_] == '}')
            {
                ++pos_;
                return true;
            }
            while (true)
            {
                SkipWs();
                std::string key;
                if (!ParseString(key))
                    return false;
                SkipWs();
                if (pos_ >= s_.size() || s_[pos_] != ':')
                    return false;
                ++pos_;
                SkipWs();
                Value child;
                if (!ParseValue(child, depth + 1))
                    return false;
                out.object[key] = std::move(child);
                SkipWs();
                if (pos_ >= s_.size())
                    return false;
                if (s_[pos_] == ',')
                {
                    ++pos_;
                    continue;
                }
                if (s_[pos_] == '}')
                {
                    ++pos_;
                    return true;
                }
                return false;
            }
        }
        if (c == '[')
        {
            ++pos_;
            out = Value();
            out.type = Value::Type::Array;
            SkipWs();
            if (pos_ < s_.size() && s_[pos_] == ']')
            {
                ++pos_;
                return true;
            }
            while (true)
            {
                SkipWs();
                Value child;
                if (!ParseValue(child, depth + 1))
                    return false;
                out.array.push_back(std::move(child));
                SkipWs();
                if (pos_ >= s_.size())
                    return false;
                if (s_[pos_] == ',')
                {
                    ++pos_;
                    continue;
                }
                if (s_[pos_] == ']')
                {
                    ++pos_;
                    return true;
                }
                return false;
            }
        }
        if (c == '"')
        {
            out = Value();
            out.type = Value::Type::String;
            return ParseString(out.string);
        }
        if (c == 't')
        {
            if (!Consume("true"))
                return false;
            out = Value();
            out.type = Value::Type::Bool;
            out.boolean = true;
            return true;
        }
        if (c == 'f')
        {
            if (!Consume("false"))
                return false;
            out = Value();
            out.type = Value::Type::Bool;
            out.boolean = false;
            return true;
        }
        if (c == 'n')
        {
            if (!Consume("null"))
                return false;
            out = Value();
            return true;
        }
        out = Value();
        out.type = Value::Type::Number;
        return ParseNumber(out.number);
    }
};

inline bool Parse(const std::string& text, Value& out)
{
    Parser parser(text);
    return parser.Parse(out);
}

} // namespace minijson
