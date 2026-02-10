#pragma once

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace alfs::utils::mjson {

// Minimal JSON value type (object/array/string/int/bool/null).
//
// Why minimal?
// - The official ALFS input schema uses integers for vtime and most numeric fields.
// - Shipping a single-header parser avoids external dependencies in the judge.
// - We only implement what's needed for the project (no floats, no exponents).
struct Value {
  enum class Type { Null, Bool, Number, String, Array, Object };

  Type type{Type::Null};
  bool b{false};
  long long num{0};
  std::string str;
  std::vector<Value> arr;
  std::unordered_map<std::string, Value> obj;

  static Value make_null() { return Value(); }
  static Value make_bool(bool v) {
    Value x;
    x.type = Type::Bool;
    x.b = v;
    return x;
  }
  static Value make_number(long long v) {
    Value x;
    x.type = Type::Number;
    x.num = v;
    return x;
  }
  static Value make_string(std::string v) {
    Value x;
    x.type = Type::String;
    x.str = std::move(v);
    return x;
  }
  static Value make_array(std::vector<Value> v) {
    Value x;
    x.type = Type::Array;
    x.arr = std::move(v);
    return x;
  }
  static Value make_object(std::unordered_map<std::string, Value> v) {
    Value x;
    x.type = Type::Object;
    x.obj = std::move(v);
    return x;
  }

  bool is_null() const { return type == Type::Null; }
  bool is_bool() const { return type == Type::Bool; }
  bool is_number() const { return type == Type::Number; }
  bool is_string() const { return type == Type::String; }
  bool is_array() const { return type == Type::Array; }
  bool is_object() const { return type == Type::Object; }
};

class Parser {
 public:
  explicit Parser(const std::string& in) : s_(in) {}

  Value parse_value() {
    skip_ws();
    if (i_ >= s_.size()) error("unexpected EOF");

    const char c = s_[i_];
    if (c == 'n') {
      if (match("null")) return Value::make_null();
      error("expected null");
    }
    if (c == 't') {
      if (match("true")) return Value::make_bool(true);
      error("expected true");
    }
    if (c == 'f') {
      if (match("false")) return Value::make_bool(false);
      error("expected false");
    }
    if (c == '"') return Value::make_string(parse_string());
    if (c == '{') return parse_object();
    if (c == '[') return parse_array();
    if (c == '-' || (c >= '0' && c <= '9')) return Value::make_number(parse_number());

    error(std::string("unexpected char '") + c + "'");
  }

  void skip_ws() {
    while (i_ < s_.size() && static_cast<unsigned char>(s_[i_]) <= 0x20) i_++;
  }

  size_t pos() const { return i_; }

 private:
  const std::string& s_;
  size_t i_{0};

  [[noreturn]] void error(const std::string& msg) const {
    throw std::runtime_error("JSON parse error at pos " + std::to_string(i_) + ": " + msg);
  }

  bool match(const char* kw) {
    size_t j = 0;
    while (kw[j] && i_ + j < s_.size() && s_[i_ + j] == kw[j]) j++;
    if (!kw[j]) {
      i_ += j;
      return true;
    }
    return false;
  }

  std::string parse_string() {
    if (s_[i_] != '"') error("expected string");
    i_++;  // skip '"'

    std::string out;
    while (i_ < s_.size()) {
      const char c = s_[i_++];
      if (c == '"') return out;

      if (c == '\\') {
        if (i_ >= s_.size()) error("bad escape");
        const char e = s_[i_++];
        switch (e) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case 'u': {
            // Minimal \uXXXX handling (ASCII only). Non-ASCII becomes '?'.
            if (i_ + 4 > s_.size()) error("bad unicode escape");
            unsigned code = 0;
            for (int k = 0; k < 4; k++) {
              const char h = s_[i_++];
              code <<= 4;
              if (h >= '0' && h <= '9')
                code |= (h - '0');
              else if (h >= 'a' && h <= 'f')
                code |= (h - 'a' + 10);
              else if (h >= 'A' && h <= 'F')
                code |= (h - 'A' + 10);
              else
                error("bad hex in unicode escape");
            }
            out.push_back(code <= 0x7F ? static_cast<char>(code) : '?');
            break;
          }
          default: error("unknown escape");
        }
        continue;
      }

      out.push_back(c);
    }
    error("unterminated string");
  }

  long long parse_number() {
    const size_t start = i_;

    if (s_[i_] == '-') i_++;
    if (i_ >= s_.size()) error("bad number");

    if (s_[i_] == '0') {
      i_++;
    } else {
      if (!(s_[i_] >= '1' && s_[i_] <= '9')) error("bad number");
      while (i_ < s_.size() && (s_[i_] >= '0' && s_[i_] <= '9')) i_++;
    }

    // NOTE: we intentionally ignore fractional/exponent parts.
    return std::stoll(s_.substr(start, i_ - start));
  }

  Value parse_array() {
    if (s_[i_] != '[') error("expected array");
    i_++;
    skip_ws();

    std::vector<Value> items;
    if (i_ < s_.size() && s_[i_] == ']') {
      i_++;
      return Value::make_array(std::move(items));
    }

    while (true) {
      items.push_back(parse_value());
      skip_ws();
      if (i_ >= s_.size()) error("unterminated array");
      if (s_[i_] == ',') {
        i_++;
        continue;
      }
      if (s_[i_] == ']') {
        i_++;
        break;
      }
      error("expected ',' or ']'");
    }

    return Value::make_array(std::move(items));
  }

  Value parse_object() {
    if (s_[i_] != '{') error("expected object");
    i_++;
    skip_ws();

    std::unordered_map<std::string, Value> m;
    if (i_ < s_.size() && s_[i_] == '}') {
      i_++;
      return Value::make_object(std::move(m));
    }

    while (true) {
      skip_ws();
      if (i_ >= s_.size() || s_[i_] != '"') error("expected object key");

      std::string key = parse_string();
      skip_ws();

      if (i_ >= s_.size() || s_[i_] != ':') error("expected ':'");
      i_++;

      Value val = parse_value();
      m.emplace(std::move(key), std::move(val));

      skip_ws();
      if (i_ >= s_.size()) error("unterminated object");
      if (s_[i_] == ',') {
        i_++;
        continue;
      }
      if (s_[i_] == '}') {
        i_++;
        break;
      }
      error("expected ',' or '}'");
    }

    return Value::make_object(std::move(m));
  }
};

