#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 조합 이력의 byte 문법(TextHistory.h — Docs/Design/Localization 4.9절 "LZ7 구현 규칙")의 표지와
// 자리다. byte codec(TextHistory.cpp)과 JSON 표기(TextJson.cpp)가 함께 쓴다.
namespace rocks::detail {

// 노드 표지다. 파일·네트워크에 남는 값이라 바꾸지 않고 뒤에만 더한다.
enum class TextHistoryTag : uint8 {
    Invariant = 1,
    Localized = 2,
    CodeLiteral = 3,
    Format = 4,
    Integer = 5,
    SignedNumber = 6,
    UnsignedNumber = 7,
    RealNumber = 8,
    UtcTime = 9,
    WallTime = 10,
    Duration = 11,
    CurrencyAmount = 12,
    CurrencyUnits = 13,
    UpperCase = 14,
    LowerCase = 15
};

// 노드가 놓인 자리다(자리마다 올 수 있는 표지가 다르다).
enum class TextHistoryRole : uint8 {
    Root,
    Pattern,
    Argument,
    // 대소문자를 바꾼 문구의 원본이다.
    CaseSource
};

// tag가 role 자리에 올 수 있는지다.
inline bool TagFitsRole(TextHistoryTag tag, TextHistoryRole role) noexcept {
    switch (tag) {
    case TextHistoryTag::Invariant:
    case TextHistoryTag::Localized:
    case TextHistoryTag::CodeLiteral:
        return role != TextHistoryRole::Root;
    case TextHistoryTag::Format:
    case TextHistoryTag::Integer:
    case TextHistoryTag::UpperCase:
    case TextHistoryTag::LowerCase:
        return role != TextHistoryRole::Pattern;
    case TextHistoryTag::SignedNumber:
    case TextHistoryTag::UnsignedNumber:
    case TextHistoryTag::RealNumber:
    case TextHistoryTag::UtcTime:
    case TextHistoryTag::WallTime:
    case TextHistoryTag::Duration:
    case TextHistoryTag::CurrencyAmount:
    case TextHistoryTag::CurrencyUnits:
        return role == TextHistoryRole::Argument;
    }

    return false;
}

inline Span<const uint8> TextHistoryBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

inline StringView TextHistoryView(Span<const uint8> bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

} // namespace rocks::detail
