// 지형 Actor 공통 바탕(Docs/Design/Terrain 2.2절 TN2b 세부 — UE ALandscapeProxy): root 기본,
// component 고르기와 렌더·충돌 값 넣기, 편집·undo 뒤 다시 넣기.
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Collision/BodyCollisionDefaults.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>

#include "../TerrainLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <World/World.h>

namespace rocks {

namespace {

// proxy의 소유 component 가운데 파괴 대기가 아닌 T를 소유 순서로 out에 담는다(TerrainComponents·
// TerrainCollisionComponents의 몸통).
template <typename T>
Result<void> CollectTerrainProxyParts(const TerrainProxy& proxy,
                                      Array<ObjectHandle>& out) noexcept {
    out.Clear();
    if (!proxy.HasWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    World& world = proxy.GetWorld();
    for (const ObjectHandle component : proxy.Components()) {
        if (component.IsNull()) {
            continue;
        }

        // 형이 다르면 고르지 않는다(World::FindComponent와 같은 판정). 파괴 대기(등록 실패로 정리
        // 중인 것 포함)도 고르지 않는다 — UE LandscapeComponents에는 지운 component가 남지 않는다.
        auto live = world.With<T>(component, [](T& value) noexcept {
            return value.GetState() != ComponentState::PendingDestroy;
        });
        if (!live) {
            if (live.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            out.Clear();
            return Result<void>::Failure(live.Error());
        }

        if (!live.Value()) {
            continue;
        }

        if (auto added = out.TryPushBack(component); !added) {
            out.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

TerrainProxy::TerrainProxy(Allocator& allocator) noexcept
    : Actor(allocator), scalableLod0ScreenSize(allocator, TerrainLodInput{}.lod0ScreenSize),
      scalableLod0DistributionSetting(allocator, TerrainLodInput{}.lod0Distribution),
      scalableLodDistributionSetting(allocator, TerrainLodInput{}.lodDistribution),
      targetLayers(allocator), terrainMaterial(allocator), terrainHoleMaterial(allocator),
      perLodOverrideMaterials(allocator), defaultPhysicalMaterial(allocator),
      bodyCollision(allocator), grassTypeOverrides(allocator), virtualTextures(allocator),
      polyteGroups(allocator), pendingRenderData_(TerrainAllocator()),
      materialParameters_(TerrainAllocator()) {
}

TerrainProxy::~TerrainProxy() noexcept = default;

Result<void> TerrainProxy::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    // UE ALandscapeProxy 생성자(L/Private/Landscape.cpp:1750–1767)의 root Mobility Static이다.
    return context.With(&TerrainProxy::sceneRoot, [](SceneComponent& root) noexcept {
        root.SetMobility(ComponentMobility::Static);
        return Result<void>::Success();
    });
}

TerrainLodInput TerrainProxy::LodInput(int32 quality) const noexcept {
    TerrainLodInput input;
    input.scalable = useScalableLodSettings;
    if (useScalableLodSettings) {
        input.lod0ScreenSize = scalableLod0ScreenSize.ValueFor(quality);
        input.lod0Distribution = scalableLod0DistributionSetting.ValueFor(quality);
        input.lodDistribution = scalableLodDistributionSetting.ValueFor(quality);
    } else {
        input.lod0ScreenSize = lod0ScreenSize;
        input.lod0Distribution = lod0DistributionSetting;
        input.lodDistribution = lodDistributionSetting;
    }

    input.lodBlendRange = lodBlendRange;
    input.maxLodLevel = maxLodLevel;
    input.subsectionSizeQuads = subsectionSizeQuads;
    return input;
}

TerrainSharedRenderSettings TerrainProxy::SharedRenderSettings() const noexcept {
    TerrainSharedRenderSettings settings;
    settings.castShadow = castShadow;
    settings.castDynamicShadow = castDynamicShadow;
    settings.castStaticShadow = castStaticShadow;
    settings.castContactShadow = castContactShadow;
    settings.castFarShadow = castFarShadow;
    settings.castHiddenShadow = castHiddenShadow;
    settings.castShadowAsTwoSided = castShadowAsTwoSided;
    settings.shadowCacheBehavior = shadowCacheBehavior;
    settings.affectDistanceFieldLighting = affectDistanceFieldLighting;
    settings.affectDynamicIndirectLighting = affectDynamicIndirectLighting;
    settings.lightingChannels = lightingChannels;
    settings.renderCustomDepth = renderCustomDepth;
    settings.customDepthStencilWriteMask = customDepthStencilWriteMask;
    settings.customDepthStencilValue = customDepthStencilValue;
    settings.holdout = holdout;
    settings.maxDrawDistance = maxDrawDistance;
    return settings;
}

Result<void> TerrainProxy::TerrainComponents(Array<ObjectHandle>& out) const noexcept {
    return CollectTerrainProxyParts<TerrainComponent>(*this, out);
}

Optional<double> TerrainProxy::GetHeightAtLocation(const Vec3d& location,
                                                   TerrainHeightfieldSource source) const noexcept {
    if (!HasWorld()) {
        return NullOpt;
    }

    auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>();
    return subsystem == nullptr
               ? Optional<double>()
               : subsystem->CollisionHeightAtLocation(terrainGuid, location, source);
}

Optional<AssetId>
TerrainProxy::GetPhysicalMaterialAtLocation(const Vec3d& location,
                                            TerrainHeightfieldSource source) const noexcept {
    if (!HasWorld()) {
        return NullOpt;
    }

    auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>();
    return subsystem == nullptr
               ? Optional<AssetId>()
               : subsystem->CollisionPhysicalMaterialAtLocation(terrainGuid, location, source);
}

Result<void> TerrainProxy::TerrainCollisionComponents(Array<ObjectHandle>& out) const noexcept {
    return CollectTerrainProxyParts<TerrainCollisionComponent>(*this, out);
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

Result<void> TerrainProxy::SetRenderData(Span<TerrainRenderDataAssignment> slots) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    World& world = GetWorld();
    const ObjectHandle self = Handle();
    for (const TerrainRenderDataAssignment& entry : slots) {
        auto valid = world.With<TerrainComponent>(
            entry.component, [&](TerrainComponent& value) noexcept -> Result<void> {
                if (value.GetOwner() != self) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                if (auto slot = value.ValidateHeightmapSlot(entry.slot); !slot) {
                    return slot;
                }

                return value.ValidateWeightmaps(entry.weightmaps.Get());
            });
        if (!valid) {
            return Result<void>::Failure(valid.Error() == ErrorCode::TypeMismatch
                                             ? ErrorCode::InvalidArgument
                                             : valid.Error());
        }
    }

    // 위에서 모두 검사했고 넣기는 할당하지 않으므로 여기서는 실패하지 않는다.
    for (TerrainRenderDataAssignment& entry : slots) {
        (void)world.With<TerrainComponent>(entry.component, [&](TerrainComponent& value) noexcept {
            return value.SetRenderData(Move(entry.slot), Move(entry.weightmaps));
        });
    }

    return Result<void>::Success();
}

Result<void> TerrainProxy::SetWeightmaps(Span<TerrainWeightmapsAssignment> assignments) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    World& world = GetWorld();
    const ObjectHandle self = Handle();
    for (const TerrainWeightmapsAssignment& entry : assignments) {
        auto valid = world.With<TerrainComponent>(
            entry.component, [&](TerrainComponent& value) noexcept -> Result<void> {
                return value.GetOwner() == self ? value.ValidateWeightmaps(entry.weightmaps.Get())
                                                : Result<void>::Failure(ErrorCode::InvalidArgument);
            });
        if (!valid) {
            return Result<void>::Failure(valid.Error() == ErrorCode::TypeMismatch
                                             ? ErrorCode::InvalidArgument
                                             : valid.Error());
        }
    }

    // SetRenderData와 같이 넣기는 실패하지 않는다.
    for (TerrainWeightmapsAssignment& entry : assignments) {
        (void)world.With<TerrainComponent>(entry.component, [&](TerrainComponent& value) noexcept {
            return value.SetWeightmaps(Move(entry.weightmaps));
        });
    }

    return Result<void>::Success();
}

Result<void> TerrainProxy::ResendRenderValues() noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto collected = TerrainComponents(components); !collected) {
        return collected;
    }

    World& world = GetWorld();
    for (const ObjectHandle component : components) {
        (void)world.With<TerrainComponent>(
            component, [](TerrainComponent& value) noexcept { value.ResendRenderValues(); });
    }

    return Result<void>::Success();
}

Result<TerrainSharedCollisionSettings> TerrainProxy::SharedCollisionSettings() const noexcept {
    TerrainSharedCollisionSettings settings(TerrainAllocator());
    if (auto copied = CopyBodyCollisionDefaults(bodyCollision, settings.bodyCollision); !copied) {
        return Result<TerrainSharedCollisionSettings>::Failure(copied.Error());
    }

    settings.generateOverlapEvents = generateOverlapEvents;
    settings.usedForNavigation = usedForNavigation;
    settings.fillCollisionUnderneathForNavigation = fillCollisionUnderTerrainForNavmesh;
    return Result<TerrainSharedCollisionSettings>::Success(Move(settings));
}

Result<void> TerrainProxy::PushSharedCollisionSettings() noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto collected = TerrainCollisionComponents(components); !collected) {
        return collected;
    }

