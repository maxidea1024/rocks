#pragma once

#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>
#include <UiWidget/Core/WidgetVisibility.h>

namespace rocks::ui {

// 트랙이 움직이는 값이다(Docs/Design/UiToolkit 46.2절 — 리플렉션 enum, 저장은 enumerator 이름).
ROCKS_ENUM(ScriptType)
enum class WidgetAnimationChannel : uint8 {
    Opacity,
    TranslationX,
    TranslationY,
    ScaleX,
    ScaleY,
    ShearX,
    ShearY,
    Angle,
    // 대상 위젯 동적 머티리얼의 파라미터다(Docs/Design/UiToolkit 41.13절 — UE widget material
    // track). 트랙의 parameter가 이름이다.
    MaterialScalar,
    MaterialVectorR,
    MaterialVectorG,
    MaterialVectorB,
    MaterialVectorA,
    // 위젯·slot 속성의 여백 칸이다(Docs/Design/UiToolkit/53-Ut6Completion/53.06-Uh2Design.ko.md
    // 53.6.2절 — UE margin track). 트랙의 parameter가 속성 이름이다.
    MarginLeft,
    MarginTop,
    MarginRight,
    MarginBottom,
    // 위젯 속성의 색 칸이다(UE color track — ColorAndOpacity·BrushColor). parameter가 속성
    // 이름이다.
    ColorR,
    ColorG,
    ColorB,
    ColorA,
    // 위젯 보이기다(계단 — 키는 모두 Constant 보간, 값은 WidgetVisibility 정수. UE ESlateVisibility
    // byte 채널). parameter는 None이다.
    Visibility
};

// 변환·불투명도 채널 수다(값 0–7 — 대상마다 8비트 mask로 중복을 막는다).
inline constexpr uint8 WidgetTransformChannelCount = 8;
// 모든 채널 수다(범위 검사).
inline constexpr uint8 WidgetAnimationChannelCount = 22;
static_assert(static_cast<uint8>(WidgetAnimationChannel::Visibility) + 1 ==
                  WidgetAnimationChannelCount,
              "WidgetAnimationChannelCount must follow the last channel");
static_assert(static_cast<uint8>(WidgetAnimationChannel::MaterialScalar) ==
                  WidgetTransformChannelCount,
              "Material channels must follow the transform channels");

constexpr bool IsMaterialChannel(WidgetAnimationChannel channel) noexcept {
    return channel >= WidgetAnimationChannel::MaterialScalar &&
           channel <= WidgetAnimationChannel::MaterialVectorA;
}

constexpr bool IsMarginChannel(WidgetAnimationChannel channel) noexcept {
    return channel >= WidgetAnimationChannel::MarginLeft &&
           channel <= WidgetAnimationChannel::MarginBottom;
}

constexpr bool IsColorChannel(WidgetAnimationChannel channel) noexcept {
    return channel >= WidgetAnimationChannel::ColorR && channel <= WidgetAnimationChannel::ColorA;
}

// 속성 트랙(여백·색) 채널인지다(53.6.2절 2항 — parameter가 속성 이름).
constexpr bool IsPropertyChannel(WidgetAnimationChannel channel) noexcept {
    return IsMarginChannel(channel) || IsColorChannel(channel);
}

// 속성 채널이 쓰는 값 칸이다(여백 Left·Top·Right·Bottom, 색 R·G·B·A — 0–3).
constexpr uint32 PropertyChannelComponent(WidgetAnimationChannel channel) noexcept {
    const auto first = IsMarginChannel(channel) ? WidgetAnimationChannel::MarginLeft
                                                : WidgetAnimationChannel::ColorR;
    return static_cast<uint32>(channel) - static_cast<uint32>(first);
}

// 머티리얼 채널이 쓰는 값 칸이다(Scalar 0, Vector R·G·B·A 0–3).
constexpr uint32 MaterialChannelComponent(WidgetAnimationChannel channel) noexcept {
    return channel == WidgetAnimationChannel::MaterialScalar
               ? 0u
               : static_cast<uint32>(channel) -
                     static_cast<uint32>(WidgetAnimationChannel::MaterialVectorR);
}

// target은 위젯 트리의 안정 ID다. 빈 GUID는 재생을 요청한 UserWidget 자체를 뜻한다.
// 곡선 키의 시간은 초이며 선형·계단·가중 탄젠트 보간은 엔진 TangentCurve 규칙을 따른다.
// parameter는 머티리얼 채널의 파라미터 이름이거나 속성 채널(여백·색)의 속성 이름이다(변환·보이기
// 채널은 None). 애니메이션 Registry pool의 토큰이고, 머티리얼 파라미터 테이블과 같은 pool이어야
// 찾을 수 있다(41.13절). slot이면 속성은 대상 위젯의 slot 객체의 것이다(53.6.2절 2항 — UE
// SlotWidgetName). 속성 채널에만 쓴다.
ROCKS_STRUCT()
struct ROCKS_UIWIDGET_API WidgetAnimationTrack {
    ROCKS_GENERATED_BODY()
    explicit WidgetAnimationTrack(Allocator& allocator) noexcept : curve(allocator) {
    }

    ROCKS_PROPERTY() Guid target {};
    ROCKS_PROPERTY() WidgetAnimationChannel channel = WidgetAnimationChannel::Opacity;
    ROCKS_PROPERTY() TangentCurve curve;
    ROCKS_PROPERTY() Name parameter {};
    ROCKS_PROPERTY() bool slot = false;
};

// 트랙 하나의 검사다: 채널 범위, 키 있음, 이름 규칙(머티리얼·속성 채널은 이름 필요, 변환·보이기
// 채널은 None), slot은 속성 채널만, 보이기 키는 모두 Constant 보간이고 값이 WidgetVisibility
// 정수다(53.6.2절 3항). 오류: 어기면 InvalidArgument.
ROCKS_UIWIDGET_API Result<void>
ValidateWidgetAnimationTrack(const WidgetAnimationTrack& track) noexcept;

// 트랙 묶음의 검사다(41.13절 3항·53.6.2절 2항): 트랙마다 위 검사, 같은 대상의 같은 변환·보이기
// 채널 AlreadyExists, 같은 대상·파라미터의 같은 머티리얼 값 칸 AlreadyExists, Scalar·Vector 혼합
// TypeMismatch, 같은 대상·slot·속성의 같은 값 칸 AlreadyExists, 여백·색 혼합 TypeMismatch.
ROCKS_UIWIDGET_API Result<void>
ValidateWidgetAnimationTracks(Span<const WidgetAnimationTrack> tracks) noexcept;

} // namespace rocks::ui
