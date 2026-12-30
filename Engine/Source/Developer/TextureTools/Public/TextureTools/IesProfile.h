#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// IES light profile(.ies, IESNA LM-63) 해석과 표본 텍스처다(Docs/Design/Renderer 32.14.6절 RS9e3a —
// UE 5.8 IESFile/Private/IESLoader.cpp 규칙 그대로). 임포터 `texture_light_profile`이 이 결과로
// TextureLightProfile 원본(R16F 256 × 256)을 만든다.
//
// 사용 예:
//   IesProfile profile(allocator);
//   StringView reason;
//   if (!ParseIesProfile(bytes, profile, reason)) {
//       // reason = UE 오류 문구
//   }
//   uint16 texels[IesProfileTextureTexels];
//   (void)BuildIesProfileTexels(profile, texels);
//
// 스레드: 값 객체다(동시에 읽기만 하면 안전).
namespace rocks {

// 표본 텍스처 한 변이다(UE FIESLoader::GetWidth·GetHeight 256).
inline constexpr uint32 IesProfileTextureSize = 256;
inline constexpr usize IesProfileTextureTexels =
    usize{IesProfileTextureSize} * IesProfileTextureSize;
// 최대 candela가 0 이하일 때 쓰는 밝기다(UE "use some reasonable value" 1000).
inline constexpr float IesProfileFallbackBrightness = 1000.0f;
// 수 토큰·머리 줄 하나의 최대 byte다(UE 줄 버퍼 256 − 종료 0).
inline constexpr usize IesProfileMaxLineBytes = 255;

// 광도 종류다(UE EIESPhotometricType — 파일 값 1–3, 밖이면 TypeC 그대로).
enum class IesPhotometricType : uint8 {
    TypeC = 1,
    TypeB = 2,
    TypeA = 3,
};

// 해석한 profile이다. candela는 수평각 하나마다 수직각 전부다(index = h × 수직각 수 + v, 파일의
// candela 배율을 곱한 값).
struct ROCKS_TEXTURETOOLS_API IesProfile {
    explicit IesProfile(Allocator& allocator) noexcept
        : verticalAngles(allocator), horizontalAngles(allocator), candela(allocator) {
    }

    IesPhotometricType type = IesPhotometricType::TypeC;
    Array<float> verticalAngles;
    Array<float> horizontalAngles;
    Array<float> candela;
    // 최대 candela다(0 이하면 IesProfileFallbackBrightness — UE Brightness).
    float brightness = 0.0f;

    // 최대 candela다(UE ComputeMax — 0에서 시작하므로 0 이상).
    float MaxCandela() const noexcept;

    // 수평각·수직각(도)의 candela다(UE Interpolate2D — Type C·B 대칭 규칙, Type A 축 바꿈,
    // ComputeFilterPos 위치, 끝 너머는 첫 칸으로 도는 bilinear). 각 목록이 비면 0이다(해석이
    // 거부한다).
    float Sample(float horizontalDegrees, float verticalDegrees) const noexcept;
};

// bytes를 해석한다(UE FIESLoader::Load). 판 1986·1991·1995·2002, TILT=NONE만, 광원 수 ≥ 1,
// candela 배율 ≥ 0, 각 수 ≥ 1(UE는 0이면 check로 멈춘다 — Rocks는 거부), 각 목록 오름차순, 뒤에
// `END`만 허용. 실패면 CorruptData이고 reason은 UE 오류 문구(영어, 정적 문자열)다. 수 토큰은 UE
// atof·atoi처럼 앞 숫자 부분만 읽는다(숫자 없는 토큰·모자란 값은 0).
ROCKS_TEXTURETOOLS_API Result<void> ParseIesProfile(Span<const uint8> bytes, IesProfile& out,
                                                    StringView& reason) noexcept;

// 256 × 256 표본 texel(half bit)을 쓴다(UE ExtractInRGBA16F의 한 채널 — 행 y = 수평각
// 360 × y/256, 열 x = 수직각 180 × x/256, 값 = Sample ÷ 최대 candela). 최대 candela가 0이면 모두
// 0이다(UE는 0 나눗셈 NaN을 atlas 복사가 0으로 지운다 — 화면이 같다). 오류: out 크기가
// IesProfileTextureTexels가 아니면 InvalidArgument.
ROCKS_TEXTURETOOLS_API Result<void> BuildIesProfileTexels(const IesProfile& profile,
                                                          Span<uint16> out) noexcept;

} // namespace rocks
