#include <SkeletonView/RelatedAssetBar.h>

#include "RelatedAssetSlotView.h"
#include "SkeletonViewLog.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetPickerConfig.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <SkeletonView/RelatedAssetHistory.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace related_asset_bar_file {

namespace {

constexpr TextLiteral ActionsHeading = Loc("RelatedAssets.Menu.Actions", "Asset Actions");
constexpr TextLiteral ShowInBrowserText =
    Loc("RelatedAssets.Menu.ShowInBrowser", "Show In Asset Browser");
constexpr TextLiteral ShowInBrowserToolTipText =
    Loc("RelatedAssets.Menu.ShowInBrowserToolTip", "Show this asset in the asset browser.");
constexpr TextLiteral SelectHeading = Loc("RelatedAssets.Menu.Select", "Select Asset");

// 메뉴 안 에셋 선택기의 크기다(UE SAssetShortcut).
constexpr Vec2 PickerSize{300.0f, 600.0f};

constexpr RelatedAssetKind AllKinds[] = {
    RelatedAssetKind::Skeleton, RelatedAssetKind::SkeletalMesh, RelatedAssetKind::Animation,
    RelatedAssetKind::AnimationGraph, RelatedAssetKind::PhysicsAsset};

// 칸의 아이콘을 정하는 형식이다. 애니메이션 칸은 보이는 에셋의 종류와 관계없이 클립이다.
TypeId IconTypeOf(RelatedAssetKind kind) noexcept {
    switch (kind) {
    case RelatedAssetKind::Skeleton:
        return ObjectTypeIdOf<Skeleton>();
    case RelatedAssetKind::SkeletalMesh:
        return ObjectTypeIdOf<SkeletalMesh>();
    case RelatedAssetKind::Animation:
        return ObjectTypeIdOf<AnimationClip>();
    case RelatedAssetKind::AnimationGraph:
        return ObjectTypeIdOf<AnimationGraph>();
    case RelatedAssetKind::PhysicsAsset:
        return ObjectTypeIdOf<PhysicsAsset>();
    }

    return TypeId{};
}

// 고르는 목록에 보일 형식이다. 파생도 보인다.
TypeId PickerTypeOf(RelatedAssetKind kind) noexcept {
    return kind == RelatedAssetKind::Animation ? ObjectTypeIdOf<AnimationAsset>()
                                               : IconTypeOf(kind);
}

StringView NameOf(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/') {
        --at;
    }

    return path.SliceBytes(at, path.ByteCount() - at);
}

// 메뉴 안의 element가 있는 창의 메뉴를 닫는다.
void CloseMenus(const WeakPtr<ui::SizeBox>& inMenu) noexcept {
    const SharedPtr<ui::SizeBox> element = inMenu.Lock();
    if (ui::Application* const app = element ? ui::Application::Find(*element) : nullptr) {
        app->DismissPopups();
    }
}

} // namespace

} // namespace related_asset_bar_file

using namespace related_asset_bar_file;

Result<SharedPtr<RelatedAssetBar>> RelatedAssetBar::Make(Allocator& allocator,
                                                         RelatedAssetBarArgs&& args) noexcept {
    using BarResult = Result<SharedPtr<RelatedAssetBar>>;
    if (args.packages == nullptr || args.types == nullptr || args.kinds == nullptr ||
        args.history == nullptr || !args.shaper || !args.subject.IsBound()) {
        return BarResult::Failure(ErrorCode::InvalidArgument);
    }

    auto bar = SharedPtr<RelatedAssetBar>::TryMake(allocator, allocator);
    if (!bar) {
        return bar;
    }

    bar.Value()->args_ = Move(args);
    if (auto built = bar.Value()->Build(bar.Value()); !built) {
        return BarResult::Failure(built.Error());
    }

    return bar;
}

RelatedAssetBar::RelatedAssetBar(Allocator& allocator) noexcept
    : ui::Frame(allocator), allocator_(allocator), views_(allocator) {
}

RelatedAssetBar::~RelatedAssetBar() noexcept = default;

