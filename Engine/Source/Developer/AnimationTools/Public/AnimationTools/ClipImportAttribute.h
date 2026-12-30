#pragma once

#include <Animation/AnimationAttributeType.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 클립 임포트 명세의 애니메이션 속성 하나다(Docs/Design/AnimationRuntime 10.2절 —
// ClipAttributeTrack). 규칙은 그 구조체와 같다: 시각은 초이고 엄격히 커지며 클립 안이다. 값은
// 타입에 맞는 배열 하나에만 있다. 서비스가 복사하므로 임포트가 끝날 때까지 살아 있으면 된다.
// 규칙에 어긋나면 InvalidClipData이고 그 번호는 본, 이름, 타입 순으로 정렬한 뒤의 것이다.
namespace rocks {

struct ClipImportAttribute {
    StringView bone{};
    StringView name{};
    AnimationAttributeType type = AnimationAttributeType::Float;
    Span<const float> times{};
    // 키마다 Float 1개, Vector 3개, Quaternion 4개, Transform 10개(이동, 회전, 크기)다.
    Span<const float> numbers{};
    Span<const int32> integers{};
    Span<const StringView> texts{};
};

} // namespace rocks
