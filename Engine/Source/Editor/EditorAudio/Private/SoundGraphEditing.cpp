#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphEditing.h"

#include "EditorAudioLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphSessionModel.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>

namespace rocks::editor {

Result<void> ReadSoundGraph(const SoundGraphEditTarget& target, Allocator& allocator,
                            SoundGraphReader&& read) noexcept {
    auto locked = target.model->Read();
    if (!locked) {
        return Result<void>::Failure(locked.Error());
    }

    const nodegraph::GraphReadView view = locked.Value().View();
    const ObjectAccessContext access = target.packages->Access();
    return read.Execute({.view = view,
                         .catalog = target.nodes->Catalog(),
                         .registry = target.packages->Registry(),
                         .access = access,
                         .allocator = allocator,
                         .patch = target.patch});
}

bool EditSoundGraph(const SoundGraphEditTarget& target, Allocator& allocator, StringView action,
                    const Text& title, SoundGraphEditBuilder&& build) noexcept {
    // 실행 중 창이 놓여도 모델은 남는다.
    const SharedPtr<GraphSessionModel> model = target.model;
    nodegraph::GraphCommandList commands(allocator);
    Result<void> built = Result<void>::Failure(ErrorCode::NotReady);
    {
        // 읽기 잡기는 실행 전에 놓는다.
        auto read = model->Read();
        nodegraph::GraphIdSource* ids = model->Ids();
        if (read && ids != nullptr) {
            const nodegraph::GraphReadView view = read.Value().View();
            const ObjectAccessContext access = target.packages->Access();
            const soundgraph::SoundGraphMemberEditContext context{
                .view = view,
                .catalog = target.nodes->Catalog(),
                .registry = target.packages->Registry(),
                .access = access,
                .allocator = allocator,
                .patch = target.patch};
            built = build.Execute({.context = context,
                                   .layout = read.Value().Layout(),
                                   .ids = *ids,
                                   .commands = commands});
        }
    }

    if (!built) {
        Log::Warning(LogEditorAudio, "The sound graph editor could not {Action} ({Error})", action,
                     ErrorCodeName(built.Error()));
        return false;
    }

    if (commands.Size() == 0) {
        return false;
    }

    const GraphEditResult done = model->Execute(commands, title);
    if (!done.IsSuccess()) {
        Log::Warning(
            LogEditorAudio,
            "The sound graph editor could not {Action} ({Error}, issue {Issue}, {Reason} in "
            "command {Command})",
            action, ErrorCodeName(done.error), static_cast<uint32>(done.issue),
            StringView(nodegraph::GraphCommandReasonName(done.failure.reason)),
            done.failure.command);
        return false;
    }

    return true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
