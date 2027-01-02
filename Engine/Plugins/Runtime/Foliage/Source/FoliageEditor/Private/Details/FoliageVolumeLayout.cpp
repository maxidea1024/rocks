#include "FoliageVolumeLayout.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorWorldService.h"
#include "../Volumes/FoliageSpawnText.h"
#include "../Volumes/FoliageVolumeSession.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectHandle.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks {

// 등록을 놓으면 service가 null이 된다.
struct FoliageVolumeLink {
    FoliageEditorWorldService* service = nullptr;
};

namespace {

constexpr float VolumeButtonGap = 4.0f;

constexpr TextLiteral SimulationName = Loc("Foliage.Volume.Simulation", "Simulation");
constexpr TextLiteral SimulationToolTip =
    Loc("Foliage.Volume.SimulationToolTip", "Plants or removes the foliage of this volume");
constexpr TextLiteral ResimulateText = Loc("Foliage.Volume.Resimulate", "Resimulate");
constexpr TextLiteral ResimulateToolTip =
    Loc("Foliage.Volume.ResimulateToolTip",
        "Grow the forest of the volume again and plant what changed");
constexpr TextLiteral ClearText = Loc("Foliage.Volume.Clear", "Clear");
constexpr TextLiteral ClearToolTip =
    Loc("Foliage.Volume.ClearToolTip", "Remove all foliage that the volume planted");

// 단추 하나가 하는 일이다.
enum class VolumeAction : uint8 {
    Resimulate,
    Clear
};

// 세부 정보의 대상이다. 줄의 칸이 나눠 쥔다.
struct VolumeTargets {
    SharedPtr<FoliageVolumeLink> link;
    Array<ObjectHandle> volumes{FoliageAllocator()};
    // 칸을 만드는 재료다.
    editor::InspectorRowUi ui;

    FoliageVolumeSession* Session() const noexcept {
        return link->service != nullptr ? link->service->Volumes() : nullptr;
    }

    FoliageVolumeBlock Block(VolumeAction action) const noexcept {
        FoliageVolumeSession* const session = Session();
        if (session == nullptr) {
            return FoliageVolumeBlock::LevelLocked;
        }

        return action == VolumeAction::Resimulate ? session->RespawnBlock(volumes.View())
                                                  : session->ClearBlock(volumes.View());
    }

    void Run(VolumeAction action) const noexcept {
        FoliageVolumeSession* const session = Session();
        if (session == nullptr) {
            return;
        }

        if (action == VolumeAction::Resimulate) {
            session->Respawn(volumes.View());
        } else {
            session->Clear(volumes.View());
        }
    }
};

Text VolumeActionToolTip(VolumeAction action, FoliageVolumeBlock block) noexcept {
    if (block != FoliageVolumeBlock::None) {
        return FoliageVolumeBlockText(block);
    }

    return Text(action == VolumeAction::Resimulate ? ResimulateToolTip : ClearToolTip);
}

Result<SharedPtr<ui::Element>> MakeVolumeButton(Allocator& allocator,
                                                const SharedPtr<const VolumeTargets>& targets,
                                                VolumeAction action) noexcept {
    using Out = Result<SharedPtr<ui::Element>>;
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator, allocator, targets->ui.shaper);
    if (!button) {
        return Out::Failure(button.Error());
    }

    ui::ActionButton& made = *button.Value();
    auto built = made.Initialize(
        {.text = Text(action == VolumeAction::Resimulate ? ResimulateText : ClearText),
         .onClicked =
             Delegate<void()>::CreateLambda([targets, action]() noexcept { targets->Run(action); }),
         .fontSize = targets->ui.fontSize});
    if (built) {
        built = made.BindEnabled(Delegate<bool()>::CreateLambda([targets, action]() noexcept {
            return targets->Block(action) == FoliageVolumeBlock::None;
        }));
    }

    if (built) {
        // 꺼진 까닭은 열 때의 것이다.
        built = made.SetToolTipFactory(ui::Element::ToolTipFactory::CreateLambda(
            [&made, &allocator, targets, action]() noexcept {
                return ui::MakeTextToolTip(made, allocator, targets->ui.shaper,
                                           VolumeActionToolTip(action, targets->Block(action)));
            }));
    }

    return built ? Out::Success(button.Value()) : Out::Failure(built.Error());
}

Result<SharedPtr<ui::Element>>
MakeVolumeCell(Allocator& allocator, const SharedPtr<const VolumeTargets>& targets) noexcept {
    using Out = Result<SharedPtr<ui::Element>>;
    auto stack = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!stack) {
        return Out::Failure(stack.Error());
    }

    for (const VolumeAction action : {VolumeAction::Resimulate, VolumeAction::Clear}) {
        auto button = MakeVolumeButton(allocator, targets, action);
        if (!button) {
            return button;
        }

        auto added = stack.Value()->TryAddSlot(
            button.Value(), {.before = action == VolumeAction::Resimulate ? 0.0f : VolumeButtonGap,
                             .alignment = ui::StackAlignment::Center});
        if (!added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(stack.Value());
}

} // namespace

FoliageVolumeLayout::~FoliageVolumeLayout() noexcept {
    Release();
}

Result<void> FoliageVolumeLayout::Register(editor::InspectorClassLayouts& layouts,
                                           FoliageEditorWorldService& service) noexcept {
    if (layouts_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto link = SharedPtr<FoliageVolumeLink>::TryMake(FoliageAllocator());
    if (!link) {
        return Result<void>::Failure(link.Error());
    }

    link.Value()->service = &service;
    if (auto registered = layouts.Register(
            ObjectTypeIdOf<FoliageVolume>(), Owner,
            editor::InspectorClassLayoutCall::CreateRaw(this, &FoliageVolumeLayout::Layout));
        !registered) {
        return registered;
    }

    layouts_ = &layouts;
    link_ = Move(link.Value());
    return Result<void>::Success();
}

void FoliageVolumeLayout::Release() noexcept {
    if (layouts_ == nullptr) {
        return;
    }

    (void)layouts_->UnregisterOwner(Owner);
    link_->service = nullptr;
    link_.Reset();
    layouts_ = nullptr;
}

Result<void> FoliageVolumeLayout::Layout(editor::InspectorLayoutBuilder& layout) noexcept {
    if (auto raised = layout.EditCategory(Category, editor::InspectorCategoryPriority::Important);
        !raised || !layout.RowUi().shaper) {
        return raised;
    }

    auto targets = SharedPtr<VolumeTargets>::TryMake(FoliageAllocator());
    if (!targets) {
        return Result<void>::Failure(targets.Error());
    }

    targets.Value()->link = link_;
    targets.Value()->ui = layout.RowUi();
    if (auto kept = targets.Value()->volumes.TryAppend(layout.Targets()); !kept) {
        return kept;
    }

    editor::InspectorCustomRow row;
    row.tag = RowTag;
    row.name = Text(SimulationName);
    row.toolTip = Text(SimulationToolTip);
    row.editsTargets = true;
    row.makeValue = editor::InspectorRowFactory::CreateLambda(
        [shared = SharedPtr<const VolumeTargets>(targets.Value())](Allocator& cells) noexcept {
            return MakeVolumeCell(cells, shared);
        });
    return layout.AddCustomRow(Category, Move(row));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
