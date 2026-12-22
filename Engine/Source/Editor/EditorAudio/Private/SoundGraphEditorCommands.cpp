#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphEditorCommands.h"

#include "SoundPreviewPlayer.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorActions.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

// Home 명령이 쥐는 것이다. 목록은 셋을 참조로만 쥐므로 여기서 셋을 살려 둔다.
struct SoundGraphHome {
    SoundGraphHome(Allocator& allocator, SharedPtr<ui::CommandSet> commandSet,
                   WeakPtr<GraphCanvas> graphCanvas) noexcept
        : set(Move(commandSet)), canvas(Move(graphCanvas)), outputTypes(allocator) {
    }

    SharedPtr<ui::CommandSet> set;
    WeakPtr<GraphCanvas> canvas;
    Array<Name> outputTypes;
};

Result<void> MapSoundGraphPlayback(ui::CommandList& list,
                                   const SoundGraphEditorCommandArgs& args) noexcept {
    SoundPreviewPlayer* player = args.player;
    const AssetId asset = args.asset;
    const WeakPtr<GraphCanvas> canvas = args.canvas;
    const auto canPlay = [canvas]() noexcept {
        return static_cast<bool>(LockOpenGraphCanvas(canvas));
    };
    if (auto mapped = list.Map(SoundGraphEditorPlayCommand,
                               {.execute = Delegate<void()>::CreateLambda(
                                    [player, asset]() noexcept { player->Play(asset); }),
                                .canExecute = Delegate<bool()>::CreateLambda(canPlay)});
        !mapped) {
        return mapped;
    }

    if (auto mapped = list.Map(
            SoundGraphEditorStopCommand,
            {.execute = Delegate<void()>::CreateLambda([player]() noexcept { player->Stop(); }),
             .canExecute = Delegate<bool()>::CreateLambda([canvas, player, asset]() noexcept {
                 return LockOpenGraphCanvas(canvas) && player->IsPlaying(asset);
             })});
        !mapped) {
        return mapped;
    }

    return list.Map(SoundGraphEditorTogglePlaybackCommand,
                    {.execute = Delegate<void()>::CreateLambda(
                         [player, asset]() noexcept { player->Toggle(asset); }),
                     .canExecute = Delegate<bool()>::CreateLambda(canPlay)});
}

} // namespace

Result<SharedPtr<ui::CommandList>>
MakeSoundGraphEditorCommandList(Allocator& allocator,
                                const SoundGraphEditorCommandArgs& args) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    if (!args.set || args.bindings == nullptr || args.outputTypes.IsEmpty() ||
        (args.player != nullptr && args.asset.IsNull())) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto list =
        SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *args.set, *args.bindings);
    if (!list) {
        return Made::Failure(list.Error());
    }

    auto home = SharedPtr<SoundGraphHome>::TryMake(allocator, allocator, args.set, args.canvas);
    if (!home) {
        return Made::Failure(home.Error());
    }

    if (auto copied = home.Value()->outputTypes.TryAppend(args.outputTypes); !copied) {
        return Made::Failure(copied.Error());
    }

    const SharedPtr<SoundGraphHome> target = home.Value();
    Result<void> mapped = list.Value()->Map(
        SoundGraphEditorHomeCommand,
        {.execute = Delegate<void()>::CreateLambda([target]() noexcept {
             if (SharedPtr<GraphCanvas> canvas = LockOpenGraphCanvas(target->canvas)) {
                 (void)GoToGraphHome(*canvas, target->outputTypes.View());
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([target]() noexcept {
             return static_cast<bool>(LockOpenGraphCanvas(target->canvas));
         })});
    if (mapped) {
        mapped = list.Value()->Map(SoundGraphEditorCurveWiresCommand,
                                   GraphWireShapeAction(args.canvas, GraphWireShape::Curve));
    }

    if (mapped) {
        mapped = list.Value()->Map(SoundGraphEditorLineWiresCommand,
                                   GraphWireShapeAction(args.canvas, GraphWireShape::Line));
    }

    if (mapped && args.player != nullptr) {
        mapped = MapSoundGraphPlayback(*list.Value(), args);
    }

    if (!mapped) {
        return Made::Failure(mapped.Error());
    }

    return Made::Success(Move(list.Value()));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
