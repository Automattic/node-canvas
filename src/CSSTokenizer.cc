#include "CSSTokenizer.h"
#include <exception>
#include <utility>

Token::Token(Type type, std::string value) : type_(type), value_(std::move(value)) {}

Token::Token(Type type, double value) : type_(type), value_(value) {}

Token::Token(Type type) : type_(type), value_(std::string{}) {}

const std::string&
Token::getString() const {
  static const std::string empty;
  auto* str = std::get_if<std::string>(&value_);
  return str ? *str : empty;
}

double
Token::getNumber() const {
  auto* num = std::get_if<double>(&value_);
  return num ? *num : 0.0f;
}

CSSTokenizer::CSSTokenizer(std::string_view input) : input_(input) {}

std::string
CSSTokenizer::utf8Encode(uint32_t codepoint) {
  std::string result;

  if (codepoint < 0x80) {
    result += static_cast<char>(codepoint);
  } else if (codepoint < 0x800) {
    result += static_cast<char>((codepoint >> 6) | 0xc0);
    result += static_cast<char>((codepoint & 0x3f) | 0x80);
  } else if (codepoint < 0x10000) {
    result += static_cast<char>((codepoint >> 12) | 0xe0);
    result += static_cast<char>(((codepoint >> 6) & 0x3f) | 0x80);
    result += static_cast<char>((codepoint & 0x3f) | 0x80);
  } else {
    result += static_cast<char>((codepoint >> 18) | 0xf0);
    result += static_cast<char>(((codepoint >> 12) & 0x3f) | 0x80);
    result += static_cast<char>(((codepoint >> 6) & 0x3f) | 0x80);
    result += static_cast<char>((codepoint & 0x3f) | 0x80);
  }

  return result;
}

char
CSSTokenizer::peek() const {
  return position_ < input_.length() ? input_[position_] : '\0';
}

char
CSSTokenizer::advance() {
  return position_ < input_.length() ? input_[position_++] : '\0';
}

Token
CSSTokenizer::parseNumber() {
  enum class State {
    Start,
    AfterSign,
    Digits,
    AfterDecimal,
    AfterE,
    AfterESign,
    ExponentDigits
  };

  size_t start = position_;
  size_t ePosition = 0;
  State state = State::Start;
  bool valid = false;
  
  while (position_ < input_.length()) {
    char c = peek();
    uint8_t flags = charData[static_cast<uint8_t>(c)];

    switch (state) {
      case State::Start:
        if (flags & CharData::Sign) {
          position_++;
          state = State::AfterSign;
        } else if (flags & CharData::Digit) {
          position_++;
          state = State::Digits;
          valid = true;
        } else if (c == '.') {
          position_++;
          state = State::AfterDecimal;
        } else {
          goto done;
        }
        break;

      case State::AfterSign:
        if (flags & CharData::Digit) {
          position_++;
          state = State::Digits;
          valid = true;
        } else if (c == '.') {
          position_++;
          state = State::AfterDecimal;
        } else {
          goto done;
        }
        break;

      case State::Digits:
        if (flags & CharData::Digit) {
          position_++;
        } else if (c == '.') {
          position_++;
          state = State::AfterDecimal;
        } else if (c == 'e' || c == 'E') {
          ePosition = position_;
          position_++;
          state = State::AfterE;
          valid = false;
        } else {
          goto done;
        }
        break;

      case State::AfterDecimal:
        if (flags & CharData::Digit) {
          position_++;
          valid = true;
          state = State::Digits;
        } else {
          goto done;
        }
        break;

      case State::AfterE:
        if (flags & CharData::Sign) {
          position_++;
          state = State::AfterESign;
        } else if (flags & CharData::Digit) {
          position_++;
          valid = true;
          state = State::ExponentDigits;
        } else {
          position_ = ePosition;
          valid = true;
          goto done;
        }
        break;

      case State::AfterESign:
        if (flags & CharData::Digit) {
          position_++;
          valid = true;
          state = State::ExponentDigits;
        } else {
          position_ = ePosition;
          valid = true;
          goto done;
        }
        break;

      case State::ExponentDigits:
        if (flags & CharData::Digit) {
          position_++;
        } else {
          goto done;
        }
        break;
    }
  }

done:
  if (!valid) {
    position_ = start;
    return Token(Token::Type::Invalid);
  }

  std::string number_str(input_.substr(start, position_ - start));
  try {
    double value = std::stod(number_str);
    return Token(Token::Type::Number, value);
  } catch (std::exception&) {
    return Token(Token::Type::Invalid);
  }
}