Result<void> RelatedAssetBar::Build(const SharedPtr<RelatedAssetBar>& self) noexcept {
    self_ = WeakPtr<RelatedAssetBar>(self);
    auto finder = UniquePtr<RelatedAssetFinder>::TryMake(allocator_, allocator_, *args_.history);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!finder || !row) {
        return Result<void>::Failure(!finder ? finder.Error() : row.Error());
    }

    finder_ = Move(finder.Value());
    row_ = Move(row.Value());
    Result<void> built = SetStyleBrush(ui::StyleBrush::None());
    for (const RelatedAssetKind kind : AllKinds) {
        if (built) {
            built = AddSlotView(kind, self);
        }
    }

    if (built) {
        built = TryAddChild(row_);
    }

    if (built) {
        // 창이 열렸다. 다른 창의 줄이 이 에셋을 기억한다.
        args_.history->Record(args_.subject.Execute().asset);
        Refresh();
    }

    return built;
}

Result<void> RelatedAssetBar::AddSlotView(RelatedAssetKind kind,
                                          const SharedPtr<RelatedAssetBar>& self) noexcept {
    auto view = UniquePtr<RelatedAssetSlotView>::TryMake(allocator_, allocator_, kind);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    const WeakPtr<RelatedAssetBar> weak(self);
    Result<void> built = view.Value()->Build(
        args_.shaper, Delegate<void()>::CreateLambda([weak, kind]() noexcept {
            if (const SharedPtr<RelatedAssetBar> bar = weak.Lock()) {
                bar->OpenShown(kind);
            }
        }),
        ui::MenuAnchor::MenuFactory::CreateLambda([weak, kind]() noexcept {
            const SharedPtr<RelatedAssetBar> bar = weak.Lock();
            return bar ? bar->MakeMenu(kind)
                       : Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        }));
    if (built) {
        // UE 칸 여백 (0, 4, 16, 4)의 오른쪽이다. 위아래는 툴바 줄이 가운데로 맞춘다.
        built = row_->TryAddSlot(view.Value()->Root(),
                                 {.after = ui::DefaultStyleMetrics().spacing.xLarge,
                                  .alignment = ui::StackAlignment::Center});
    }

    if (!built) {
        return built;
    }

    return views_.TryPushBack(Move(view.Value()));
}

Result<void> RelatedAssetBar::Arrange(const ui::Geometry& geometry) noexcept {
    StartPolling();
    return Frame::Arrange(geometry);
}

