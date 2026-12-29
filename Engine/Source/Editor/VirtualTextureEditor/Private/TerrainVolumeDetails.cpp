// 지형의 Create Volumes 버튼(Docs/Design/VirtualTexture 9.1.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ButtonCell.h"
#include "TerrainVolumeDetails.h"
#include "TerrainVolumes.h"
#include "VirtualTextureNotice.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Inspector/InspectorClassLayout.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

constexpr StringView TerrainVolumeDetailsOwner("VirtualTextureEditorTerrain");
// 지형의 virtualTextures와 같은 묶음이다.
constexpr StringView TerrainVolumeCategory("Virtual Texture");
constexpr StringView TerrainVolumeTag("CreateVolumes");

} // namespace

Result<void> TerrainVolumeDetails::Register(InspectorClassLayouts& layouts,
                                            IsTryoutInProgress&& isTryoutInProgress) noexcept {
    Unregister();
    auto added =
        layouts.Register(GeneratedType<TerrainProxy>::Id(), TerrainVolumeDetailsOwner,
                         InspectorClassLayoutCall::CreateRaw(this, &TerrainVolumeDetails::Layout));
    if (added) {
        layouts_ = &layouts;
        isTryoutInProgress_ = Move(isTryoutInProgress);
    }

    return added;
}

void TerrainVolumeDetails::Unregister() noexcept {
    if (layouts_ != nullptr) {
        (void)layouts_->UnregisterOwner(TerrainVolumeDetailsOwner);
        layouts_ = nullptr;
    }

    isTryoutInProgress_ = IsTryoutInProgress();
}

bool TerrainVolumeDetails::IsOpen(const ObjectRegistry& registry) const noexcept {
    World* const world = services_.OpenWorld();
    return world != nullptr && &world->Objects() == &registry;
}

bool TerrainVolumeDetails::CanSpawn(const ObjectRegistry& registry) const noexcept {
    return IsOpen(registry) && services_.AssetPackages() != nullptr &&
           services_.OpenHistory() != nullptr &&
           !(isTryoutInProgress_.IsBound() && isTryoutInProgress_.Execute());
}

Result<void> TerrainVolumeDetails::Layout(InspectorLayoutBuilder& layout) noexcept {
    const Span<const ObjectHandle> targets = layout.Targets();
    if (targets.IsEmpty() || !IsOpen(layout.Registry())) {
        return Result<void>::Success();
    }

    World& world = *services_.OpenWorld();
    const ObjectHandle terrain = TerrainVolumes::FindTerrain(world, targets[0]);
    for (const ObjectHandle target : targets) {
        if (terrain.IsNull() || TerrainVolumes::FindTerrain(world, target) != terrain) {
            return Result<void>::Success();
        }
    }

    const WeakPtr<TerrainVolumeDetails> weak = WeakFromThis();
    const ObjectRegistry* const registry = &layout.Registry();
    ButtonCell cell;
    cell.name = Delegate<Text()>::CreateLambda([]() noexcept { return TerrainVolumes::Name(); });
    cell.press = Delegate<void()>::CreateLambda([weak, registry, proxy = targets[0]]() noexcept {
        if (const SharedPtr<TerrainVolumeDetails> self = weak.Lock()) {
            self->Press(*registry, proxy);
        }
    });
    cell.canPress = Delegate<bool()>::CreateLambda([weak, registry, proxy = targets[0]]() noexcept {
        const SharedPtr<TerrainVolumeDetails> self = weak.Lock();
        return self && self->CanPress(*registry, proxy);
    });
    auto makeValue = MakeButtonCell(allocator_, layout.RowUi(), Move(cell));
    if (!makeValue) {
        return Result<void>::Failure(makeValue.Error());
    }

    InspectorCustomRow row;
    row.tag = TerrainVolumeTag;
    row.name = TerrainVolumes::Name();
    row.toolTip = TerrainVolumes::ToolTip();
    row.afterFields = true;
    row.editsTargets = true;
    row.makeValue = Move(makeValue.Value());
    return layout.AddCustomRow(TerrainVolumeCategory, Move(row));
}

bool TerrainVolumeDetails::CanPress(const ObjectRegistry& registry,
                                    ObjectHandle proxy) const noexcept {
    if (!CanSpawn(registry)) {
        return false;
    }

    // 주 Actor는 undo로 바뀔 수 있어 그때마다 찾는다.
    World& world = *services_.OpenWorld();
    const ObjectHandle terrain = TerrainVolumes::FindTerrain(world, proxy);
    return !terrain.IsNull() && TerrainVolumes::CanCreate(world, terrain);
}

void TerrainVolumeDetails::Press(const ObjectRegistry& registry, ObjectHandle proxy) noexcept {
    if (!CanSpawn(registry)) {
        return;
    }

    World& world = *services_.OpenWorld();
    const ObjectHandle terrain = TerrainVolumes::FindTerrain(world, proxy);
    if (terrain.IsNull()) {
        return;
    }

    const TerrainVolumeOutcome outcome = TerrainVolumes::Create(
        world, *services_.OpenHistory(), *services_.AssetPackages(), terrain);
    ShowVirtualTextureNotice(notifications_, TerrainVolumes::Message(outcome),
                             outcome.failure != ErrorCode::None || outcome.unreadTextures != 0 ||
                                 outcome.unreadMeshes != 0);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
