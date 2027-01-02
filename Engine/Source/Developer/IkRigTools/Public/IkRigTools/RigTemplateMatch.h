#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <IkRig/FullBodyIkBone.h>
#include <IkRig/IkRigChain.h>
#include <IkRigTools/ExtendedRigChain.h>

namespace rocks {

class IkHierarchy;
class NamePool;

// 알려진 뼈대의 템플릿을 메시에 맞춘 결과다(Docs/Design/IkRig 6.5절 — UE FAutoCharacterizeResults).
// 본의 이름은 모두 메시의 것이다.
struct RigTemplateMatch {
    explicit RigTemplateMatch(Allocator& allocator) noexcept;

    // 맞는 템플릿이 있는지다. 거짓이면 나머지는 비어 있다.
    bool IsFound() const noexcept {
        return !templateName.IsEmpty();
    }

    // "UE5 Mannequin"처럼 사용자에게 보일 이름이다. 정적 문자열이다.
    StringView templateName{};
    // 템플릿의 본 가운데 메시에 있는 비율과, 부모까지 같은 비율의 평균이다(0–1).
    double score = 0.0;

    // 메시에 골반이 없으면 비어 있다.
    Name pelvisBone{};
    Name rootBone{};
    // 사슬의 goal은 자동 IK가 끝 본에 만들 목표의 이름이다. 없으면 비어 있다.
    Array<IkRigChain> chains;
    // 전신 솔버에 줄 본 설정과 풀지 않을 본이다.
    Array<FullBodyIkBone> ikBones;
    Array<Name> excludedBones;

    // --- 사용자에게 알릴 것 ---

    // 메시에 없는 템플릿의 본이다. 정적 문자열이다.
    Array<StringView> missingBones;
    // 메시에 있지만 부모가 템플릿과 다른 본이다.
    Array<Name> movedBones;
    Array<ExtendedRigChain> extendedChains;
};

// hierarchy에 가장 잘 맞는 템플릿을 찾아 사슬, 골반, 루트, 전신 솔버의 설정을 만든다. 맞는 본이
// 가장 많은 템플릿이고, 점수가 0.1 이하면 쓰지 않는다. names는 hierarchy의 이름을 만든 pool이다.
// 사슬의 이름도 여기에 만든다.
//
//   auto match = MatchRigTemplate(hierarchy, *registry.Names(), allocator);
//   if (!match) { return Result<void>::Failure(match.Error()); }
//   if (!match.Value().IsFound()) { ... 모르는 뼈대다 ... }
//   rig.chains = Move(match.Value().chains);
//
// 오류: 이름을 읽거나 만들지 못함(pool의 오류), OutOfMemory. 맞는 템플릿이 없는 것은 오류가 아니다.
ROCKS_IKRIGTOOLS_API Result<RigTemplateMatch>
MatchRigTemplate(const IkHierarchy& hierarchy, NamePool& names, Allocator& allocator) noexcept;

} // namespace rocks
