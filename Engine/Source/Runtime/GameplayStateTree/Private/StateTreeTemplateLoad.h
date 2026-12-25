#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <StateTree/StateTreeTemplate.h>

namespace rocks {

// 에셋 하나와, 그것이 LinkedAsset 상태와 노드로 닿는 에셋들의 template이다(Docs/Design/StateTree
// 12.7절). 0번이 그 에셋이고 나머지는 겹치지 않는다. 같은 에셋을 읽은 컴포넌트들이 나눈다.
struct StateTreeTemplateSetShared final : ComponentAssetShared {
    explicit StateTreeTemplateSetShared(Allocator& allocator) noexcept : templates(allocator) {
    }

    Array<SharedPtr<const StateTreeTemplate>> templates;
    // 닿는 에셋을 모두 만들었는지다.
    bool complete = false;
};

// 성공한 준비 통지의 에셋에서 묶음을 찾거나 만든다. 통지 함수 안에서 부른다. 닿는 에셋 하나를
// 만들지 못하면 Warning 뒤 빼고, 그 상태를 고를 때 실행기가 오류를 남긴다. 오류: 그 에셋의 만들기
// 오류(원인은 BuildStateTreeTemplate이 남긴다), 할당 실패.
Result<SharedPtr<const StateTreeTemplateSetShared>>
ReadStateTreeTemplates(const ComponentAssetReady& ready) noexcept;

} // namespace rocks
