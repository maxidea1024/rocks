#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphEditorCommands.h"

#include "Analyzers/SoundAnalyzerKind.h"
#include "SoundGraphEditorChecker.h"
#include "SoundGraphEditorPreferences.h"
#include "SoundPreviewPlayer.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorAudio/SoundGraphEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorActions.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral PlayErrorsText =
    Loc("SoundGraphEditor.PlayErrors", "The sound graph has errors and cannot be played.\n{Error}");
constexpr TextLiteral PlayWarningsText = Loc(
    "SoundGraphEditor.PlayWarnings", "The sound graph has warnings and may not play as intended.");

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

// Play의 상태 글이다. 문제가 없으면 비었다(명령 설명을 보인다).
Text DescribePlay(const SoundGraphEditorChecker& checker) noexcept {
    switch (checker.State()) {
    case SoundGraphCheckState::Errors:
        return Text::Format(PlayErrorsText, {{"Error", Text::FromValue(checker.Message())}});
    case SoundGraphCheckState::Warnings:
        return Text(PlayWarningsText);
    default:
        return Text();
    }
}

// 방금 한 편집의 오류를 놓치지 않게 밀린 검사를 먼저 끝낸다. 검사를 끝내지 못한 그래프는 재생기가
// 판단한다.
void PlayChecked(SoundPreviewPlayer& player, AssetId asset,
                 SoundGraphEditorChecker& checker) noexcept {
    if (checker.CheckNow() != SoundGraphCheckState::Errors) {
        player.Play(asset);
    }
}

Result<void> MapSoundGraphPlayback(ui::CommandList& list,
                                   const SoundGraphEditorCommandArgs& args) noexcept {
    SoundPreviewPlayer* player = args.player;
    const AssetId asset = args.asset;
    const WeakPtr<GraphCanvas> canvas = args.canvas;
    SoundGraphEditorChecker* checker = args.checker;
    if (auto mapped = list.Map(
            SoundGraphEditorPlayCommand,
            {.execute = Delegate<void()>::CreateLambda(
                 [player, asset, checker]() noexcept { PlayChecked(*player, asset, *checker); }),
             .canExecute = Delegate<bool()>::CreateLambda([canvas, checker]() noexcept {
                 return LockOpenGraphCanvas(canvas) &&
                        checker->State() != SoundGraphCheckState::Errors;
             }),
             .describe = Delegate<Text()>::CreateLambda([canvas, checker]() noexcept {
                 return LockOpenGraphCanvas(canvas) ? DescribePlay(*checker) : Text();
             })});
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

    return list.Map(
        SoundGraphEditorTogglePlaybackCommand,
        {.execute = Delegate<void()>::CreateLambda([player, asset, checker]() noexcept {
             if (player->IsPlaying(asset)) {
                 player->Stop();
             } else {
                 PlayChecked(*player, asset, *checker);
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([canvas, player, asset, checker]() noexcept {
             return LockOpenGraphCanvas(canvas) &&
                    (player->IsPlaying(asset) || checker->State() != SoundGraphCheckState::Errors);
         })});
}

// 분석기를 보이고 숨기는 명령이다.
Result<void> MapSoundAnalyzers(ui::CommandList& list,
                               const SoundGraphEditorCommandArgs& args) noexcept {
    struct Row {
        Guid command;
        SoundAnalyzerKind kind;
    };

    constexpr Row Rows[] = {
        {SoundGraphEditorShowMeterCommand, SoundAnalyzerKind::Meter},
        {SoundGraphEditorShowOscilloscopeCommand, SoundAnalyzerKind::Oscilloscope},
        {SoundGraphEditorShowSpectrumCommand, SoundAnalyzerKind::Spectrum},
        {SoundGraphEditorShowLoudnessCommand, SoundAnalyzerKind::Loudness},
        {SoundGraphEditorShowVectorscopeCommand, SoundAnalyzerKind::Vectorscope},
        {SoundGraphEditorShowSpectrogramCommand, SoundAnalyzerKind::Spectrogram}};
    SoundGraphEditorPreferences* preferences = args.preferences;
    const WeakPtr<GraphCanvas> canvas = args.canvas;
    for (const Row& row : Rows) {
        const SoundAnalyzerKind kind = row.kind;
        if (auto mapped = list.Map(
                row.command,
                {.execute = Delegate<void()>::CreateLambda([preferences, kind]() noexcept {
                     preferences->SetShowsAnalyzer(kind, !preferences->ShowsAnalyzer(kind));
                 }),
                 .canExecute = Delegate<bool()>::CreateLambda([canvas]() noexcept {
                     return static_cast<bool>(LockOpenGraphCanvas(canvas));
                 }),
                 .isChecked =
                     Delegate<bool()>::CreateLambda([canvas, preferences, kind]() noexcept {
                         return LockOpenGraphCanvas(canvas) && preferences->ShowsAnalyzer(kind);
                     })});
            !mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<SharedPtr<ui::CommandList>>
MakeSoundGraphEditorCommandList(Allocator& allocator,
                                const SoundGraphEditorCommandArgs& args) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    if (!args.set || args.bindings == nullptr || args.checker == nullptr ||
        args.preferences == nullptr || args.outputTypes.IsEmpty() ||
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

    if (mapped) {
        SoundGraphEditorPreferences* preferences = args.preferences;
        const WeakPtr<GraphCanvas> canvas = args.canvas;
        mapped = list.Value()->Map(
            SoundGraphEditorAnimateWiresCommand,
            {.execute = Delegate<void()>::CreateLambda([preferences]() noexcept {
                 preferences->SetAnimatesWires(!preferences->AnimatesWires());
             }),
             .canExecute = Delegate<bool()>::CreateLambda(
                 [canvas]() noexcept { return static_cast<bool>(LockOpenGraphCanvas(canvas)); }),
             .isChecked = Delegate<bool()>::CreateLambda([canvas, preferences]() noexcept {
                 return LockOpenGraphCanvas(canvas) && preferences->AnimatesWires();
             })});
    }

    if (mapped) {
        SoundGraphEditorChecker* checker = args.checker;
        const WeakPtr<GraphCanvas> canvas = args.canvas;
        mapped = list.Value()->Map(
            SoundGraphEditorRefreshPatchNodesCommand,
            {.execute = Delegate<void()>::CreateLambda(
                 [checker]() noexcept { checker->RequestPatchRefresh(); }),
             .canExecute = Delegate<bool()>::CreateLambda([canvas, checker]() noexcept {
                 return LockOpenGraphCanvas(canvas) && checker->CanRefreshPatches();
             })});
    }

    if (mapped && args.player != nullptr) {
        mapped = MapSoundGraphPlayback(*list.Value(), args);
        if (mapped) {
            mapped = MapSoundAnalyzers(*list.Value(), args);
        }
    }

    if (!mapped) {
        return Made::Failure(mapped.Error());
    }

    return Made::Success(Move(list.Value()));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
