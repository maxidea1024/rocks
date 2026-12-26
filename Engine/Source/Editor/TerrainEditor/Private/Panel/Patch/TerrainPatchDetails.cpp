// 지형 패치의 Inspector 배치(Docs/Design/Terrain 15.11절).
#include "TerrainPatchDetails.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPatchActions.h"
#include "TerrainPatchLayerChoices.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorFieldOptions.h>
#include <Meta/GeneratedType.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/Patches/TerrainPatchComponent.h>
#include <Terrain/Patches/TerrainTexturePatch.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

using PatchElementResult = Result<SharedPtr<ui::Element>>;

constexpr StringView PatchDetailsOwner("TerrainEditorPatch");
constexpr StringView PatchDetailsLayerField("editLayer");
// 읽을 만큼 보이는 시간이다(초).
constexpr float PatchDetailsNoticeExpire = 5.0f;

// 왼쪽에 놓인 글자 단추다. 줄이 툴팁을 단다.
PatchElementResult MakePatchButton(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                                   float fontSize, TerrainPatchAction action,
                                   Delegate<void()>&& onClicked) noexcept {
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, shaper, TerrainPatchActionName(action), fontSize);
    if (!row || !button || !label) {
        return PatchElementResult::Failure(!row      ? row.Error()
                                           : !button ? button.Error()
                                                     : label.Error());
    }

    auto made = button.Value()->Construct({.content = label.Value(),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Move(onClicked)});
    if (made) {
        made = row.Value()->TryAddSlot(button.Value(), {.alignment = ui::StackAlignment::Center});
    }

    return made ? PatchElementResult::Success(row.Value())
                : PatchElementResult::Failure(made.Error());
}

} // namespace

// --- 등록

Result<void> TerrainPatchDetails::Register(editor::InspectorClassLayouts& layouts) noexcept {
    Unregister();
    layouts_ = &layouts;
    auto added = layouts.Register(
        GeneratedType<TerrainPatchComponent>::Id(), PatchDetailsOwner,
        editor::InspectorClassLayoutCall::CreateRaw(this, &TerrainPatchDetails::AddLayerChoices));
    if (added) {
        added = layouts.Register(
            GeneratedType<TerrainTexturePatch>::Id(), PatchDetailsOwner,
            editor::InspectorClassLayoutCall::CreateRaw(this, &TerrainPatchDetails::AddButtons));
    }

    if (!added) {
        Unregister();
    }

    return added;
}

void TerrainPatchDetails::Unregister() noexcept {
    if (layouts_ != nullptr) {
        (void)layouts_->UnregisterOwner(PatchDetailsOwner);
        layouts_ = nullptr;
    }
}

bool TerrainPatchDetails::IsOpen(const ObjectRegistry& registry) const noexcept {
    return service_.FindOpenWorld(registry).world != nullptr;
}

// --- 배치

Result<void> TerrainPatchDetails::AddLayerChoices(editor::InspectorLayoutBuilder& layout) noexcept {
    auto made = SharedPtr<TerrainPatchLayerChoices>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto copied = made.Value()->patches.TryAppend(layout.Targets()); !copied) {
        return copied;
    }

    // 편집 World가 닫혔거나 편집 World의 패치가 아니면 지금 값만 보인다.
    editor::InspectorFieldOptions options;
    options.list = Delegate<Result<void>(Array<String>&)>::CreateLambda(
        [weak = WeakPtr<TerrainPatchDetails>(WeakFromThis()), registry = &layout.Registry(),
         choices = made.Value()](Array<String>& out) noexcept {
            const SharedPtr<TerrainPatchDetails> self = weak.Lock();
            World* const world = self ? self->service_.FindOpenWorld(*registry).world : nullptr;
            return world != nullptr ? choices->Read(*world, out) : Result<void>::Success();
        });
    options.label = editor::InspectorOptionLabeler::CreateLambda(
        [weak = WeakPtr<TerrainPatchDetails>(WeakFromThis()), registry = &layout.Registry(),
         choices = made.Value()](StringView layer, String& out) noexcept {
            const SharedPtr<TerrainPatchDetails> self = weak.Lock();
            World* const world = self ? self->service_.FindOpenWorld(*registry).world : nullptr;
            return world != nullptr ? choices->Describe(*world, layer, out) : out.TryAssign(layer);
        });
    options.empty = editor::InspectorEmptyOption::Offered;
    return layout.SetFieldOptions(PatchDetailsLayerField, Move(options));
}

