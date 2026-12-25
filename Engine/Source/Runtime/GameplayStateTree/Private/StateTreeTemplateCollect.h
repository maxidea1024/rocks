#pragma once

#include "GameplayStateTreeLog.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <StateTree/StateTreeTemplate.h>

namespace rocks {

// root와, 거기서 LinkedAsset 상태와 노드로 닿는 에셋들의 template을 넓이 우선으로 templates에
// 모은다(Docs/Design/StateTree 12.7절). templates는 비어 있어야 하고 0번이 root다. 서로 부르는
// 에셋이 있어도 하나씩이다. build(ObjectHandle)는 에셋 하나의 template을 준다. 닿는 에셋 하나를
// 만들지 못하면 Warning 뒤 빼고 거짓을 준다. 그 상태를 고를 때 실행기가 오류를 남긴다. 모두
// 만들었으면 참이다. 오류: root의 만들기 오류, 할당 실패.
template <class Build>
Result<bool> CollectStateTreeTemplates(ObjectHandle root,
                                       Array<SharedPtr<const StateTreeTemplate>>& templates,
                                       Build&& build) noexcept {
    using Output = Result<bool>;
    auto first = build(root);
    if (!first) {
        return Output::Failure(first.Error());
    }

    if (auto pushed = templates.TryPushBack(Move(first.Value())); !pushed) {
        return Output::Failure(pushed.Error());
    }

    auto contains = [&](ObjectHandle asset) noexcept {
        for (const SharedPtr<const StateTreeTemplate>& item : templates) {
            if (item->Asset() == asset) {
                return true;
            }
        }

        return false;
    };

    bool complete = true;
    for (usize index = 0; index < templates.Size(); ++index) {
        // templates가 자라도 template은 제자리다.
        const StateTreeTemplate& caller = *templates[index];
        for (const ObjectHandle asset : caller.LinkedAssets()) {
            if (contains(asset)) {
                continue;
            }

            auto linked = build(asset);
            if (!linked) {
                complete = false;
                Log::Warning(LogGameplayStateTree,
                             "State Tree ({Asset}) can't prepare one of its linked state trees: "
                             "{Error}",
                             caller.AssetName(), ErrorCodeName(linked.Error()));
                continue;
            }

            if (auto pushed = templates.TryPushBack(Move(linked.Value())); !pushed) {
                return Output::Failure(pushed.Error());
            }
        }
    }

    return Output::Success(complete);
}

} // namespace rocks
