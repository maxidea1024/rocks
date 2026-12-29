#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <WorldIntegration/Components/AnimationAttributeBlendModeSetup.h>

namespace rocks {

class World;

// 애니메이션 속성을 섞는 방식의 프로젝트 설정이다(branch Engine, 섹션 AnimationAttributes —
// Docs/Design/AnimationRuntime 10.3절). 스켈레탈 메시가 자세를 계산할 때마다 보므로 바꾸면 다음
// 계산부터 따른다.
//
// 사용 예(Engine.json5):
//   { "AnimationAttributes": { "blendModes": [{ "name": "ComboStep", "mode": "Override" }] } }
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "AnimationAttributes"),
             DisplayName = "Animation Attributes")
struct AnimationAttributeSettings {
    ROCKS_GENERATED_BODY()

    explicit AnimationAttributeSettings(Allocator& allocator) noexcept : blendModes(allocator) {
    }

    // 리플렉션 검증 hook이다: 이름이 비었거나 겹치면 Warning 뒤 InvalidArgument(그 층을 얹지
    // 않는다).
    ROCKS_WORLDINTEGRATION_API static Result<void>
    Validate(const AnimationAttributeSettings& settings) noexcept;

    // world의 설정 문맥에 등록된 값이다. 없으면 nullptr이고, 그때는 모두 Blend다.
    ROCKS_WORLDINTEGRATION_API static const AnimationAttributeSettings*
    Find(const World& world) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Animation Attributes",
                   Help = "How attributes that are not listed are combined when poses are blended.")
    AnimationAttributeBlendMode defaultBlendMode = AnimationAttributeBlendMode::Blend;
    ROCKS_PROPERTY(Edit, Category = "Animation Attributes", ElementTitle = "name",
                   Help = "Attributes that are combined differently. Integers that are used as "
                          "numbers of something usually need Override.")
    Array<AnimationAttributeBlendModeSetup> blendModes;
};

} // namespace rocks
