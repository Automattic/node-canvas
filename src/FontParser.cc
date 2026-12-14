// This is written to exactly parse the `font` shorthand in CSS2:
// https://www.w3.org/TR/CSS22/fonts.html#font-shorthand
// https://www.w3.org/TR/CSS22/syndata.html#tokenization
//
// We may want to update it for CSS 3 (e.g. font-stretch, or updated
// tokenization) but I've only ever seen one or two issues filed in node-canvas
// due to parsing in my 8 years on the project

#include "FontParser.h"
#include <unordered_map>

FontParser::FontParser(std::string_view input)
  : tokenizer_(input)
  , currentToken_(tokenizer_.nextToken())
  , nextToken_(tokenizer_.nextToken()) {}

const std::unordered_map<std::string, uint16_t> FontParser::weightMap = {
  {"normal", 400},
  {"bold", 700},
  {"lighter", 100},
  {"bolder", 700}
};

const std::unordered_map<std::string, double> FontParser::unitMap = {
  {"cm", 37.8f},
  {"mm", 3.78f},
  {"in", 96.0f},
  {"pt", 96.0f / 72.0f},
  {"pc", 96.0f / 6.0f},
  {"em", 16.0f},
  {"px", 1.0f}
};

void
FontParser::advance() {
  currentToken_ = nextToken_;
  nextToken_ = tokenizer_.nextToken();
}

void
FontParser::skipWs() {
  while (currentToken_.type() == Token::Type::Whitespace) advance();
}

bool
FontParser::check(Token::Type type) const {
  return currentToken_.type() == type;
}

bool
FontParser::checkWs() const {
  return nextToken_.type() == Token::Type::Whitespace
    || nextToken_.type() == Token::Type::EndOfInput;
}

bool
FontParser::parseFontStyle(FontProperties& props) {
  if (check(Token::Type::Identifier)) {
    const auto& value = currentToken_.getString();
    if (value == "italic") {
      props.style = FontStyle::Italic;
      advance();
      return true;
    } else if (value == "oblique") {
      props.style = FontStyle::Oblique;
      advance();
      return true;
    } else if (value == "normal") {
      props.style = FontStyle::Normal;
      advance();
      return true;
    }
  }

  return false;
}

bool
FontParser::parseFontVariant(FontProperties& props) {
  if (check(Token::Type::Identifier)) {
    const auto& value = currentToken_.getString();
    if (value == "small-caps") {
      props.variant = FontVariant::SmallCaps;
      advance();
      return true;
    } else if (value == "normal") {
      props.variant = FontVariant::Normal;
      advance();
      return true;
    }
  }

  return false;
}

bool
FontParser::parseFontWeight(FontProperties& props) {
  if (check(Token::Type::Number)) {
    double weightFloat = currentToken_.getNumber();
    int weight = static_cast<int>(weightFloat);
    if (weight < 1 || weight > 1000) return false;
    props.weight = static_cast<uint16_t>(weight);
    advance();
    return true;
  } else if (check(Token::Type::Identifier)) {
    const auto& value = currentToken_.getString();

    if (auto it = weightMap.find(value); it != weightMap.end()) {
      props.weight = it->second;
      advance();
      return true;
    }
  }

  return false;
}

bool
FontParser::parseFontSize(FontProperties& props) {
  if (!check(Token::Type::Number)) return false;

  props.size = currentToken_.getNumber();
  advance();

  double multiplier = 1.0f;
  if (check(Token::Type::Identifier)) {
    const auto& unit = currentToken_.getString();

    if (auto it = unitMap.find(unit); it != unitMap.end()) {
      multiplier = it->second;
      advance();
    } else {
      return false;
    }
  } else if (check(Token::Type::Percent)) {
    multiplier = 16.0f / 100.0f;
    advance();
  } else {
    return false;
  }

  // Technically if we consumed some tokens but couldn't parse the font-size,
  // we should rewind the tokenizer, but I don't think the grammar allows for
  // any valid alternates in this specific case

  props.size *= multiplier;
  return true;
}

// line-height is not used by canvas ever, but should still parse
bool
FontParser::parseLineHeight(FontProperties& props) {
  if (check(Token::Type::Slash)) {
    advance();
    skipWs();
    if (check(Token::Type::Number)) {
      advance();
      if (check(Token::Type::Percent)) {
        advance();
      } else if (check(Token::Type::Identifier)) {
        auto identifier = currentToken_.getString();
        if (auto it = unitMap.find(identifier); it != unitMap.end()) {
          advance();
        } else {
          return false;
        }
      } else {
        return false;
      }
    } else if (check(Token::Type::Identifier) && currentToken_.getString() == "normal") {
      advance();
    } else {
      return false;
    }
  }

  return true;
}

bool
FontParser::parseFontFamily(FontProperties& props) {
  while (!check(Token::Type::EndOfInput)) {
    std::string family = "";
    std::string trailingWs = "";
    bool found = false;

    while (
      check(Token::Type::QuotedString) ||
      check(Token::Type::Identifier) ||
      check(Token::Type::Whitespace)
    ) {
      if (check(Token::Type::Whitespace)) {
        if (found) trailingWs += currentToken_.getString();
      } else { // Identifier, QuotedString
        if (found) {
          family += trailingWs;
          trailingWs.clear();
        }

        family += currentToken_.getString();
        found = true;
      }

      advance();
    }

    if (!found) return false; // only whitespace or non-id/string found

    props.families.push_back(family);

    if (check(Token::Type::Comma)) advance();
  }

  return true;
}

FontProperties
FontParser::parse(const std::string& fontString, bool* success) {
  FontParser parser(fontString);
  auto result = parser.parseFont();
  if (success) *success = !parser.hasError_;
  return result;
}

std::optional<uint16_t>
FontParser::parseWeight(const std::string& source) {
  FontParser parser(source);
  FontProperties props; // TODO: use only the memory needed
  parser.skipWs();
  if (parser.parseFontWeight(props)) return props.weight;
  return std::nullopt;
}

std::optional<FontStyle>
FontParser::parseStyle(const std::string& source) {
  FontParser parser(source);
  FontProperties props; // TODO: use only the memory needed
  parser.skipWs();
  if (parser.parseFontStyle(props)) return props.style;
  return std::nullopt;
}

FontProperties
FontParser::parseFont() {
  FontProperties props;
  uint8_t state = 0b111;

  skipWs();

  for (size_t i = 0; i < 3 && checkWs(); i++) {
    if ((state & 0b001) && parseFontStyle(props)) {
      state &= 0b110;
      goto match;
    }

    if ((state & 0b010) && parseFontVariant(props)) {
      state &= 0b101;
      goto match;
    }

    if ((state & 0b100) && parseFontWeight(props)) {
      state &= 0b011;
      goto match;
    }

    break; // all attempts exhausted
    match: skipWs(); // success: move to the next non-ws token
  }

  if (parseFontSize(props)) {
    skipWs();
    if (parseLineHeight(props) && parseFontFamily(props)) {
      return props;
    }
  }

  hasError_ = true;
  return props;
}
