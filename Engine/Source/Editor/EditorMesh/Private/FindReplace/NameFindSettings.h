#pragma once

#include <AnimationTools/NameMatch.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// Find/Replace 탭의 찾는 조건이다(Docs/Design/MeshEditor 17.12절 MX9h2 2·3). 종류마다 하나씩 두어
// 종류를 바꿔도 남는다.
struct NameFindSettings {
    explicit NameFindSettings(Allocator& allocator) noexcept : find(allocator), replace(allocator) {
    }

    // 찾는 글과 바꿀 글이다.
    String find;
    String replace;
    bool matchCase = false;
    bool wholeWord = false;
    // 커브를 찾을 때만 쓴다. 스킨 메시의 morph target과, 스킨 메시가 쓰는 머티리얼의 스칼라
    // 파라미터도 찾는다.
    bool morphTargets = false;
    bool materials = false;
    // 이 스켈레톤을 쓰는 에셋만 찾는다. null이면 거르지 않는다.
    AssetId skeleton{};

    // find를 빌린다.
    NameMatch Match() const noexcept {
        return {.find = find.View(), .matchCase = matchCase, .wholeWord = wholeWord};
    }
};

} // namespace rocks::editor
