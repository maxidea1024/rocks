// 지형 공유 속성 표·복사·region transform 맞춤(Docs/Design/Terrain 2.2절 TN2b2a).
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/TerrainAllocator.h>

#include "../TerrainLog.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/PropertyPath.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 표 항목 하나의 비교·쓰기다(같은 순서의 공개 표와 짝 — 아래 static_assert).
struct TerrainSharedPropertyOps {
    StringView name;
    bool (*same)(const TerrainProxy& left, const TerrainProxy& right) noexcept;
    Result<void> (*assign)(TerrainProxy& target, const TerrainProxy& source) noexcept;
};

template <auto Member>
bool TerrainSharedSame(const TerrainProxy& left, const TerrainProxy& right) noexcept {
    return left.*Member == right.*Member;
}

template <auto Member>
Result<void> TerrainSharedAssign(TerrainProxy& target, const TerrainProxy& source) noexcept {
    target.*Member = source.*Member;
    return Result<void>::Success();
}

bool TerrainSharedSameTargetLayers(const TerrainProxy& left, const TerrainProxy& right) noexcept {
    return left.targetLayers.SequenceEquals(right.targetLayers,
                                            [](const TerrainTargetLayerSettings& first,
                                               const TerrainTargetLayerSettings& second) noexcept {
                                                return first.layerInfo == second.layerInfo;
                                            });
}