void RelatedAssetBar::StartPolling() noexcept {
    if (poll_ || released_) {
        return;
    }

    ui::Application* const app = ui::Application::Find(*this);
    const SharedPtr<RelatedAssetBar> self = self_.Lock();
    if (app == nullptr || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { Refresh(); }));
    if (!timer) {
        Log::Warning(LogSkeletonView, "The related asset bar cannot follow its assets ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    poll_ = Move(timer.Value());
}

void RelatedAssetBar::Refresh() noexcept {
    const AssetIndex* const index = released_ ? nullptr : args_.packages->Index();
    if (index == nullptr) {
        return;
    }

    const RelatedAssetSubject subject = args_.subject.Execute();
    const auto changed = finder_->Refresh(*index, *args_.types, subject);
    if (!changed) {
        Log::Warning(LogSkeletonView, "The related assets could not be found ({Error})",
                     ErrorCodeName(changed.Error()));
    }

    const bool isStale = !hasShown_ || indexRevision_ != index->Revision() ||
                         kindsRevision_ != args_.kinds->Revision() || !(subject_ == subject);
    if (isStale || (changed && changed.Value())) {
        hasShown_ = true;
        indexRevision_ = index->Revision();
        kindsRevision_ = args_.kinds->Revision();
        subject_ = subject;
        ShowSlots();
    }

    for (const UniquePtr<RelatedAssetSlotView>& view : views_) {
        const RelatedAssetSlot* const slot = view->IsShown() ? FindSlot(view->Kind()) : nullptr;
        const EditorPackageInfo* const package =
            slot != nullptr ? args_.packages->Find(slot->shown) : nullptr;
        view->SetUnsaved(package != nullptr && package->dirty);
    }
}

void RelatedAssetBar::ShowSlots() noexcept {
    for (const UniquePtr<RelatedAssetSlotView>& view : views_) {
        ShowSlot(*view);
    }
}

void RelatedAssetBar::ShowSlot(RelatedAssetSlotView& view) noexcept {
    const RelatedAssetSlot* const slot = FindSlot(view.Kind());
    const bool isOwn = slot != nullptr && slot->shown == subject_.asset;
    if (slot == nullptr || (!isOwn && !args_.kinds->CanOpen(TypeOf(slot->shown)))) {
        view.Hide();
        return;
    }

    // 저장하기 전의 에셋은 색인에 없다.
    StringView path;
    if (const auto entry = args_.packages->Index()->FindById(slot->shown); entry) {
        path = entry.Value()->path.View();
    } else if (const EditorPackageInfo* const package = args_.packages->Find(slot->shown)) {
        path = package->logicalPath.View();
    }

    const AssetKindDesc* const kind = args_.kinds->Find(IconTypeOf(view.Kind()));
    const auto shown = view.Show({.name = NameOf(path),
                                  .path = path,
                                  .icon = kind != nullptr ? kind->icon : ui::VectorImageKey{},
                                  .tint = kind != nullptr ? kind->tint : ui::ThemeSlot::Foreground,
                                  .isOwn = isOwn,
                                  .hasMenu = slot->count > 1});
    if (!shown) {
        Log::Warning(LogSkeletonView, "A related asset could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
        view.Hide();
    }
}

const RelatedAssetSlot* RelatedAssetBar::FindSlot(RelatedAssetKind kind) const noexcept {
    for (const RelatedAssetSlot& slot : finder_->Slots()) {
        if (slot.kind == kind) {
            return &slot;
        }
    }

    return nullptr;
}

const RelatedAssetSlotView* RelatedAssetBar::ShownView(RelatedAssetKind kind) const noexcept {
    for (const UniquePtr<RelatedAssetSlotView>& view : views_) {
        if (view->Kind() == kind && view->IsShown()) {
            return view.Get();
        }
    }

    return nullptr;
}

ui::CheckBox* RelatedAssetBar::OpenButton(RelatedAssetKind kind) const noexcept {
    const RelatedAssetSlotView* const view = ShownView(kind);
    return view != nullptr ? view->OpenButton().Get() : nullptr;
}

ui::ComboButton* RelatedAssetBar::MenuButton(RelatedAssetKind kind) const noexcept {
    const RelatedAssetSlotView* const view = ShownView(kind);
    return view != nullptr && view->HasMenu() ? view->MenuButton().Get() : nullptr;
}

bool RelatedAssetBar::ShowsUnsaved(RelatedAssetKind kind) const noexcept {
    const RelatedAssetSlotView* const view = ShownView(kind);
    return view != nullptr && view->IsUnsaved();
}

TypeId RelatedAssetBar::TypeOf(AssetId asset) const noexcept {
    if (asset == subject_.asset) {
        return subject_.type;
    }

    const auto entry = args_.packages->Index()->FindById(asset);
    return entry ? entry.Value()->type : TypeId{};
}

void RelatedAssetBar::OpenShown(RelatedAssetKind kind) noexcept {
    const RelatedAssetSlot* const slot = released_ ? nullptr : FindSlot(kind);
    if (slot != nullptr) {
        Open(slot->shown);
    }
}

void RelatedAssetBar::Open(AssetId asset) noexcept {
    if (released_ || asset.IsNull() || asset == subject_.asset) {
        return;
    }

    // 여는 쪽이 실패를 알린다. 종류가 없어진 때만 알리는 쪽이 없다. 여는 동안 이 창이 닫힐 수 있어
    // 기록을 먼저 쥔다.
    RelatedAssetHistory& history = *args_.history;
    if (const auto opened = args_.kinds->Open(TypeOf(asset), asset); !opened) {
        if (opened.Error() == ErrorCode::NotFound) {
            Log::Warning(LogSkeletonView, "The related asset {Asset} has no editor to open it",
                         asset);
        }

        return;
    }

    history.Record(asset);
}

Result<SharedPtr<ui::Element>> RelatedAssetBar::MakeMenu(RelatedAssetKind kind) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const RelatedAssetSlot* const slot = released_ ? nullptr : FindSlot(kind);
    ui::ComboButton* const anchor = MenuButton(kind);
    if (slot == nullptr || anchor == nullptr) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *anchor, args_.shaper, *anchor);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    const AssetId shown = slot->shown;
    ui::MenuBuilder menu(context.Value(), anchor);
    menu.BeginSection(Text(ActionsHeading));
    menu.AddEntry(Text(ShowInBrowserText),
                  {.execute = Delegate<void()>::CreateLambda([weak = self_, shown]() noexcept {
                       if (const SharedPtr<RelatedAssetBar> bar = weak.Lock()) {
                           bar->ShowInBrowser(shown);
                       }
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda([weak = self_]() noexcept {
                       const SharedPtr<RelatedAssetBar> bar = weak.Lock();
                       return bar && !bar->released_ && bar->args_.browsing != nullptr;
                   }),
                   .icon = ui::icons::BrowseContent,
                   .toolTip = Text(ShowInBrowserToolTipText)});
    if (args_.browsing != nullptr && args_.browsing->CanMakeAssetPicker()) {
        if (auto added = AddPicker(menu, kind, shown); !added) {
            return ElementResult::Failure(added.Error());
        }
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

Result<void> RelatedAssetBar::AddPicker(ui::MenuBuilder& menu, RelatedAssetKind kind,
                                        AssetId shown) noexcept {
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    // 메뉴를 닫으면 이 함수를 쥔 선택기도 사라질 수 있다. 쓸 것을 먼저 옮겨 둔다.
    const auto choose = [weak = self_, inMenu = WeakPtr<ui::SizeBox>(box.Value())](
                            Span<const AssetId> chosen) noexcept {
        const SharedPtr<RelatedAssetBar> bar = weak.Lock();
        if (!bar || chosen.IsEmpty()) {
            // 검색 글을 고치면 고른 것이 비기도 한다.
            return;
        }

        const AssetId asset = chosen[0];
        CloseMenus(inMenu);
        bar->Open(asset);
    };
    const TypeId types[] = {PickerTypeOf(kind)};
    auto picker = args_.browsing->MakeAssetPicker(
        {.types = types,
         .filter = AssetPickerFilter::CreateLambda([weak = self_, kind](AssetId asset) noexcept {
             const SharedPtr<RelatedAssetBar> bar = weak.Lock();
             return bar && bar->finder_->IsRelated(kind, asset);
         }),
         .selection = AssetPickerSelectionMode::Single,
         .view = AssetPickerViewMode::List,
         .initialSelection = shown,
         .onSelected = AssetPickerCallback::CreateLambda(choose),
         .onConfirmed = AssetPickerCallback::CreateLambda(choose)});
    if (!picker) {
        return Result<void>::Failure(picker.Error());
    }

    Result<void> built = box.Value()->TryAddChild(picker.Value());
    if (built) {
        built = box.Value()->SetWidthOverride(PickerSize.x);
    }

    if (built) {
        built = box.Value()->SetHeightOverride(PickerSize.y);
    }

    if (built) {
        menu.BeginSection(Text(SelectHeading));
        menu.AddWidget(Text(), SharedPtr<ui::Element>(box.Value()));
    }

    return built;
}

void RelatedAssetBar::ShowInBrowser(AssetId asset) const noexcept {
    if (released_ || args_.browsing == nullptr) {
        return;
    }

    if (const auto shown = args_.browsing->ShowAsset(asset); !shown) {
        Log::Warning(LogSkeletonView,
                     "The related asset {Asset} could not be shown in the asset browser ({Error})",
                     asset, ErrorCodeName(shown.Error()));
    }
}

void RelatedAssetBar::Release() noexcept {
    released_ = true;
    poll_ = {};
    args_.subject.Unbind();
}

} // namespace rocks::editor