inline Value parse(const std::string& s) {
  Parser p(s);
  Value v = p.parse_value();
  p.skip_ws();

  // Allow trailing whitespace.
  for (size_t k = p.pos(); k < s.size(); k++) {
    if (static_cast<unsigned char>(s[k]) > 0x20) {
      throw std::runtime_error("JSON parse error: trailing non-ws");
    }
  }
  return v;
}

// ---------- tiny helpers ----------

inline const Value* obj_get(const Value& v, const std::string& key) {
  if (!v.is_object()) return nullptr;
  auto it = v.obj.find(key);
  if (it == v.obj.end()) return nullptr;
  return &it->second;
}

inline bool has_key(const Value& v, const std::string& key) {
  return obj_get(v, key) != nullptr;
}

inline std::string get_string(const Value& v, const std::string& key, const std::string& def = "") {
  const Value* p = obj_get(v, key);
  if (!p || !p->is_string()) return def;
  return p->str;
}

inline long long get_int(const Value& v, const std::string& key, long long def = 0) {
  const Value* p = obj_get(v, key);
  if (!p || !p->is_number()) return def;
  return p->num;
}

inline const Value* get_value(const Value& v, const std::string& key) {
  return obj_get(v, key);
}

inline std::string escape_string(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);

  for (char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buf[7];
          std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
          out += buf;
        } else {
          out.push_back(c);
        }
    }
  }
  return out;
}

// Extracts the next JSON object from a streaming buffer.
//
// The server sends "one JSON per message", but in practice a TCP/UDS stream
// can merge or split messages arbitrarily. Brace-matching is a simple and
// deterministic way to recover complete JSON objects.
inline bool extract_one_json_object(std::string& buf, std::string& out) {
  // Trim leading whitespace.
  size_t start = 0;
  while (start < buf.size() && static_cast<unsigned char>(buf[start]) <= 0x20) start++;
  if (start > 0) buf.erase(0, start);
  if (buf.empty()) return false;

  // Find first '{'.
  size_t i = 0;
  while (i < buf.size() && static_cast<unsigned char>(buf[i]) <= 0x20) i++;
  if (i >= buf.size()) return false;
  if (buf[i] != '{') {
    const size_t nxt = buf.find('{', i);
    if (nxt == std::string::npos) {
      buf.clear();
      return false;
    }
    buf.erase(0, nxt);
  }

  int depth = 0;
  bool in_str = false;
  bool esc = false;

  for (size_t k = 0; k < buf.size(); k++) {
    const char c = buf[k];

    if (in_str) {
      if (esc) {
        esc = false;
        continue;
      }
      if (c == '\\') {
        esc = true;
        continue;
      }
      if (c == '"') {
        in_str = false;
        continue;
      }
      continue;
    }

    if (c == '"') {
      in_str = true;
      continue;
    }
    if (c == '{') {
      depth++;
      continue;
    }
    if (c == '}') {
      depth--;
      if (depth == 0) {
        out = buf.substr(0, k + 1);
        buf.erase(0, k + 1);
        return true;
      }
    }
  }

  return false;
}

inline uint64_t mask_all(int cpuCount) {
  if (cpuCount <= 0) return 0ULL;
  if (cpuCount >= 64) return ~0ULL;
  return (1ULL << static_cast<unsigned>(cpuCount)) - 1ULL;
}

inline uint64_t cpumask_from_json_array(const Value& v, int cpuCount) {
  if (!v.is_array()) return mask_all(cpuCount);

  uint64_t m = 0;
  for (const auto& it : v.arr) {
    if (!it.is_number()) continue;
    const long long c = it.num;
    if (c >= 0 && c < 64) m |= (1ULL << static_cast<unsigned>(c));
  }

  // If empty mask was provided, keep it empty.
  return m;
}

}  // namespace alfs::utils::mjson