    auto settings = SharedCollisionSettings();
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    World& world = GetWorld();
    Result<void> first = Result<void>::Success();
    for (const ObjectHandle component : components) {
        auto applied = world.With<TerrainCollisionComponent>(
            component, [&](TerrainCollisionComponent& value) noexcept {
                return value.ApplySharedCollisionSettings(settings.Value());
            });
        if (!applied && first) {
            first = Result<void>::Failure(applied.Error());
        }
    }

    return first;
}

void TerrainProxy::OnFrameworkComponentsRegistered() noexcept {
    // 등록하지 못한 component의 자리가 CPU heightmap을 붙들지 않게 버린다.
    pendingRenderData_.Clear();
    if (!HasWorld()) {
        return;
    }

    if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->RegisterProxy(*this);
    }

#if ROCKS_WITH_EDITOR_DATA
    RememberCollisionValues();
#endif
}

void TerrainProxy::OnFrameworkComponentsUnregistering() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->UnregisterProxy(*this);
    }
}

#if ROCKS_WITH_EDITOR_DATA
void TerrainProxy::AfterEdit(const EditChange& change) noexcept {
    // 객체마다 한 번만 넣는다: 쓰기(모든 항목)가 AfterEdit보다 먼저라 첫 항목에서 값이 모두 들어와
    // 있다(항목이 여럿인 공유 속성 복사가 component를 항목 수만큼 다시 돌지 않게). 취소·값 그대로인
    // 편집도 넣는다 — 진행 중 미리보기(InteractiveEdit Update)가 넣은 값을 되돌려야 하고, 다시
    // 넣기는 같은 값이면 아무것도 바꾸지 않는다.
    if (change.pathIndex != 0 || !HasWorld()) {
        return;
    }

    // 주인의 LOD 그룹 키·칠 layer 사용 테이블이 바뀌었으면 지형 색인을 고친다(2.7절 TN2c1·TN2c2a).
    if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->RefreshOwnerSettings(*this);
    }

    if (auto pushed = PushSharedRenderSettings(); !pushed) {
        Log::Error(terrain::LogTerrain,
                   "Terrain render settings could not be applied to the components after an "
                   "edit: {Error}",
                   ErrorCodeName(pushed.Error()));
    }

    // LOD·머티리얼·bounds 값은 component 필드가 아니라 렌더 값으로만 간다.
    if (auto resent = ResendRenderValues(); !resent) {
        Log::Error(terrain::LogTerrain,
                   "Terrain render values could not be sent again after an edit: {Error}",
                   ErrorCodeName(resent.Error()));
    }

    if (auto pushed = PushSharedCollisionSettings(); !pushed) {
        Log::Error(terrain::LogTerrain,
                   "Terrain collision settings could not be applied to the collision components "
                   "after an edit: {Error}",
                   ErrorCodeName(pushed.Error()));
    }

    // 진행 중 미리보기는 충돌을 다시 만들지 않는다(UE ChangeType != Interactive — 놓을 때
    // Committed가 이어진다). 취소는 값이 되돌아와 기억 값과 같다.
    if (!HasEditKind(change.kind, EditChangeKind::Interactive) || change.cancelled) {
        ReserveCollisionIfChanged();
    }
}

