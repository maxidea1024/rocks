#include "MeshCurveTools.h"

#include <Core/Move.h>

namespace rocks::editor {

MeshCurveTools::~MeshCurveTools() noexcept {
    Release();
}

Result<void> MeshCurveTools::Start(StartArgs&& args) noexcept {
    if (args.document == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto state = SharedPtr<CurveInfoState>::TryMake(allocator_, allocator_);
    auto edits = SharedPtr<CurveInfoEdits>::TryMake(allocator_, allocator_);
    auto tab = SharedPtr<CurveInfoTab>::TryMake(allocator_, allocator_);
    if (!state || !edits || !tab) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto started = state.Value()->Start({.document = args.document, .owner = args.owner});
    if (started) {
        started = edits.Value()->Start({.document = args.document,
                                        .packages = args.packages,
                                        .owner = args.owner,
                                        .state = state.Value(),
                                        .window = args.window,
                                        .platform = args.platform});
    }

    if (started) {
        started = tab.Value()->Start({.state = state.Value(),
                                      .edits = edits.Value(),
                                      .commands = args.commands,
                                      .shaper = args.shaper,
                                      .platform = args.platform,
                                      .findUses = Move(args.findUses)});
    }

    if (!started) {
        edits.Value()->Release();
        state.Value()->Release();
        return started;
    }

    state_ = Move(state.Value());
    edits_ = Move(edits.Value());
    tab_ = Move(tab.Value());
    return Result<void>::Success();
}

void MeshCurveTools::Release() noexcept {
    if (const SharedPtr<CurveInfoTab> tab = Move(tab_)) {
        tab->Release();
    }

    if (const SharedPtr<CurveInfoEdits> edits = Move(edits_)) {
        edits->Release();
    }

    if (const SharedPtr<CurveInfoState> state = Move(state_)) {
        state->Release();
    }
}

} // namespace rocks::editor
