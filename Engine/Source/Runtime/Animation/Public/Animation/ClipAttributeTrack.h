#pragma once

#include <Animation/AnimationAttributeType.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 클립에 든 애니메이션 속성 하나의 저장 형태다(Docs/Design/AnimationRuntime 10.2절). 원본과 쿠킹한
// 클립이 함께 쓴다. 본 트랙과 달리 키마다 시각을 적는다.
//
// 사용 예:
//   ClipAttributeTrack track(allocator);
//   track.bone = hand;
//   track.name = comboStep;
//   track.type = AnimationAttributeType::Int;
//   track.times.TryPushBack(0.0f);
//   track.integers.TryPushBack(3);
//
// 규칙은 ValidateClipAttributes(Animation/ClipAttributes.h)가 본다.
ROCKS_STRUCT()
struct ClipAttributeTrack {
    ROCKS_GENERATED_BODY()

    explicit ClipAttributeTrack(Allocator& allocator) noexcept
        : times(allocator), numbers(allocator), integers(allocator), texts(allocator) {
    }

    // 스켈레톤의 본이나 가상 본이다.
    ROCKS_PROPERTY() Name bone;
    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() AnimationAttributeType type = AnimationAttributeType::Float;
    // 키의 시각(초)이다. 엄격히 커진다.
    ROCKS_PROPERTY() Array<float> times;
    // 키마다 Float 1개, Vector 3개, Quaternion 4개, Transform 10개(이동, 회전, 크기)다. 다른
    // 타입이면 비어 있다.
    ROCKS_PROPERTY() Array<float> numbers;
    // 타입이 Int일 때 키마다 하나다.
    ROCKS_PROPERTY() Array<int32> integers;
    // 타입이 Text일 때 키마다 하나다.
    ROCKS_PROPERTY() Array<String> texts;
};

} // namespace rocks