void TerrainProxy::AfterUndo(const UndoEvent& event) noexcept {
    (void)event;
    if (!HasWorld()) {
        return;
    }

    if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
        subsystem->RefreshOwnerSettings(*this);
    }

    if (auto pushed = PushSharedRenderSettings(); !pushed) {
        Log::Error(terrain::LogTerrain,
                   "Terrain render settings could not be applied to the components after undo or "
                   "redo: {Error}",
                   ErrorCodeName(pushed.Error()));
    }

    if (auto resent = ResendRenderValues(); !resent) {
        Log::Error(terrain::LogTerrain,
                   "Terrain render values could not be sent again after undo or redo: {Error}",
                   ErrorCodeName(resent.Error()));
    }

    if (auto pushed = PushSharedCollisionSettings(); !pushed) {
        Log::Error(terrain::LogTerrain,
                   "Terrain collision settings could not be applied to the collision components "
                   "after undo or redo: {Error}",
                   ErrorCodeName(pushed.Error()));
    }

    ReserveCollisionIfChanged();
}

void TerrainProxy::RememberCollisionValues() noexcept {
    reservedCollisionMipLevel_ = collisionMipLevel;
    reservedSimpleCollisionMipLevel_ = simpleCollisionMipLevel;
    reservedPhysicalMaterial_ = defaultPhysicalMaterial.asset;
    collisionReserveFailed_ = false;
}

