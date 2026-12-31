#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphAssetList.h"

#include "../AnimationGraphAssetMatch.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetPickerConfig.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_graph_asset_list {

constexpr TextLiteral TabText = Loc("AnimationGraphEditor.Tab.AssetBrowser", "Asset Browser");

} // namespace animation_graph_asset_list

Result<void> AnimationGraphAssetList::Start(AnimationGraphAssetListArgs&& args) noexcept {
    if (args_.assets != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.browsing == nullptr || args.assets == nullptr || !args.shaper || args.asset.IsNull() ||
        args.object.IsNull() || !args.open.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    return Result<void>::Success();
}

void AnimationGraphAssetList::Stop() noexcept {
    refresh_.Unbind();
    content_.Reset();
    args_ = {};
}

Result<void> AnimationGraphAssetList::AddTab(ui::DockManager& docks) noexcept {
    using namespace animation_graph_asset_list;
    if (args_.assets == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 생성기는 창보다 오래 남을 수 있다.
    auto added = docks.RegisterSpawner(
        AnimationGraphEditorAssetBrowserTab, Text(TabText), {}, ui::DockRole::Panel, true, true,
        ui::DockTabSpawner::CreateLambda(
            [weak = WeakPtr<AnimationGraphAssetList>(SharedFromThis())](
                Allocator& tabAllocator) noexcept -> Result<ui::DockTabViews> {
                using Views = Result<ui::DockTabViews>;
                const SharedPtr<AnimationGraphAssetList> self = weak.Lock();
                if (!self) {
                    return Views::Failure(ErrorCode::NotReady);
                }

                auto content = self->Content();
                if (!content) {
                    return Views::Failure(content.Error());
                }

                auto header = ui::MakeDockTabLabel(tabAllocator, self->args_.shaper, Text(TabText));
                return header ? Views::Success({.header = SharedPtr<ui::Element>(header.Value()),
                                                .content = Move(content.Value())})
                              : Views::Failure(header.Error());
            }));
    return added ? docks.SetTabIcon(AnimationGraphEditorAssetBrowserTab, ui::icons::BrowseContent)
                 : Move(added);
}

void AnimationGraphAssetList::Update(const ui::DockManager& docks) noexcept {
    if (!NeedsUpdate(docks)) {
        return;
    }

    listedIndex_ = args_.assets->Revision();
    listedSkeleton_ = ReadAnimationGraphSkeleton(args_.assets->Packages(), args_.object);
    refresh_.ExecuteIfBound();
}

bool AnimationGraphAssetList::NeedsUpdate(const ui::DockManager& docks) const noexcept {
    return content_ && docks.IsActiveInGroup(AnimationGraphEditorAssetBrowserTab) &&
           (args_.assets->Revision() != listedIndex_ ||
            ReadAnimationGraphSkeleton(args_.assets->Packages(), args_.object) != listedSkeleton_);
}

Result<SharedPtr<ui::Element>> AnimationGraphAssetList::Content() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (args_.assets == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    if (content_) {
        return Made::Success(content_);
    }

    listedIndex_ = args_.assets->Revision();
    listedSkeleton_ = ReadAnimationGraphSkeleton(args_.assets->Packages(), args_.object);
    const TypeId types[] = {ObjectTypeIdOf<AnimationClip>(), ObjectTypeIdOf<AnimationBlend>(),
                            ObjectTypeIdOf<AnimationComposition>(),
                            ObjectTypeIdOf<AnimationGraph>()};
    const SharedPtr<AnimationGraphAssetList> self = SharedFromThis();
    auto made = args_.browsing->MakeAssetPicker(
        {.types = types,
         .filter = AssetPickerFilter::CreateWeakLambda(
             self, [this](AssetId asset) noexcept { return Shows(asset); }),
         .view = AssetPickerViewMode::List,
         .focusSearch = false,
         .allowDragging = true,
         .refresh = &refresh_,
         .onConfirmed = AssetPickerCallback::CreateWeakLambda(
             self, [this](Span<const AssetId> chosen) noexcept {
                 for (const AssetId& asset : chosen) {
                     args_.open.ExecuteIfBound(asset);
                 }
             })});
    if (!made) {
        return made;
    }

    content_ = Move(made.Value());
    return Made::Success(content_);
}

bool AnimationGraphAssetList::Shows(AssetId asset) const noexcept {
    return args_.assets != nullptr && asset != args_.asset &&
           UsesAnimationSkeleton(args_.assets->Packages(), asset, listedSkeleton_);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
