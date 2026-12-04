#pragma once

#include <Base/Types.h>
#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

// SoundGraph 문서(노드 그래프 domain `Sound`)의 속성·핀 값 Record struct다(Docs/Design/AudioSystem
// 3.57.4절 — 노드 그래프 GD23). 노드 속성과 입력 기본값은 이 struct의 독립 Record 바이트로 문서에
// 들어가고, 컴파일러(SoundGraphTools)가 읽는다.
namespace rocks::soundgraph {

// 입력 핀 하나의 값이다(핀 타입이 쓰는 칸만 의미 — Clip은 SoundClip 에셋 id).
ROCKS_STRUCT()
struct SoundPinValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() float floatValue = 0.0f;
    ROCKS_PROPERTY() int32 intValue = 0;
    ROCKS_PROPERTY() bool boolValue = false;
    ROCKS_PROPERTY() double timeValue = 0.0;
    ROCKS_PROPERTY() Guid clipAsset;
};

// 상수 노드(Sound.Constant.*)의 속성이다.
ROCKS_STRUCT()
struct SoundConstantProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() float floatValue = 0.0f;
    ROCKS_PROPERTY() int32 intValue = 0;
    ROCKS_PROPERTY() bool boolValue = false;
};

// 그래프 입력 노드(Sound.Input.*)의 속성이다(파라미터 이름과 기본값 — 3.57.6절).
ROCKS_STRUCT()
struct SoundGraphInputProperties {
    ROCKS_GENERATED_BODY()

    explicit SoundGraphInputProperties(Allocator& allocator) noexcept : name(allocator) {
    }

    ROCKS_PROPERTY() String name;
    ROCKS_PROPERTY() float floatValue = 0.0f;
    ROCKS_PROPERTY() int32 intValue = 0;
    ROCKS_PROPERTY() bool boolValue = false;
    ROCKS_PROPERTY() double timeValue = 0.0;
    ROCKS_PROPERTY() Guid clipAsset;
};

// 변수 노드(Sound.VariableGet·VariableSet·VariableGetDelayed.*)의 속성이다(3.57.28절 — UE 그래프
// 변수). 같은 이름의 노드는 한 변수이고 타입·처음 값이 같아야 한다. 처음 값은 노드 타입이 쓰는
// 칸만 의미다(Audio·Trigger는 없음 — 무음·trigger 없음).
ROCKS_STRUCT()
struct SoundVariableProperties {
    ROCKS_GENERATED_BODY()

    explicit SoundVariableProperties(Allocator& allocator) noexcept : name(allocator) {
    }

    ROCKS_PROPERTY() String name;
    ROCKS_PROPERTY() float floatValue = 0.0f;
    ROCKS_PROPERTY() int32 intValue = 0;
    ROCKS_PROPERTY() bool boolValue = false;
    ROCKS_PROPERTY() double timeValue = 0.0;
    ROCKS_PROPERTY() Guid clipAsset;
};

// Delay 노드(Sound.Delay·Sound.Delay.Audio)의 속성이다(최대 지연 초 — 생성 때만, UE Max Delay Time,
// [0.001, 1000]으로 자른다).
ROCKS_STRUCT()
struct SoundDelayProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() float maxDelayTime = 5.0f;
};

} // namespace rocks::soundgraph
