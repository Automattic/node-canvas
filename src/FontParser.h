#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "Font.h"
#include "CSSTokenizer.h"

class FontParser {
  public:
    static FontProperties parse(const std::string& fontString, bool* success = nullptr);
    static std::optional<uint16_t> parseWeight(const std::string& source);
    static std::optional<FontStyle> parseStyle(const std::string& source);

  private:
    static const std::unordered_map<std::string, uint16_t> weightMap;
    static const std::unordered_map<std::string, double> unitMap;

    FontParser(std::string_view input);

    void advance();
    void skipWs();
    bool check(Token::Type type) const;
    bool checkWs() const;

    bool parseFontStyle(FontProperties& props);
    bool parseFontVariant(FontProperties& props);
    bool parseFontWeight(FontProperties& props);
    bool parseFontSize(FontProperties& props);
    bool parseLineHeight(FontProperties& props);
    bool parseFontFamily(FontProperties& props);
    FontProperties parseFont();

    CSSTokenizer tokenizer_;
    Token currentToken_;
    Token nextToken_;
    bool hasError_{false};
};
