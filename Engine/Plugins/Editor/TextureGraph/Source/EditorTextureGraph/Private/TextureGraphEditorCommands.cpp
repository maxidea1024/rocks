#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureGraphEditorCommands.h"

#include "TextureGraphPreviews.h"

#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <EditorTextureGraph/TextureGraphEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorActions.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

struct ChannelCommand {
    Guid id;
    TexturePreviewChannel channel;
};

constexpr ChannelCommand ChannelCommands[] = {
    {TextureGraphEditorColorChannelCommand, TexturePreviewChannel::Color},
    {TextureGraphEditorRedChannelCommand, TexturePreviewChannel::Red},
    {TextureGraphEditorGreenChannelCommand, TexturePreviewChannel::Green},
    {TextureGraphEditorBlueChannelCommand, TexturePreviewChannel::Blue},
    {TextureGraphEditorAlphaChannelCommand, TexturePreviewChannel::Alpha}};

using KeptArgs = SharedPtr<TextureGraphEditorCommandArgs>;

Delegate<bool()> WhenOpen(const KeptArgs& kept) noexcept {
    return Delegate<bool()>::CreateLambda(
        [kept]() noexcept { return static_cast<bool>(LockOpenGraphCanvas(kept->canvas)); });
}

Result<void> MapChannels(ui::CommandList& list, const KeptArgs& kept) noexcept {
    for (const ChannelCommand& row : ChannelCommands) {
        const TexturePreviewChannel channel = row.channel;
        auto mapped = list.Map(
            row.id, {.execute = Delegate<void()>::CreateLambda([kept, channel]() noexcept {
                         if (const auto previews = kept->previews.Lock()) {
                             previews->SetChannel(channel);
                         }
                     }),
                     .canExecute = WhenOpen(kept),
                     .isChecked = Delegate<bool()>::CreateLambda([kept, channel]() noexcept {
                         const auto previews = kept->previews.Lock();
                         return previews && previews->Channel() == channel;
                     })});
        if (!mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

Result<void> MapUpdates(ui::CommandList& list, const KeptArgs& kept) noexcept {
    if (auto mapped = list.Map(TextureGraphEditorAutoUpdateCommand,
                               {.execute = Delegate<void()>::CreateLambda([kept]() noexcept {
                                    if (const auto previews = kept->previews.Lock()) {
                                        previews->SetAutoUpdate(!previews->IsAutoUpdate());
                                    }
                                }),
                                .canExecute = WhenOpen(kept),
                                .isChecked = Delegate<bool()>::CreateLambda([kept]() noexcept {
                                    const auto previews = kept->previews.Lock();
                                    return previews && previews->IsAutoUpdate();
                                })});
        !mapped) {
        return mapped;
    }

    return list.Map(TextureGraphEditorUpdateCommand,
                    {.execute = Delegate<void()>::CreateLambda([kept]() noexcept {
                         if (const auto previews = kept->previews.Lock()) {
                             previews->RequestUpdate();
                         }
                     }),
                     .canExecute = WhenOpen(kept)});
}

} // namespace

Result<SharedPtr<ui::CommandList>>
MakeTextureGraphEditorCommandList(Allocator& allocator,
                                  TextureGraphEditorCommandArgs&& args) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    if (!args.set || args.bindings == nullptr || !args.exportTextures.IsBound()) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    // 목록은 셋을 참조로만 쥐므로 명령이 재료를 통째로 살려 둔다.
    const ui::BindingManager& bindings = *args.bindings;
    auto shared = SharedPtr<TextureGraphEditorCommandArgs>::TryMake(allocator, Move(args));
    if (!shared) {
        return Made::Failure(shared.Error());
    }

    const SharedPtr<TextureGraphEditorCommandArgs> kept = shared.Value();
    auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, *kept->set, bindings);
    if (!list) {
        return Made::Failure(list.Error());
    }

    const auto isOpen = [kept]() noexcept {
        return static_cast<bool>(LockOpenGraphCanvas(kept->canvas));
    };
    Result<void> mapped =
        list.Value()->Map(TextureGraphEditorExportCommand,
                          {.execute = Delegate<void()>::CreateLambda(
                               [kept]() noexcept { kept->exportTextures.Execute(); }),
                           .canExecute = Delegate<bool()>::CreateLambda(isOpen)});
    if (mapped) {
        mapped = list.Value()->Map(
            TextureGraphEditorHomeCommand,
            {.execute = Delegate<void()>::CreateLambda([kept]() noexcept {
                 if (const SharedPtr<GraphCanvas> canvas = LockOpenGraphCanvas(kept->canvas)) {
                     (void)GoToGraphHome(*canvas, Span<const Name>(&kept->outputType, 1));
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda(isOpen)});
    }

    if (mapped) {
        mapped = list.Value()->Map(TextureGraphEditorCurveWiresCommand,
                                   GraphWireShapeAction(kept->canvas, GraphWireShape::Curve));
    }

    if (mapped) {
        mapped = list.Value()->Map(TextureGraphEditorLineWiresCommand,
                                   GraphWireShapeAction(kept->canvas, GraphWireShape::Line));
    }

    if (mapped) {
        mapped = list.Value()->Map(
            TextureGraphEditorTilePreviewCommand,
            {.execute = Delegate<void()>::CreateLambda([kept]() noexcept {
                 if (const SharedPtr<TextureGraphPreviews> previews = kept->previews.Lock()) {
                     previews->SetTiled(!previews->IsTiled());
                 }
             }),
             .canExecute = Delegate<bool()>::CreateLambda(isOpen),
             .isChecked = Delegate<bool()>::CreateLambda([kept]() noexcept {
                 const SharedPtr<TextureGraphPreviews> previews = kept->previews.Lock();
                 return previews && previews->IsTiled();
             })});
    }

    if (mapped) {
        mapped = MapChannels(*list.Value(), kept);
    }

    if (mapped) {
        mapped = MapUpdates(*list.Value(), kept);
    }

    return mapped ? Made::Success(Move(list.Value())) : Made::Failure(mapped.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