void TerrainProxy::ReserveCollisionIfChanged() noexcept {
    if (!collisionReserveFailed_ && collisionMipLevel == reservedCollisionMipLevel_ &&
        simpleCollisionMipLevel == reservedSimpleCollisionMipLevel_ &&
        defaultPhysicalMaterial.asset == reservedPhysicalMaterial_) {
        return;
    }

    auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return;
    }

    // 색인에 없는 지형·칸 테이블 밖 component는 병합을 처리할 곳이 없다(RequestMerge 계약). 지형에
    // 들 때 열기 검사가 충돌 데이터를 맞춘다.
    const TerrainInfo* info = subsystem->FindInfo(terrainGuid);
    if (info == nullptr) {
        RememberCollisionValues();
        return;
    }

    Array<ObjectHandle> components(TerrainAllocator());
    ErrorCode failure = ErrorCode::None;
    if (auto collected = TerrainComponents(components); !collected) {
        failure = collected.Error();
    }

    for (usize index = 0; index < components.Size(); ++index) {
        if (!info->ComponentKey(components[index]).HasValue()) {
            continue;
        }

        // 하나가 실패해도 나머지는 예약한다(처리가 일부 component만 새 값으로 만든다).
        if (auto requested = subsystem->RequestMerge(terrainGuid, components[index],
                                                     TerrainMergeKind::Collision);
            !requested && failure == ErrorCode::None) {
            failure = requested.Error();
        }
    }

    if (failure != ErrorCode::None) {
        // 일부만 예약됐을 수 있어 기억 값으로는 어긋남을 알 수 없다. 다음 편집·undo는 값과 상관없이
        // 다시 예약한다.
        collisionReserveFailed_ = true;
        Log::Error(terrain::LogTerrain,
                   "Terrain {Terrain} collision rebuild could not be requested after its collision "
                   "settings changed: {Error}",
                   terrainGuid, ErrorCodeName(failure));
        return;
    }

    RememberCollisionValues();
}
#endif

} // namespace rocks
