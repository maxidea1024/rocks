#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCalledShadingModels.h"

#include <Core/Move.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

namespace {

bool SameCalls(Span<const AssetId> left, Span<const AssetId> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<material::MaterialShadingModelSet>
MaterialCalledShadingModels::Collect(const nodegraph::GraphReadView& view) noexcept {
    using Out = Result<material::MaterialShadingModelSet>;
    Array<AssetId> calls(allocator_);
    if (auto found = called_.AppendCalls(view, calls); !found) {
        return Out::Failure(found.Error());
    }

    if (!isCollected_ || HasChanges() || !SameCalls(calls.View(), calls_.View())) {
        material::MaterialShadingModelSet models;
        const Result<void> walked = Walk(calls.View(), models);
        if (!walked && walked.Error() == ErrorCode::OutOfMemory) {
            isCollected_ = false;
            return Out::Failure(walked.Error());
        }

        calls_ = Move(calls);
        models_ = models;
        error_ = walked ? ErrorCode::None : walked.Error();
        isCollected_ = true;
    }

    return error_ == ErrorCode::None ? Out::Success(models_) : Out::Failure(error_);
}

Result<void> MaterialCalledShadingModels::Walk(Span<const AssetId> first,
                                               material::MaterialShadingModelSet& models) noexcept {
    called_.Begin();
    Array<AssetId> pending(allocator_);
    if (auto copied = pending.TryAppend(first); !copied) {
        return copied;
    }

    // 읽지 못한 노드가 있어도 끝까지 본다. 그래야 그 함수가 고쳐졌을 때 HasChanges가 안다.
    ErrorCode error = ErrorCode::None;
    // pending은 도는 동안 는다. 서로 부르는 함수는 visited에서 멈춘다.
    Array<AssetId> visited(allocator_);
    for (usize next = 0; next < pending.Size(); ++next) {
        const AssetId function = pending[next];
        if (visited.Contains(function)) {
            continue;
        }

        if (auto noted = visited.TryPushBack(function); !noted) {
            return noted;
        }

        const auto read = [&](const nodegraph::GraphReadView& inner) noexcept {
            const auto own = material::MaterialGraphShadingModels(inner.Document(),
                                                                  shadingModelType_, allocator_);
            if (own) {
                models.Add(own.Value());
            } else {
                error = own.Error();
            }

            return called_.AppendCalls(inner, pending);
        };
        const auto opened =
            called_.Read(function, MaterialCalledFunctions::Reader::CreateLambda(read));
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
