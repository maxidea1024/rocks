// 스크립트 brush의 기반 Actor(Docs/Design/Terrain 18.4절 — UE LandscapeBlueprintBrushBase.cpp).
#include <Base/Compiler.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Containers/Span.h>
#include <Core/ScopeExit.h>
#include <Object/ObjectRegistry.h>
#include <Object/ScriptOverridable.h>
#include <Object/ScriptProxy.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "../TerrainDuplicateLayer.h"

namespace rocks {

namespace {

constexpr StringView BrushKeyDomain = "rocks.terrain.brush";

// 재정의가 fault로 끝나면 대리가 C++ 본문을 부른다. 재정의가 있을 때만 부르므로 이 본문에 오면
// fault다.
Result<void> BrushScriptFault() noexcept {
    return Result<void>::Failure(ErrorCode::DependencyFailed);
}

} // namespace

TerrainBrush::TerrainBrush(Allocator& allocator) noexcept
    : Actor(allocator), affectedLayers_(allocator), terrain_(allocator) {
    SetDefaultSpatiallyLoaded(false);
}

Result<void> TerrainBrush::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&TerrainBrush::sceneRoot, [](SceneComponent& root) noexcept {
        root.SetMobility(ComponentMobility::Static);
        return Result<void>::Success();
    });
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> TerrainBrush::OnDuplicated(ActorDuplicateContext& context) noexcept {
    if (auto done = Actor::OnDuplicated(context); !done) {
        return done;
    }

    // 아직 등록하지 않아 바뀐 것을 알릴 곳이 없다.
    return FollowDuplicatedTerrain(GetWorld(), context, Handle(), terrain_, editLayer_);
}
#endif

Result<void> TerrainBrush::SetAffectsHeight(bool affects) noexcept {
    return affectHeight_ == affects ? Result<void>::Success() : AssignAffectHeight(affects);
}

Result<void> TerrainBrush::SetAffectsWeights(bool affects) noexcept {
    return affectWeights_ == affects ? Result<void>::Success() : AssignAffectWeights(affects);
}

Result<void> TerrainBrush::SetAffectsVisibility(bool affects) noexcept {
    return affectVisibility_ == affects ? Result<void>::Success() : AssignAffectVisibility(affects);
}

Result<void> TerrainBrush::SetAffectedLayers(const Array<String>& layers) noexcept {
    return AssignAffectedLayers(layers);
}

Result<void> TerrainBrush::SetUpdatesOnPropertyChange(bool updates) noexcept {
    return updateOnPropertyChange_ == updates ? Result<void>::Success()
                                              : AssignUpdateOnPropertyChange(updates);
}

Result<void> TerrainBrush::SetBrushVisible(bool visible) noexcept {
    return isBrushVisible_ == visible ? Result<void>::Success() : AssignIsBrushVisible(visible);
}

Result<void> TerrainBrush::SetTerrain(const EntityRef& terrain) noexcept {
    if (terrain_.entity == terrain.entity && terrain_.subPath.View() == terrain.subPath.View()) {
        return Result<void>::Success();
    }

    SoftEntityId value(TerrainAllocator());
    if (auto assigned = value.Assign(terrain); !assigned) {
        return assigned;
    }

    return AssignTerrain(value);
}

Result<void> TerrainBrush::SetEditLayer(const Guid& layer) noexcept {
    return editLayer_ == layer ? Result<void>::Success() : AssignEditLayer(layer);
}

Result<void> TerrainBrush::SetOrder(int32 order) noexcept {
    return order_ == order ? Result<void>::Success() : AssignOrder(order);
}

Result<void> TerrainBrush::MarkPlaced() noexcept {
    return isPlaced_ ? Result<void>::Success() : AssignIsPlaced(true);
}

Guid TerrainBrush::BrushKey() const noexcept {
    const GuidByteArray entity = GuidBytes(GetEntityGuid());
    const Span<const uint8> parts[] = {entity.View()};
    return DeriveGuid(BrushKeyDomain, Span<const Span<const uint8>>(parts));
}

void TerrainBrush::RequestUpdate() noexcept {
    ++updateRequests_;
}

Result<void> TerrainBrush::CallRenderLayer(const TerrainBrushLayer& layer,
                                           const RenderTargetRef& input,
                                           const RenderTargetRef& output) noexcept {
    inputTarget_ = input;
    outputTarget_ = output;
    ROCKS_ON_SCOPE_EXIT {
        inputTarget_ = {};
        outputTarget_ = {};
    };
    return RenderLayer(layer);
}

Result<void> TerrainBrush::ReceivePlaced() noexcept {
    return BrushScriptFault();
}

Result<void> TerrainBrush::ReceiveInitialize(const TerrainBrushArea&) noexcept {
    return BrushScriptFault();
}

Result<void> TerrainBrush::ReceiveRenderLayer(const TerrainBrushLayer&) noexcept {
    return BrushScriptFault();
}

Result<void> TerrainBrush::ReceiveEditorTick(float) noexcept {
    return BrushScriptFault();
}

Result<void> TerrainBrush::OnPlaced() noexcept {
    return HasScript("ReceivePlaced") ? ReceivePlaced() : Result<void>::Success();
}

Result<void> TerrainBrush::Initialize(const TerrainBrushArea& area) noexcept {
    return HasScript("ReceiveInitialize") ? ReceiveInitialize(area) : Result<void>::Success();
}

Result<void> TerrainBrush::RenderLayer(const TerrainBrushLayer& layer) noexcept {
    return HasScript("ReceiveRenderLayer") ? ReceiveRenderLayer(layer)
                                           : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> TerrainBrush::EditorTick(double seconds) noexcept {
    return HasScript("ReceiveEditorTick") ? ReceiveEditorTick(static_cast<float>(seconds))
                                          : Result<void>::Success();
}

void TerrainBrush::OnBrushValueAssigned() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (HasWorld()) {
        if (auto* const subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->NoteBrushChanged();
        }
    }
#endif
}

#if ROCKS_WITH_EDITOR_DATA
void TerrainBrush::OnFrameworkComponentsRegistered() noexcept {
    if (HasWorld()) {
        if (auto* const subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->RegisterBrush(*this);
        }
    }
}

void TerrainBrush::OnFrameworkComponentsUnregistering() noexcept {
    if (HasWorld()) {
        if (auto* const subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->UnregisterBrush(*this);
        }
    }
}
#endif

bool TerrainBrush::HasScript(StringView name) const noexcept {
    if (!HasWorld()) {
        return false;
    }

    const auto id =
        FindScriptOverridable(GetWorld().Objects().Types(), TypeIdOf<TerrainBrush>(), name);
    return id && QueryScriptOverride(*this, id.Value()) == ScriptOverrideCheck::Overridden;
}

} // namespace rocks