// 지도 사본을 새로 만들어 통째로 바꾼다(실패하면 대상이 그대로다).
Result<void> TerrainSharedAssignTargetLayers(TerrainProxy& target,
                                             const TerrainProxy& source) noexcept {
    OrderedMap<Name, TerrainTargetLayerSettings> copy(target.targetLayers.GetAllocator());
    for (const auto& [key, value] : source.targetLayers) {
        TerrainTargetLayerSettings layer(copy.GetAllocator());
        if (auto assigned = layer.layerInfo.TryAssign(value.layerInfo); !assigned) {
            return assigned;
        }

        auto inserted = copy.Insert(Name(key), Move(layer));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    target.targetLayers = Move(copy);
    return Result<void>::Success();
}

// 공개 표다(TerrainProxy 선언 순서 — 2.5절 표의 TN2b 몫).
constexpr TerrainSharedProperty TerrainSharedPropertyTable[] = {
    {"terrainGuid", TerrainSharedPropertyKind::Inherited},
    {"componentSizeQuads", TerrainSharedPropertyKind::Inherited},
    {"subsectionSizeQuads", TerrainSharedPropertyKind::Inherited},
    {"numSubsections", TerrainSharedPropertyKind::Inherited},
    {"maxLodLevel", TerrainSharedPropertyKind::Inherited},
    {"lod0ScreenSize", TerrainSharedPropertyKind::Inherited},
    {"lod0DistributionSetting", TerrainSharedPropertyKind::Inherited},
    {"lodDistributionSetting", TerrainSharedPropertyKind::Inherited},
    {"lodGroupKey", TerrainSharedPropertyKind::Inherited},
    {"lodBlendRange", TerrainSharedPropertyKind::Inherited},
    {"targetLayers", TerrainSharedPropertyKind::Inherited},
    {"castShadow", TerrainSharedPropertyKind::Overridable},
    {"castDynamicShadow", TerrainSharedPropertyKind::Overridable},
    {"castStaticShadow", TerrainSharedPropertyKind::Overridable},
    {"castContactShadow", TerrainSharedPropertyKind::Overridable},
    {"castFarShadow", TerrainSharedPropertyKind::Overridable},
    {"castHiddenShadow", TerrainSharedPropertyKind::Overridable},
    {"castShadowAsTwoSided", TerrainSharedPropertyKind::Overridable},
    {"affectDistanceFieldLighting", TerrainSharedPropertyKind::Overridable},
    {"affectDynamicIndirectLighting", TerrainSharedPropertyKind::Overridable},
    {"lightingChannels", TerrainSharedPropertyKind::Overridable},
    {"renderCustomDepth", TerrainSharedPropertyKind::Overridable},
    {"customDepthStencilWriteMask", TerrainSharedPropertyKind::Overridable},
    {"customDepthStencilValue", TerrainSharedPropertyKind::Overridable},
    {"holdout", TerrainSharedPropertyKind::Overridable},
    {"maxDrawDistance", TerrainSharedPropertyKind::Overridable},
    {"negativeZBoundsExtension", TerrainSharedPropertyKind::Overridable},
    {"positiveZBoundsExtension", TerrainSharedPropertyKind::Overridable},
#if ROCKS_WITH_EDITOR_DATA
    {"maxPaintedLayersPerComponent", TerrainSharedPropertyKind::Overridable},
#endif
};

constexpr TerrainSharedPropertyOps TerrainSharedPropertyOpsTable[] = {
    {"terrainGuid", &TerrainSharedSame<&TerrainProxy::terrainGuid>,
     &TerrainSharedAssign<&TerrainProxy::terrainGuid>},
    {"componentSizeQuads", &TerrainSharedSame<&TerrainProxy::componentSizeQuads>,
     &TerrainSharedAssign<&TerrainProxy::componentSizeQuads>},
    {"subsectionSizeQuads", &TerrainSharedSame<&TerrainProxy::subsectionSizeQuads>,
     &TerrainSharedAssign<&TerrainProxy::subsectionSizeQuads>},
    {"numSubsections", &TerrainSharedSame<&TerrainProxy::numSubsections>,
     &TerrainSharedAssign<&TerrainProxy::numSubsections>},
    {"maxLodLevel", &TerrainSharedSame<&TerrainProxy::maxLodLevel>,
     &TerrainSharedAssign<&TerrainProxy::maxLodLevel>},
    {"lod0ScreenSize", &TerrainSharedSame<&TerrainProxy::lod0ScreenSize>,
     &TerrainSharedAssign<&TerrainProxy::lod0ScreenSize>},
    {"lod0DistributionSetting", &TerrainSharedSame<&TerrainProxy::lod0DistributionSetting>,
     &TerrainSharedAssign<&TerrainProxy::lod0DistributionSetting>},
    {"lodDistributionSetting", &TerrainSharedSame<&TerrainProxy::lodDistributionSetting>,
     &TerrainSharedAssign<&TerrainProxy::lodDistributionSetting>},
    {"lodGroupKey", &TerrainSharedSame<&TerrainProxy::lodGroupKey>,
     &TerrainSharedAssign<&TerrainProxy::lodGroupKey>},
    {"lodBlendRange", &TerrainSharedSame<&TerrainProxy::lodBlendRange>,
     &TerrainSharedAssign<&TerrainProxy::lodBlendRange>},
    {"targetLayers", &TerrainSharedSameTargetLayers, &TerrainSharedAssignTargetLayers},
    {"castShadow", &TerrainSharedSame<&TerrainProxy::castShadow>,
     &TerrainSharedAssign<&TerrainProxy::castShadow>},
    {"castDynamicShadow", &TerrainSharedSame<&TerrainProxy::castDynamicShadow>,
     &TerrainSharedAssign<&TerrainProxy::castDynamicShadow>},
    {"castStaticShadow", &TerrainSharedSame<&TerrainProxy::castStaticShadow>,
     &TerrainSharedAssign<&TerrainProxy::castStaticShadow>},
    {"castContactShadow", &TerrainSharedSame<&TerrainProxy::castContactShadow>,
     &TerrainSharedAssign<&TerrainProxy::castContactShadow>},
    {"castFarShadow", &TerrainSharedSame<&TerrainProxy::castFarShadow>,
     &TerrainSharedAssign<&TerrainProxy::castFarShadow>},
    {"castHiddenShadow", &TerrainSharedSame<&TerrainProxy::castHiddenShadow>,
     &TerrainSharedAssign<&TerrainProxy::castHiddenShadow>},
    {"castShadowAsTwoSided", &TerrainSharedSame<&TerrainProxy::castShadowAsTwoSided>,
     &TerrainSharedAssign<&TerrainProxy::castShadowAsTwoSided>},
    {"affectDistanceFieldLighting", &TerrainSharedSame<&TerrainProxy::affectDistanceFieldLighting>,
     &TerrainSharedAssign<&TerrainProxy::affectDistanceFieldLighting>},
    {"affectDynamicIndirectLighting",
     &TerrainSharedSame<&TerrainProxy::affectDynamicIndirectLighting>,
     &TerrainSharedAssign<&TerrainProxy::affectDynamicIndirectLighting>},
    {"lightingChannels", &TerrainSharedSame<&TerrainProxy::lightingChannels>,
     &TerrainSharedAssign<&TerrainProxy::lightingChannels>},
    {"renderCustomDepth", &TerrainSharedSame<&TerrainProxy::renderCustomDepth>,
     &TerrainSharedAssign<&TerrainProxy::renderCustomDepth>},
    {"customDepthStencilWriteMask", &TerrainSharedSame<&TerrainProxy::customDepthStencilWriteMask>,
     &TerrainSharedAssign<&TerrainProxy::customDepthStencilWriteMask>},
    {"customDepthStencilValue", &TerrainSharedSame<&TerrainProxy::customDepthStencilValue>,
     &TerrainSharedAssign<&TerrainProxy::customDepthStencilValue>},
    {"holdout", &TerrainSharedSame<&TerrainProxy::holdout>,
     &TerrainSharedAssign<&TerrainProxy::holdout>},
    {"maxDrawDistance", &TerrainSharedSame<&TerrainProxy::maxDrawDistance>,
     &TerrainSharedAssign<&TerrainProxy::maxDrawDistance>},
    {"negativeZBoundsExtension", &TerrainSharedSame<&TerrainProxy::negativeZBoundsExtension>,
     &TerrainSharedAssign<&TerrainProxy::negativeZBoundsExtension>},
    {"positiveZBoundsExtension", &TerrainSharedSame<&TerrainProxy::positiveZBoundsExtension>,
     &TerrainSharedAssign<&TerrainProxy::positiveZBoundsExtension>},
#if ROCKS_WITH_EDITOR_DATA
    {"maxPaintedLayersPerComponent",
     &TerrainSharedSame<&TerrainProxy::maxPaintedLayersPerComponent>,
     &TerrainSharedAssign<&TerrainProxy::maxPaintedLayersPerComponent>},
#endif
};

constexpr usize TerrainSharedPropertyCount =
    sizeof(TerrainSharedPropertyTable) / sizeof(TerrainSharedPropertyTable[0]);

constexpr bool TerrainSharedTablesMatch() noexcept {
    if (sizeof(TerrainSharedPropertyOpsTable) / sizeof(TerrainSharedPropertyOpsTable[0]) !=
        TerrainSharedPropertyCount) {
        return false;
    }

    for (usize index = 0; index < TerrainSharedPropertyCount; ++index) {
        if (!(TerrainSharedPropertyTable[index].name ==
              TerrainSharedPropertyOpsTable[index].name)) {
            return false;
        }
    }

    return true;
}

static_assert(TerrainSharedTablesMatch(),
              "Terrain shared property tables must list the same fields");

#if ROCKS_WITH_EDITOR_DATA
// 복사 한 번의 상태다(EditObjects 콜백이 받는다).
struct TerrainSharedCopy {
    World* world = nullptr;
    ObjectHandle terrain{};
    // 표 순서의 이름 토큰이다(registry pool에 없으면 None — 어느 region도 그 이름을 표시하지
    // 않았다).
    Name names[TerrainSharedPropertyCount]{};
};

bool TerrainSharedIsOverridden(const TerrainRegion& region, Name name) noexcept {
    if (name == Name{}) {
        return false;
    }

    for (const Name marked : region.overriddenSharedProperties) {
        if (marked == name) {
            return true;
        }
    }

    return false;
}

bool TerrainSharedCopies(const TerrainSharedCopy& copy, const TerrainRegion& region,
                         usize index) noexcept {
    return TerrainSharedPropertyTable[index].kind == TerrainSharedPropertyKind::Inherited ||
           !TerrainSharedIsOverridden(region, copy.names[index]);
}

bool TerrainSharedDiffers(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& copy = *static_cast<const TerrainSharedCopy*>(user);
    World& world = *copy.world;
    auto differs = world.With<Terrain>(copy.terrain, [&](Terrain& owner) noexcept {
        auto inner = world.With<TerrainRegion>(object, [&](TerrainRegion& region) noexcept {
            for (usize index = 0; index < TerrainSharedPropertyCount; ++index) {
                if (TerrainSharedCopies(copy, region, index) &&
                    !TerrainSharedPropertyOpsTable[index].same(region, owner)) {
                    return true;
                }
            }

            return false;
        });
        // 판정할 수 없으면 참이다(쓰기가 그 오류를 낸다 — EditDiffersFunction 규칙).
        return !inner || inner.Value();
    });
    return !differs || differs.Value();
}

EditWrite TerrainSharedWrite(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& copy = *static_cast<const TerrainSharedCopy*>(user);
    World& world = *copy.world;
    auto written = world.With<Terrain>(copy.terrain, [&](Terrain& owner) noexcept {
        auto inner = world.With<TerrainRegion>(object, [&](TerrainRegion& region) noexcept {
            EditWrite result;
            for (usize index = 0; index < TerrainSharedPropertyCount; ++index) {
                const TerrainSharedPropertyOps& ops = TerrainSharedPropertyOpsTable[index];
                if (!TerrainSharedCopies(copy, region, index) || ops.same(region, owner)) {
                    continue;
                }

                if (auto assigned = ops.assign(region, owner); !assigned) {
                    result.error = assigned.Error();
                    break;
                }

                result.changed = true;
            }

            if (result.error == ErrorCode::None) {
                result.state = EditWriteState::Written;
            } else if (result.changed) {
                result.state = EditWriteState::Partial;
            }

            return result;
        });
        if (!inner) {
            EditWrite failed;
            failed.error = inner.Error();
            return failed;
        }

        return inner.Value();
    });
    if (!written) {
        EditWrite failed;
        failed.error = written.Error();
        return failed;
    }

    return written.Value();
}
#endif

// 지형 Actor root의 상대 transform이다(부모가 있으면 InvalidArgument).
Result<Transform> TerrainSharedRootTransform(World& world, ObjectHandle root) noexcept {
    return world.With<SceneComponent>(
        root, [](SceneComponent& scene) noexcept -> Result<Transform> {
            if (!scene.Parent().IsNull()) {
                return Result<Transform>::Failure(ErrorCode::InvalidArgument);
            }

            return Result<Transform>::Success(scene.RelativeTransform());
        });
}

bool TerrainSharedSameTransform(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

// 로그용 객체 이름이다(읽지 못하면 빈 문자열 — 로그는 handle 번호도 남긴다).
String TerrainSharedObjectName(World& world, ObjectHandle object) noexcept {
    String name(TerrainAllocator());
    if (!world.Objects().GetName(world.Access(), object, name)) {
        name.Clear();
    }

    return name;
}

// region transform 맞춤이 읽는 Actor 값이다.
struct TerrainSharedPlacement {
    IntVec2 sectionBase{};
    ObjectHandle root{};
};

} // namespace

Span<const TerrainSharedProperty> TerrainSharedProperties() noexcept {
    return Span<const TerrainSharedProperty>(TerrainSharedPropertyTable,
                                             TerrainSharedPropertyCount);
}

const TerrainSharedProperty* FindTerrainSharedProperty(StringView name) noexcept {
    for (const TerrainSharedProperty& property : TerrainSharedPropertyTable) {
        if (property.name == name) {
            return &property;
        }
    }

    return nullptr;
}

#if ROCKS_WITH_EDITOR_DATA
Result<EditOutcome> CopyTerrainSharedProperties(World& world, ObjectHandle terrain,
                                                Span<const ObjectHandle> regions) noexcept {
    if (regions.IsEmpty()) {
        return Result<EditOutcome>::Success(EditOutcome{});
    }

    if (auto owner = world.With<Terrain>(terrain, [](Terrain&) noexcept {}); !owner) {
        return Result<EditOutcome>::Failure(owner.Error());
    }

    for (const ObjectHandle region : regions) {
        if (auto checked = world.With<TerrainRegion>(region, [](TerrainRegion&) noexcept {});
            !checked) {
            return Result<EditOutcome>::Failure(checked.Error());
        }
    }

    ObjectRegistry& registry = world.Objects();
    auto lease = registry.Types().Acquire(ObjectTypeIdOf<TerrainRegion>());
    if (!lease) {
        return Result<EditOutcome>::Failure(lease.Error());
    }

    TerrainSharedCopy copy;
    copy.world = &world;
    copy.terrain = terrain;
    Array<PropertyPathBuffer> paths(TerrainAllocator());
    Array<EditItem> items(TerrainAllocator());
    if (auto reserved = paths.TryResize(TerrainSharedPropertyCount); !reserved) {
        return Result<EditOutcome>::Failure(reserved.Error());
    }

    if (auto reserved = items.TryReserve(TerrainSharedPropertyCount); !reserved) {
        return Result<EditOutcome>::Failure(reserved.Error());
    }

    const NamePool* pool = registry.Names();
    for (usize index = 0; index < TerrainSharedPropertyCount; ++index) {
        const StringView name = TerrainSharedPropertyTable[index].name;
        if (auto parsed = ParsePropertyPath(lease.Value(), name, paths[index]); !parsed) {
            Log::Error(terrain::LogTerrain,
                       "Terrain shared property '{Name}' is not a field of the terrain region type",
                       name);
            return Result<EditOutcome>::Failure(parsed.Error());
        }

        if (pool != nullptr) {
            if (auto found = pool->TryFind(name)) {
                copy.names[index] = found.Value();
            }
        }

        if (auto added =
                items.TryPushBack(EditItem{paths[index].View(), EditChangeKind::Committed});
            !added) {
            return Result<EditOutcome>::Failure(added.Error());
        }
    }

    const EditRequest request{
        .objects = regions, .items = items.View(), .origin = EditOrigin::Propagation};
    return EditObjects(registry, world.Access(), request, &TerrainSharedWrite, &copy,
                       &TerrainSharedDiffers);
}
#endif

Result<bool> AlignTerrainRegionTransform(World& world, ObjectHandle terrain,
                                         ObjectHandle region) noexcept {
    auto owner = world.With<Terrain>(terrain, [](Terrain& value) noexcept {
        return TerrainSharedPlacement{value.sectionBase, value.SceneRootHandle()};
    });
    if (!owner) {
        return Result<bool>::Failure(owner.Error());
    }

    auto proxy = world.With<TerrainRegion>(region, [](TerrainRegion& value) noexcept {
        return TerrainSharedPlacement{value.sectionBase, value.SceneRootHandle()};
    });
    if (!proxy) {
        return Result<bool>::Failure(proxy.Error());
    }

    auto ownerTransform = TerrainSharedRootTransform(world, owner.Value().root);
    auto regionTransform = TerrainSharedRootTransform(world, proxy.Value().root);
    if (!ownerTransform || !regionTransform) {
        const ErrorCode error = !ownerTransform ? ownerTransform.Error() : regionTransform.Error();
        if (error == ErrorCode::InvalidArgument) {
            Log::Error(terrain::LogTerrain,
                       "Terrain region '{Region}' cannot be aligned with terrain '{Terrain}': a "
                       "terrain actor root must not be attached to another component",
                       TerrainSharedObjectName(world, region).View(),
                       TerrainSharedObjectName(world, terrain).View());
        }

        return Result<bool>::Failure(error);
    }

    const Transform& actorToWorld = ownerTransform.Value();
    const IntVec2 offset{proxy.Value().sectionBase.x - owner.Value().sectionBase.x,
                         proxy.Value().sectionBase.y - owner.Value().sectionBase.y};
    const Vec3d local(static_cast<double>(offset.x), static_cast<double>(offset.y), 0.0);
    const Transform expected(actorToWorld.rotation, actorToWorld.TransformPoint(local),
                             actorToWorld.scale);
    const Transform current = regionTransform.Value();
    if (TerrainSharedSameTransform(current, expected)) {
        return Result<bool>::Success(false);
    }

    auto moved =
        world.With<SceneComponent>(proxy.Value().root, [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(expected);
        });
    if (!moved) {
        return Result<bool>::Failure(moved.Error());
    }

    Log::Info(terrain::LogTerrain,
              "Terrain region '{Region}' of terrain '{Terrain}' moved from ({OldX}, {OldY}, "
              "{OldZ}) to ({NewX}, {NewY}, {NewZ}) to match its section base",
              TerrainSharedObjectName(world, region).View(),
              TerrainSharedObjectName(world, terrain).View(), current.translation.x,
              current.translation.y, current.translation.z, expected.translation.x,
              expected.translation.y, expected.translation.z);
    return Result<bool>::Success(true);
}

} // namespace rocks
