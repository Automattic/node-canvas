#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

#include "CharData.h"

class Token {
  public:
    enum class Type {
      Invalid,
      Number,
      Percent,
      Identifier,
      Slash,
      Comma,
      QuotedString,
      Whitespace,
      EndOfInput
    };

    Token(Type type, std::string value);
    Token(Type type, double value);
    Token(Type type);

    Type type() const { return type_; }

    const std::string& getString() const;
    double getNumber() const;

  private:
    Type type_;
    std::variant<std::string, double> value_;
};

class CSSTokenizer {
  public:
    CSSTokenizer(std::string_view input);
    Token nextToken();

  private:
    std::string_view input_;
    size_t position_{0};

    // Util
    std::string utf8Encode(uint32_t codepoint);
    inline bool isWhitespace(char c) const {
      return charData[static_cast<uint8_t>(c)] & CharData::Whitespace;
    }
    inline bool isNewline(char c) const {
      return charData[static_cast<uint8_t>(c)] & CharData::Newline;
    }

    // Moving through the string
    char peek() const;
    char advance();

    // Tokenize
    Token parseNumber();
    Token parseIdentifier();
    uint32_t parseUnicode();
    bool parseEscape(std::string& str);
    Token parseString(char quote);
};
