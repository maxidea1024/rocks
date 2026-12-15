// 지형 Actor 공통 바탕·주인·region(Docs/Design/Terrain 2.2절 TN2b 세부): component 고르기와 렌더 값
// 넣기, 편집·undo 뒤 다시 넣기.
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainAllocator.h>

#include "../TerrainLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <string.h>
#include <World/World.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
namespace {

// 로그에 넣을 오류 이름이다.
StringView TerrainProxyErrorName(ErrorCode code) noexcept {
    const char* name = ErrorCodeName(code);
    return StringView(name, strlen(name));
}

} // namespace
#endif

TerrainProxy::TerrainProxy(Allocator& allocator) noexcept
    : Actor(allocator), targetLayers(allocator) {
}

TerrainProxy::~TerrainProxy() noexcept = default;

TerrainSharedRenderSettings TerrainProxy::SharedRenderSettings() const noexcept {
    TerrainSharedRenderSettings settings;
    settings.castShadow = castShadow;
    settings.castDynamicShadow = castDynamicShadow;
    settings.castContactShadow = castContactShadow;
    settings.castFarShadow = castFarShadow;
    settings.castHiddenShadow = castHiddenShadow;
    settings.castShadowAsTwoSided = castShadowAsTwoSided;
    settings.lightingChannels = lightingChannels;
    settings.renderCustomDepth = renderCustomDepth;
    settings.customDepthStencilWriteMask = customDepthStencilWriteMask;
    settings.customDepthStencilValue = customDepthStencilValue;
    settings.maxDrawDistance = maxDrawDistance;
    return settings;
}

Result<void> TerrainProxy::TerrainComponents(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    World& world = GetWorld();
    for (const ObjectHandle component : Components()) {
        if (component.IsNull()) {
            continue;
        }

        // 형이 다르면 고르지 않는다(World::FindComponent와 같은 판정). 파괴 대기(등록 실패로 정리
        // 중인 것 포함)도 고르지 않는다 — UE LandscapeComponents에는 지운 component가 남지 않는다.
        auto live = world.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
            return value.GetState() != ComponentState::PendingDestroy;
        });
        if (!live || !live.Value()) {
            continue;
        }

        if (auto added = out.TryPushBack(component); !added) {
            out.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainProxy::PushSharedRenderSettings() noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto collected = TerrainComponents(components); !collected) {
        return collected;
    }

    const TerrainSharedRenderSettings settings = SharedRenderSettings();
    World& world = GetWorld();
    Result<void> first = Result<void>::Success();
    for (const ObjectHandle component : components) {
        auto applied = world.With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept { return settings.ApplyTo(value); });
        if (!applied && first) {
            first = Result<void>::Failure(applied.Error());
        }
    }

    return first;
}

#if ROCKS_WITH_EDITOR_DATA
void TerrainProxy::AfterEdit(const EditChange& change) noexcept {
    if (change.cancelled || !change.changed || !HasWorld()) {
        return;
    }

    if (auto pushed = PushSharedRenderSettings(); !pushed) {
        Log::Error(terrain::LogTerrain,
                   "Terrain render settings could not be applied to the components after an "
                   "edit: {Error}",
                   TerrainProxyErrorName(pushed.Error()));
    }
}

void TerrainProxy::AfterUndo(const UndoEvent& event) noexcept {
    (void)event;
    if (!HasWorld()) {
        return;
    }

    if (auto pushed = PushSharedRenderSettings(); !pushed) {
        Log::Error(terrain::LogTerrain,
                   "Terrain render settings could not be applied to the components after undo or "
                   "redo: {Error}",
                   TerrainProxyErrorName(pushed.Error()));
    }
}
#endif

Terrain::Terrain(Allocator& allocator) noexcept
    : TerrainProxy(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      editLayers(allocator)
#endif
{
}

Terrain::~Terrain() noexcept = default;

TerrainRegion::TerrainRegion(Allocator& allocator) noexcept
    : TerrainProxy(allocator), terrain(allocator), overriddenSharedProperties(allocator) {
}

TerrainRegion::~TerrainRegion() noexcept = default;

} // namespace rocks
