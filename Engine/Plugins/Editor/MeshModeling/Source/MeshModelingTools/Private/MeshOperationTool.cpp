#include "MeshModelingToolsLog.h"

#include <Core/Move.h>
#include <Core/Error.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Core/Diagnostics/Log.h>
#include <MeshModelingTools/MeshOperationTool.h>
#include <MeshModelingTools/MeshToolContext.h>

namespace rocks::editor {

namespace mesh_operation_tool_file {

constexpr TextLiteral OperationFailedText =
    Loc("MeshTool.OperationFailed", "The mesh could not be computed with these settings.");

} // namespace mesh_operation_tool_file

using namespace mesh_operation_tool_file;

MeshOperationTool::MeshOperationTool(Allocator& allocator, StringView title) noexcept
    : title_(title), result_(allocator), compute_(allocator) {
}

MeshOperationTool::~MeshOperationTool() noexcept = default;

Result<void> MeshOperationTool::Start(MeshToolContext& context) noexcept {
    auto workers = context.Workers();
    if (!workers) {
        return Result<void>::Failure(workers.Error());
    }

    context_ = &context;
    workers_ = workers.Value();
    if (auto started = Restart(); !started) {
        return started;
    }

    context_->ShowNotice(Notice());
    return Result<void>::Success();
}

Result<void> MeshOperationTool::Finish(MeshToolEnd end) noexcept {
    // 계산이 읽는 메시를 곧 바꾸므로 끝날 때까지 기다린다.
    compute_.Stop();
    // 결과를 넘기면 result_가 비므로 먼저 거둔다.
    context_->ShowPreview(nullptr);
    if (end != MeshToolEnd::Accept) {
        return Result<void>::Success();
    }

    auto committed = context_->Commit(Move(result_), title_);
    if (!committed) {
        // 도구는 켜진 채 남는다. 넘기다 만 result_는 비었을 수 있으므로 다시 계산한다.
        hasResult_ = false;
        OnShownMeshChanged();
        Recompute();
    }

    return committed;
}

bool MeshOperationTool::CanAccept() const noexcept {
    return isCurrent_;
}

bool MeshOperationTool::NeedsTick() const noexcept {
    return compute_.IsRunning();
}

void MeshOperationTool::Tick(double) noexcept {
    switch (compute_.Poll(result_)) {
    case MeshToolCompute::PollResult::None:
        return;
    case MeshToolCompute::PollResult::Ready:
        isCurrent_ = true;
        hasResult_ = true;
        context_->ShowNotice(Notice());
        context_->ShowPreview(&result_);
        OnShownMeshChanged();
        break;
    case MeshToolCompute::PollResult::Failed:
        ShowFailure(compute_.LastError());
        break;
    }

    context_->RequestUpdate();
}

void MeshOperationTool::OnSettingsChanged() noexcept {
    Recompute();
}

const DynamicMesh& MeshOperationTool::ShownMesh() const noexcept {
    return hasResult_ ? result_ : context_->Mesh();
}

Text MeshOperationTool::Notice() const noexcept {
    return Text{};
}

Text MeshOperationTool::FailureNotice(ErrorCode) const noexcept {
    return Text(OperationFailedText);
}

void MeshOperationTool::Recompute() noexcept {
    if (auto started = Restart(); !started) {
        ShowFailure(started.Error());
    }

    context_->RequestUpdate();
}

Result<void> MeshOperationTool::Restart() noexcept {
    isCurrent_ = false;
    auto operation = MakeOperation(*context_);
    if (!operation) {
        // 옛 설정의 결과가 뒤늦게 오지 않게 한다.
        compute_.Cancel();
        return Result<void>::Failure(operation.Error());
    }

    return compute_.Start(*workers_, Move(operation.Value()), context_->Mesh());
}

void MeshOperationTool::ShowFailure(ErrorCode error) noexcept {
    Log::Warning(LogMeshModeling, "{Title} could not be computed: {Error}", title_,
                 ErrorCodeName(error));
    context_->ShowNotice(FailureNotice(error));
}

} // namespace rocks::editor