Result<void> TerrainPatchDetails::AddButtons(editor::InspectorLayoutBuilder& layout) noexcept {
    auto made = Patches::TryMake(allocator_, TerrainAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const Patches patches = made.Value();
    auto added = patches->TryAppend(layout.Targets());
    if (added) {
        added = AddButton(layout, patches, "Height Patch", "ReinitializeHeight",
                          TerrainPatchAction::ReinitializeHeight);
    }

    if (added) {
        added = AddButton(layout, patches, "Weight Patches", "ReinitializeWeights",
                          TerrainPatchAction::ReinitializeWeights);
    }

    return added ? AddButton(layout, patches, "Initialization", "SnapToTerrain",
                             TerrainPatchAction::SnapToTerrain)
                 : Move(added);
}

Result<void> TerrainPatchDetails::AddButton(editor::InspectorLayoutBuilder& layout,
                                            const Patches& patches, StringView category,
                                            StringView tag, TerrainPatchAction action) noexcept {
    const WeakPtr<TerrainPatchDetails> weak = WeakFromThis();
    const ObjectRegistry* const registry = &layout.Registry();
    auto press = SharedPtr<Delegate<void()>>::TryMake(
        allocator_, Delegate<void()>::CreateLambda([weak, registry, patches, action]() noexcept {
            if (const SharedPtr<TerrainPatchDetails> self = weak.Lock()) {
                self->Press(*registry, action, patches->View());
            }
        }));
    if (!press) {
        return Result<void>::Failure(press.Error());
    }

    editor::InspectorCustomRow row;
    row.tag = tag;
    row.name = TerrainPatchActionName(action);
    row.toolTip = TerrainPatchActionToolTip(action);
    row.editsTargets = true;
    row.enabled = Delegate<bool()>::CreateLambda([weak, registry]() noexcept {
        const SharedPtr<TerrainPatchDetails> self = weak.Lock();
        return self && self->IsOpen(*registry);
    });
    row.makeWholeRow = editor::InspectorRowFactory::CreateLambda(
        [shaper = layout.RowUi().shaper, fontSize = layout.RowUi().fontSize, action,
         press = press.Value()](Allocator& allocator) noexcept {
            return MakePatchButton(allocator, shaper, fontSize, action,
                                   Delegate<void()>::CreateLambda([press]() noexcept {
                                       // 누르는 동안 단추가 사라져도 끝까지 간다.
                                       const auto kept = press;
                                       kept->Execute();
                                   }));
        });
    return layout.AddCustomRow(category, Move(row));
}

// --- 단추

void TerrainPatchDetails::Press(const ObjectRegistry& registry, TerrainPatchAction action,
                                Span<const ObjectHandle> patches) noexcept {
    const TerrainEditorWorldService::OpenWorld open = service_.FindOpenWorld(registry);
    if (open.world == nullptr) {
        return;
    }

    const TerrainPatchActionOutcome outcome =
        RunTerrainPatchAction(*open.world, *open.history, service_.PaintLayers(), action, patches);
    Text message = TerrainPatchActionMessage(action, outcome);
    if (!message.IsValid()) {
        return;
    }

    ui::NotificationInfo info(TerrainAllocator());
    info.text = Move(message);
    info.expireDuration = PatchDetailsNoticeExpire;
    info.defaultState = ui::NotificationCompletionState::Fail;
    if (outcome.failure != ErrorCode::None) {
        (void)notifications_.AddShowLogLink(info);
    }

    (void)notifications_.Add(Move(info));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
