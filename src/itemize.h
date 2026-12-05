#pragma once

#include <vector>
#include <cstdint>
#include <SheenBidi/SheenBidi.h>
#include <type_traits>
#include "unicode.h"

struct ParenInfo {
  int index;
  script_t script;
};

template <typename CharT>
struct ScriptIteratorState {
  ScriptIteratorState(CharT* textBuffer, size_t textLength) {
    if (textLength == 0) done = true;
  }

  // Output
  size_t offset = 0;
  script_t script = SCRIPT_COMMON;
  bool done = false;

  // Private state
  std::vector<ParenInfo> parens;
  int start_paren = -1;
};

template <typename CharT>
struct BidiIteratorState {
  BidiIteratorState(
    CharT* textBuffer,
    size_t textLength,
    uint8_t initialLevel
  ) {
    if (textLength == 0) {
      done = true;
    } else {
      SBCodepointSequence codepointSequence;

      if constexpr (std::is_same_v<CharT, char32_t>) {
        codepointSequence = SBCodepointSequence{
          SBStringEncodingUTF32,
          textBuffer,
          textLength
        };
      } else if constexpr (std::is_same_v<CharT, char16_t>) {
        codepointSequence = SBCodepointSequence{
          SBStringEncodingUTF16,
          textBuffer,
          textLength
        };
      } else {
        codepointSequence = SBCodepointSequence{
          SBStringEncodingUTF8,
          textBuffer,
          textLength
        };
      }
      algorithm = SBAlgorithmCreate(&codepointSequence);
      paragraph = SBAlgorithmCreateParagraph(
        algorithm,
        offset,
        textLength,
        initialLevel
      );
      levels = SBParagraphGetLevelsPtr(paragraph);
    }
  }

  ~BidiIteratorState() {
    if (paragraph != nullptr) SBParagraphRelease(paragraph);
    if (algorithm != nullptr) SBAlgorithmRelease(algorithm);
  }

  // Output
  size_t offset = 0;
  uint8_t level = 0;
  bool done = false;

  // Private state
  SBAlgorithmRef algorithm = nullptr;
  SBParagraphRef paragraph = nullptr;
  const SBLevel* levels = nullptr;
};

template <typename CharT>
struct ItemizeState {
  ItemizeState(
    CharT* textBuffer,
    size_t textLength,
    uint8_t initialLevel
  ) : textBuffer(textBuffer)
    , textLength(textLength)
    , bidi_state(textBuffer, textLength, initialLevel)
    , script_state(textBuffer, textLength) {
      if (textLength == 0) done = true;
    }

  // Output
  size_t offset = 0;
  bool done = false;

  // Private state
  CharT* textBuffer;
  size_t textLength;
  BidiIteratorState<CharT> bidi_state;
  ScriptIteratorState<CharT> script_state;
};

template <typename CharT>
void itemizeNext(ItemizeState<CharT>& state);
