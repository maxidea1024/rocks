#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 빌드 지문 값이다(32 byte — Docs/Design/ContentHash.ko.md CH9). Rocks.Build(C#)가 SHA-256으로
// 계산해 실행 파일마다 상수로 주입하는 툴체인 지문(build::ToolchainFingerprint)과 도구 빌드
// ID(build::ToolBuildId)를 담는다. 엔진은 다시 계산하지 않고 불투명 식별자로 기록·비교만 한다(너겟
// 키, AssetIndex 캐시 header, 셰이더 워커 요청 머리, Trace header, 쿠킹 보고서). 콘텐츠
// 해시(ContentHash)와 목적이 다르므로 타입을 나눈다.
//
// 사용 예:
//   const BuildFingerprint toolchain = build::ToolchainFingerprint();
//   char hex[BuildFingerprint::HexBytes + 1];
//   toolchain.ToHex(hex);                                      // 64자 소문자
//   auto parsed = BuildFingerprint::ParseHex(StringView(hex)); // 같은 값
namespace rocks {

struct ROCKS_CORE_API BuildFingerprint {
    static constexpr usize Bytes = 32;
    static constexpr usize HexBytes = 64;

    uint8 bytes[Bytes] = {};

    friend constexpr bool operator==(const BuildFingerprint&,
                                     const BuildFingerprint&) noexcept = default;

    // 64자 소문자 16진수와 NUL을 out에 쓴다.
    void ToHex(char (&out)[HexBytes + 1]) const noexcept;

    // 64자 16진수(대소문자 무관)를 읽는다. 길이·문자가 잘못되면 InvalidArgument다.
    static Result<BuildFingerprint> ParseHex(StringView text) noexcept;
};

} // namespace rocks
