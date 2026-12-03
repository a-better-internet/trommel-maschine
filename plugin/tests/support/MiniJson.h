#pragma once
// Minimal JSON reader for the test suite (golden reference files). Not used by the plugin.
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace minijson {

struct Value {
    enum class Type { null, boolean, number, string, array, object } type = Type::null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Value> a;
    std::map<std::string, Value> o;

    bool isNull() const { return type == Type::null; }
    bool has (const std::string& k) const { return type == Type::object && o.count (k) > 0; }
    const Value& operator[] (const std::string& k) const
    {
        auto it = o.find (k);
        if (type != Type::object || it == o.end()) throw std::runtime_error ("json: missing key " + k);
        return it->second;
    }
    const Value& operator[] (size_t i) const { return a.at (i); }
    size_t size() const { return type == Type::array ? a.size() : o.size(); }
    double num() const { if (type != Type::number) throw std::runtime_error ("json: not a number"); return n; }
    int integer() const { return (int) std::lround (num()); }
    const std::string& str() const { if (type != Type::string) throw std::runtime_error ("json: not a string"); return s; }
    bool boolean() const { if (type != Type::boolean) throw std::runtime_error ("json: not a bool"); return b; }
    double numOr (const std::string& k, double d) const { return has (k) ? (*this)[k].num() : d; }
};

class Parser {
public:
    explicit Parser (const std::string& text) : t (text) {}
    Value parse() { Value v = value(); ws(); if (i != t.size()) fail ("trailing data"); return v; }

private:
    const std::string& t;
    size_t i = 0;

    [[noreturn]] void fail (const char* what) { throw std::runtime_error (std::string ("json: ") + what + " at " + std::to_string (i)); }
    void ws() { while (i < t.size() && (t[i] == ' ' || t[i] == '\n' || t[i] == '\r' || t[i] == '\t')) ++i; }
    bool lit (const char* w) { size_t n = std::char_traits<char>::length (w); if (t.compare (i, n, w) == 0) { i += n; return true; } return false; }

    Value value()
    {
        ws();
        if (i >= t.size()) fail ("unexpected end");
        Value v;
        char c = t[i];
        if (c == '{') {
            v.type = Value::Type::object; ++i; ws();
            if (t[i] == '}') { ++i; return v; }
            for (;;) {
                ws(); std::string k = string(); ws();
                if (t[i++] != ':') fail ("expected :");
                v.o.emplace (std::move (k), value()); ws();
                if (t[i] == ',') { ++i; continue; }
                if (t[i] == '}') { ++i; return v; }
                fail ("expected , or }");
            }
        }
        if (c == '[') {
            v.type = Value::Type::array; ++i; ws();
            if (t[i] == ']') { ++i; return v; }
            for (;;) {
                v.a.push_back (value()); ws();
                if (t[i] == ',') { ++i; continue; }
                if (t[i] == ']') { ++i; return v; }
                fail ("expected , or ]");
            }
        }
        if (c == '"') { v.type = Value::Type::string; v.s = string(); return v; }
        if (lit ("true")) { v.type = Value::Type::boolean; v.b = true; return v; }
        if (lit ("false")) { v.type = Value::Type::boolean; v.b = false; return v; }
        if (lit ("null")) return v;
        // number: strtod gives the correctly rounded double, same as JSON.parse
        const char* begin = t.c_str() + i;
        char* end = nullptr;
        v.n = std::strtod (begin, &end);
        if (end == begin) fail ("bad value");
        v.type = Value::Type::number;
        i += (size_t) (end - begin);
        return v;
    }

    std::string string()
    {
        if (t[i] != '"') fail ("expected string");
        ++i;
        std::string out;
        while (i < t.size() && t[i] != '"') {
            char c = t[i++];
            if (c != '\\') { out += c; continue; }
            char e = t[i++];
            switch (e) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {
                    unsigned cp = (unsigned) std::stoul (t.substr (i, 4), nullptr, 16); i += 4;
                    if (cp >= 0xD800 && cp < 0xDC00 && t.compare (i, 2, "\\u") == 0) {
                        unsigned lo = (unsigned) std::stoul (t.substr (i + 2, 4), nullptr, 16); i += 6;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    if (cp < 0x80) out += (char) cp;
                    else if (cp < 0x800) { out += (char) (0xC0 | (cp >> 6)); out += (char) (0x80 | (cp & 0x3F)); }
                    else if (cp < 0x10000) { out += (char) (0xE0 | (cp >> 12)); out += (char) (0x80 | ((cp >> 6) & 0x3F)); out += (char) (0x80 | (cp & 0x3F)); }
                    else { out += (char) (0xF0 | (cp >> 18)); out += (char) (0x80 | ((cp >> 12) & 0x3F)); out += (char) (0x80 | ((cp >> 6) & 0x3F)); out += (char) (0x80 | (cp & 0x3F)); }
                    break;
                }
                default: out += e;
            }
        }
        ++i;
        return out;
    }
};

inline Value parseFile (const std::string& path)
{
    std::ifstream f (path, std::ios::binary);
    if (! f) throw std::runtime_error ("cannot open " + path);
    std::stringstream ss; ss << f.rdbuf();
    std::string text = ss.str();
    return Parser (text).parse();
}

} // namespace minijson
