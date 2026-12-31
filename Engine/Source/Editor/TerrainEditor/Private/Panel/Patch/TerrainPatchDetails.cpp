// 지형 패치의 Inspector 배치(Docs/Design/Terrain 15.11절).
#include "TerrainPatchDetails.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Details/TerrainDetailsButton.h"
#include "../Details/TerrainEditLayerOptions.h"
#include "TerrainPatchActions.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Inspector/InspectorClassLayout.h>
#include <Meta/GeneratedType.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/Patches/TerrainPatchComponent.h>
#include <Terrain/Patches/TerrainTexturePatch.generated.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks {

namespace {

constexpr StringView PatchDetailsOwner("TerrainEditorPatch");
constexpr StringView PatchDetailsLayerField("editLayer");
// 읽을 만큼 보이는 시간이다(초).
constexpr float PatchDetailsNoticeExpire = 5.0f;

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
    return TerrainEditLayerOptions::Add(
        layout, allocator_, PatchDetailsLayerField, TerrainEditLayerOptions::ForPatches(),
        Delegate<World*()>::CreateLambda([weak = WeakPtr<TerrainPatchDetails>(WeakFromThis()),
                                          registry = &layout.Registry()]() noexcept -> World* {
            const SharedPtr<TerrainPatchDetails> self = weak.Lock();
            return self ? self->service_.FindOpenWorld(*registry).world : nullptr;
        }));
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
    Text name = TerrainPatchActionName(action);
    auto cell = MakeTerrainDetailsButton(
        allocator_, layout.RowUi(), name,
        Delegate<void()>::CreateLambda([weak, registry, patches, action]() noexcept {
            if (const SharedPtr<TerrainPatchDetails> self = weak.Lock()) {
                self->Press(*registry, action, patches->View());
            }
        }));
    if (!cell) {
        return Result<void>::Failure(cell.Error());
    }

    editor::InspectorCustomRow row;
    row.tag = tag;
    row.name = Move(name);
    row.toolTip = TerrainPatchActionToolTip(action);
    row.editsTargets = true;
    row.enabled = Delegate<bool()>::CreateLambda([weak, registry]() noexcept {
        const SharedPtr<TerrainPatchDetails> self = weak.Lock();
        return self && self->IsOpen(*registry);
    });
    row.makeWholeRow = Move(cell.Value());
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
