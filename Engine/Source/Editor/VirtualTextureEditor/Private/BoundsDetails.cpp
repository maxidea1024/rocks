// 범위를 옮기는 버튼들의 Inspector 배치(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "BoundsActions.h"
#include "BoundsCopyAxes.h"
#include "BoundsDetails.h"
#include "ButtonCell.h"
#include "VirtualTextureEditorAllocator.h"
#include "VirtualTextureEditorLog.h"
#include "VirtualTextureNotice.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Inspector/InspectorClassLayout.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/Editor/BoundsCopyComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.generated.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.h>

namespace rocks::editor {

namespace {

constexpr StringView BoundsDetailsOwner("VirtualTextureEditorBounds");
constexpr StringView BoundsCategory("Transform From Bounds");
// 버튼과 체크 상자 사이의 간격이다.
constexpr float BoundsRowGap = 8.0f;

} // namespace

// --- 등록

Result<void> BoundsDetails::Register(InspectorClassLayouts& layouts) noexcept {
    Unregister();
    layouts_ = &layouts;
    auto added =
        layouts.Register(GeneratedType<VirtualTextureVolumeComponent>::Id(), BoundsDetailsOwner,
                         InspectorClassLayoutCall::CreateRaw(this, &BoundsDetails::LayoutVolume));
    if (added) {
        added =
            layouts.Register(GeneratedType<BoundsCopyComponent>::Id(), BoundsDetailsOwner,
                             InspectorClassLayoutCall::CreateRaw(this, &BoundsDetails::LayoutCopy));
    }

    if (!added) {
        Unregister();
    }

    return added;
}

void BoundsDetails::Unregister() noexcept {
    if (layouts_ != nullptr) {
        (void)layouts_->UnregisterOwner(BoundsDetailsOwner);
        layouts_ = nullptr;
    }
}

bool BoundsDetails::IsOpen(const ObjectRegistry& registry) const noexcept {
    World* const world = services_.OpenWorld();
    return world != nullptr && &world->Objects() == &registry;
}

// --- 배치

Result<void> BoundsDetails::LayoutVolume(InspectorLayoutBuilder& layout) noexcept {
    if (!IsOpen(layout.Registry())) {
        return Result<void>::Success();
    }

    auto targets = Targets::TryMake(allocator_, VirtualTextureEditorAllocator());
    if (!targets) {
        return Result<void>::Failure(targets.Error());
    }

    if (auto copied = targets.Value()->TryAppend(layout.Targets()); !copied) {
        return copied;
    }

    return AddButton(layout, targets.Value(), BoundsCategory, "SetBounds",
                     BoundsAction::SetVolumeBounds, AddExtras());
}

Result<void> BoundsDetails::LayoutCopy(InspectorLayoutBuilder& layout) noexcept {
    if (!IsOpen(layout.Registry())) {
        return Result<void>::Success();
    }

    auto targets = Targets::TryMake(allocator_, VirtualTextureEditorAllocator());
    if (!targets) {
        return Result<void>::Failure(targets.Error());
    }

    auto added = targets.Value()->TryAppend(layout.Targets());
    for (const StringView& field : BoundsCopyAxes::FieldNames) {
        added = added ? layout.HideField(field) : Move(added);
    }

    if (added) {
        added = AddButton(layout, targets.Value(), BoundsCategory, "CopyRotation",
                          BoundsAction::CopyRotation, AddExtras());
    }

    if (!added) {
        return added;
    }

    auto checks = MakeAxisChecks(layout, targets.Value());
    return checks ? AddButton(layout, targets.Value(), BoundsCategory, "CopyBounds",
                              BoundsAction::CopyBounds, Move(checks.Value()))
                  : Result<void>::Failure(checks.Error());
}

Result<void> BoundsDetails::AddButton(InspectorLayoutBuilder& layout, const Targets& targets,
                                      StringView category, StringView tag, BoundsAction action,
                                      AddExtras&& extras) noexcept {
    const WeakPtr<BoundsDetails> weak = WeakFromThis();
    const ObjectRegistry* const registry = &layout.Registry();
    ButtonCell cell;
    cell.name =
        Delegate<Text()>::CreateLambda([action]() noexcept { return BoundsActionName(action); });
    cell.press = Delegate<void()>::CreateLambda([weak, registry, targets, action]() noexcept {
        if (const SharedPtr<BoundsDetails> self = weak.Lock()) {
            self->Press(*registry, action, targets->View());
        }
    });
    cell.canPress = Delegate<bool()>::CreateLambda([weak, registry, targets, action]() noexcept {
        const SharedPtr<BoundsDetails> self = weak.Lock();
        return self && self->CanPress(*registry, action, targets->View());
    });
    cell.addExtras = Move(extras);
    auto makeValue = MakeButtonCell(allocator_, layout.RowUi(), Move(cell));
    if (!makeValue) {
        return Result<void>::Failure(makeValue.Error());
    }

    InspectorCustomRow row;
    row.tag = tag;
    row.name = BoundsActionName(action);
    row.toolTip = BoundsActionToolTip(action);
    row.editsTargets = true;
    row.enabled = Delegate<bool()>::CreateLambda([weak, registry]() noexcept {
        const SharedPtr<BoundsDetails> self = weak.Lock();
        return self && self->IsOpen(*registry);
    });
    row.makeValue = Move(makeValue.Value());
    return layout.AddCustomRow(category, Move(row));
}

Result<BoundsDetails::AddExtras> BoundsDetails::MakeAxisChecks(const InspectorLayoutBuilder& layout,
                                                               const Targets& targets) noexcept {
    return AddExtras::TryCreateLambda(
        allocator_,
        [weak = WeakPtr<BoundsDetails>(WeakFromThis()), registry = &layout.Registry(), targets,
         shaper = layout.RowUi().shaper, fontSize = layout.RowUi().fontSize](
            Allocator& allocator, ui::StackPanel& stack) noexcept -> Result<void> {
            for (usize axis = 0; axis < BoundsCopyAxes::AxisCount; ++axis) {
                auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
                auto label = ui::MakePlainLabel(
                    allocator, shaper, Text::FromValue(BoundsCopyAxes::AxisNames[axis]), fontSize);
                if (!check || !label) {
                    return Result<void>::Failure(!check ? check.Error() : label.Error());
                }

                if (auto added = check.Value()->AddLabel(label.Value()); !added) {
                    return added;
                }

                check.Value()->BindState(Delegate<ui::CheckState()>::CreateLambda(
                    [weak, registry, targets, axis]() noexcept {
                        const SharedPtr<BoundsDetails> self = weak.Lock();
                        return self && self->IsOpen(*registry)
                                   ? BoundsCopyAxes::Read(*self->services_.OpenWorld(),
                                                          targets->View(), axis)
                                   : ui::CheckState::Indeterminate;
                    }));
                check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
                    [weak, registry, targets, axis](ui::CheckState state) noexcept {
                        const SharedPtr<BoundsDetails> self = weak.Lock();
                        if (!self || !self->IsOpen(*registry)) {
                            return;
                        }

                        auto written = BoundsCopyAxes::Write(
                            *self->services_.OpenWorld(), *self->services_.OpenHistory(),
                            targets->View(), axis, state != ui::CheckState::Unchecked);
                        if (!written) {
                            Log::Warning(
                                LogVirtualTextureEditor,
                                "The axis {Axis} of Copy Bounds could not be changed: {Error}",
                                BoundsCopyAxes::AxisNames[axis], ErrorCodeName(written.Error()));
                        }
                    }));
                auto added =
                    stack.TryAddSlot(check.Value(), {.before = BoundsRowGap,
                                                     .alignment = ui::StackAlignment::Center});
                if (!added) {
                    return added;
                }
            }

            return Result<void>::Success();
        });
}