// Note that identifiers are always lower-case. This helps us make easier/more
// efficient comparisons, but means that font-families specified as identifiers
// will be lower-cased. Since font selection isn't case sensitive, this
// shouldn't ever be a problem.
Token
CSSTokenizer::parseIdentifier() {
  std::string identifier;
  auto flags = CharData::Nmstart;
  auto start = position_;
  
  while (position_ < input_.length()) {
    char c = peek();
    
    if (c == '\\') {
      advance();
      if (!parseEscape(identifier)) {
        position_ = start;
        return Token(Token::Type::Invalid);
      }
      flags = CharData::Nmchar;
    } else if (charData[static_cast<uint8_t>(c)] & flags) {
      identifier += advance() + (c >= 'A' && c <= 'Z' ? 32 : 0);
      flags = CharData::Nmchar;
    } else {
      break;
    }
  }
  
  return Token(Token::Type::Identifier, identifier);
}

uint32_t
CSSTokenizer::parseUnicode() {
  uint32_t value = 0;
  size_t count = 0;
  
  while (position_ < input_.length() && count < 6) {
    char c = peek();
    uint32_t digit;
    
    if (c >= '0' && c <= '9') {
      digit = c - '0';
    } else if (c >= 'a' && c <= 'f') {
      digit = c - 'a' + 10;
    } else if (c >= 'A' && c <= 'F') {
      digit = c - 'A' + 10;
    } else {
      break;
    }
    
    value = value * 16 + digit;
    advance();
    count++;
  }
  
  // Optional whitespace after hex escape
  char c = peek();
  if (c == '\r') {
    advance();
    if (peek() == '\n') advance();
  } else if (isWhitespace(c)) {
    advance();
  }
  
  return value;
}

bool
CSSTokenizer::parseEscape(std::string& str) {
  char c = peek();
  auto flags = charData[static_cast<uint8_t>(c)];

  if (flags & CharData::Hex) {
    str += utf8Encode(parseUnicode());
    return true;
  } else if (!(flags & CharData::Newline) && !(flags & CharData::Hex)) {
    str += advance();
    return true;
  }

  return false;
}

Token
CSSTokenizer::parseString(char quote) {
  advance();
  std::string value;
  auto start = position_;
  
  while (position_ < input_.length()) {
    char c = peek();
    
    if (c == quote) {
      advance();
      return Token(Token::Type::QuotedString, value);
    } else if (c == '\\') {
      advance();
      c = peek();
      if (c == '\r') {
        advance();
        if (peek() == '\n') advance();
      } else if (isNewline(c)) {
        advance();
      } else {
        if (!parseEscape(value)) {
          position_ = start;
          return Token(Token::Type::Invalid);
        }
      }
    } else {
      value += advance();
    }
  }

  position_ = start;
  return Token(Token::Type::Invalid);
}

Token
CSSTokenizer::nextToken() {
  if (position_ >= input_.length()) {
    return Token(Token::Type::EndOfInput);
  }

  char c = peek();
  auto flags = charData[static_cast<uint8_t>(c)];

  if (isWhitespace(c)) {
    std::string whitespace;
    while (position_ < input_.length() && isWhitespace(peek())) {
      whitespace += advance();
    }
    return Token(Token::Type::Whitespace, whitespace);
  }

  if (flags & CharData::NumStart) {
    Token token = parseNumber();
    if (token.type() != Token::Type::Invalid) return token;
  }

  if (flags & CharData::Nmstart) {
    Token token = parseIdentifier();
    if (token.type() != Token::Type::Invalid) return token;
  }

  if (c == '"') {
    Token token = parseString('"');
    if (token.type() != Token::Type::Invalid) return token;
  }

  if (c == '\'') {
    Token token = parseString('\'');
    if (token.type() != Token::Type::Invalid) return token;
  }

  switch (advance()) {
    case '/': return Token(Token::Type::Slash);
    case ',': return Token(Token::Type::Comma);
    case '%': return Token(Token::Type::Percent);
    default: return Token(Token::Type::Invalid);
  }
}

