#pragma once

#include "EditorInputActionsLog.h"
#include "InputCurveSlots.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

// TryAddInputCurve의 결과다.
struct AddedInputCurve {
    // 목록에서 커브가 놓인 번호다.
    uint32 number = 0;
    // 이미 있던 원소를 되쓰면 거짓이다.
    bool isAdded = false;
};

// 입력 에셋 object의 커브 목록에 curve를 넣고 번호를 돌려준다. 이미 있으면 그 번호다. 목록 끝을
// 잘못 가리키던 slot은 새 커브를 가리키게 되므로, 비우고 경고를 남긴다. curves와 data는 그 에셋의
// curveAssets와 입력 데이터다. 편집 안에서 부른다. 오류: 참조 더하기의 오류(아무것도 바꾸지
// 않는다).
//
// 사용 예:
//   auto added = TryAddInputCurve(registry, access, object, context.curveAssets, context.data,
//   curve);
template <class Curves, class Data>
Result<AddedInputCurve> TryAddInputCurve(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle object,
                                         Curves& curves, Data& data, ObjectHandle curve) noexcept {
    const uint32 count = static_cast<uint32>(curves.Size());
    for (uint32 index = 0; index < count; ++index) {
        if (curves[index] == curve) {
            return Result<AddedInputCurve>::Success({.number = index});
        }
    }

    if (auto added = registry.AddReference(access, object, curves, curve); !added) {
        return Result<AddedInputCurve>::Failure(added.Error());
    }

    if (const usize cleared = ClearCurveSlots(data, count); cleared > 0) {
        Log::Warning(LogEditorInputActions,
                     "{Count} curve settings pointed past the end of the curve asset list and were "
                     "cleared",
                     static_cast<uint64>(cleared));
    }

    return Result<AddedInputCurve>::Success({.number = count, .isAdded = true});
}

} // namespace rocks::editor
