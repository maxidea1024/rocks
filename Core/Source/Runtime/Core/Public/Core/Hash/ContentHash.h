#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 콘텐츠 해시 값이다(32 byte — Docs/Design/ContentHash.ko.md CH1·CH2). 엔진이 기록하는 콘텐츠
// 주소와 동일성 판정(에셋 원본 해시·너겟 키·쿠킹 결과 대조·셰이더 job 키 등)에 쓴다. 값 타입은 목적
// 이름이라 알고리즘을 담지 않는다(UE FIoHash와 같다). 계산기는 ContentHashing 모듈의
// ContentHasher다(Core는 외부 의존이 없으므로 값 타입만 여기에 있다 — CH3). 실행 중 해시 테이블
// 분포용 Hash<T>(Core/Hash/TypeHash.h)나 손상 검출용 CRC32와 목적이 다르고, 보안 경계(MAC·서명)에는
// 쓰지 않는다.
//
// 사용 예:
//   const ContentHash hash = ContentHasher::Hash(bytes);   // ContentHashing 모듈
//   char hex[ContentHash::HexBytes + 1];
//   hash.ToHex(hex);                                        // 64자 소문자
//   auto parsed = ContentHash::ParseHex(StringView(hex));   // 같은 값
namespace rocks {

struct ROCKS_CORE_API ContentHash {
    static constexpr usize Bytes = 32;
    static constexpr usize HexBytes = 64;

    uint8 bytes[Bytes] = {};

    friend constexpr bool operator==(const ContentHash&, const ContentHash&) noexcept = default;

    // 64자 소문자 16진수와 NUL을 out에 쓴다.
    void ToHex(char (&out)[HexBytes + 1]) const noexcept;

    // 64자 16진수(대소문자 무관)를 읽는다. 길이·문자가 잘못되면 InvalidArgument다.
    static Result<ContentHash> ParseHex(StringView text) noexcept;
};

} // namespace rocks