// --- 버튼

bool BoundsDetails::CanPress(const ObjectRegistry& registry, BoundsAction action,
                             Span<const ObjectHandle> targets) const noexcept {
    if (!IsOpen(registry)) {
        return false;
    }

    if (action != BoundsAction::SetVolumeBounds) {
        return true;
    }

    World& world = *services_.OpenWorld();
    for (const ObjectHandle target : targets) {
        const auto hasTexture = world.With<VirtualTextureVolumeComponent>(
            target, [](VirtualTextureVolumeComponent& volume) noexcept {
                return Result<bool>::Success(!volume.VirtualTexture().asset.IsNull());
            });
        if (hasTexture && hasTexture.Value()) {
            return true;
        }
    }

    return false;
}

void BoundsDetails::Press(const ObjectRegistry& registry, BoundsAction action,
                          Span<const ObjectHandle> targets) noexcept {
    EditorPackageSet* const packages = services_.AssetPackages();
    TransactionHistory* const history = services_.OpenHistory();
    if (!IsOpen(registry) || packages == nullptr || history == nullptr) {
        return;
    }

    const BoundsActionOutcome outcome =
        RunBoundsAction(*services_.OpenWorld(), *history, *packages, action, targets);
    ShowVirtualTextureNotice(notifications_, BoundsActionMessage(action, outcome),
                             outcome.failure != ErrorCode::None || outcome.unreadMeshes != 0);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
