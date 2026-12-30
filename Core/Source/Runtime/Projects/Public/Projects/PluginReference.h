#pragma once

#include <Core/Text/StringView.h>
#include <Projects/DescriptorValueSet.h>
#include <Projects/PluginResolveContext.h>

// 플러그인 참조다(C# PluginReference — Docs/Design/BuildTargets 3.6절). 프로젝트 기술자의
// `plugins[]`는 조건 칸(targets·platforms·configurations — 적지 않으면 조건 없음)을 쓸 수 있고,
// 플러그인 기술자의 의존 참조와 프로젝트 manifest `targetPlugins`는 쓰지 않는다. 문맥이 조건에 맞지
// 않으면 `enabled: false`로 적은 것과 같다(UE 의미론). name은 참조를 담은 객체가 소유한 저장소를
// 가리킨다.
//
// 사용 예:
//   const bool on = reference.enabled && reference.Matches(context);
namespace rocks {

struct PluginReference {
    // 조건 칸이 하나라도 있는가다.
    bool HasConditions() const noexcept {
        return targets.listed || platforms.listed || configurations.listed;
    }

    // 문맥이 조건에 맞는가다(조건 없는 참조는 늘 맞다).
    bool Matches(const PluginResolveContext& context) const noexcept {
        return targets.Contains(context.targetType) && platforms.Contains(context.platform) &&
               configurations.Contains(context.configuration);
    }

    StringView name;
    bool enabled = false;
    DescriptorValueSet targets;
    DescriptorValueSet platforms;
    DescriptorValueSet configurations;
};

} // namespace rocks
