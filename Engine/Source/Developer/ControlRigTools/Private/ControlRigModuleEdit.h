#pragma once

#include "ControlRigModuleDraft.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

// rig의 초안을 만들어 edit으로 고치고 에셋에 넣는다. edit은 (ControlRigModuleDraft&)를 받아
// Result<void>를 낸다. 실패하면 에셋은 그대로이고 result는 비어 있다. 편집 명령이 모두 쓴다.
template <typename Edit>
Result<void> EditControlRigModules(const ControlRigModuleEditContext& context, ObjectHandle rig,
                                   ControlRigModuleEditResult& result, Edit&& edit) noexcept {
    const auto run = [&]() noexcept {
        auto borrowed = context.registry.ResolveForWrite<ControlRig>(context.access, rig);
        auto value =
            borrowed ? borrowed.Value().Get() : Result<ControlRig*>::Failure(borrowed.Error());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        ControlRigModuleDraft draft(context, *value.Value());
        if (auto loaded = draft.Load(); !loaded) {
            return loaded;
        }

        auto edited = edit(draft);
        return edited ? draft.Save() : Move(edited);
    };
    result.module = Name();
    result.changes.Clear();
    auto done = run();
    if (!done) {
        result.module = Name();
        result.changes.Clear();
    }

    return done;
}

// 위와 같고 이름이 module인 모듈의 번호도 edit에 준다. 그런 모듈이 없으면 NotFound다.
template <typename Edit>
Result<void> EditControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                                  Name module, ControlRigModuleEditResult& result,
                                  Edit&& edit) noexcept {
    return EditControlRigModules(context, rig, result, [&](ControlRigModuleDraft& draft) noexcept {
        const uint32 entry = draft.Find(module);
        if (entry == ControlRigModuleDraft::None) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        result.module = draft.Entries()[entry].name;
        return edit(draft, entry);
    });
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
