// 지형 공유 속성 표·복사·region transform 맞춤(Docs/Design/Terrain 2.2절 TN2b2a).
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.generated.h>
#include <Terrain/TerrainAllocator.h>

#include "../TerrainLog.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/PropertyPath.h>
#include <Object/ValueCopy.h>
#include <Object/ValueSame.h>
#include <World/Lights/LightingChannels.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 공유 속성 목록이다(TerrainProxy 선언 순서 — 2.5절 표의 TN2b 몫). 공개 표와 비교·쓰기 표를 이 한
// 목록에서 만들어 이름과 멤버가 어긋날 수 없게 한다. X(필드, 종류).
#define ROCKS_TERRAIN_SHARED_PROPERTIES_ALL(X)                                                     \
    X(terrainGuid, Inherited)                                                                      \
    X(componentSizeQuads, Inherited)                                                               \
    X(subsectionSizeQuads, Inherited)                                                              \
    X(numSubsections, Inherited)                                                                   \
    X(maxLodLevel, Inherited)                                                                      \
    X(lod0ScreenSize, Inherited)                                                                   \
    X(lod0DistributionSetting, Inherited)                                                          \
    X(lodDistributionSetting, Inherited)                                                           \
    X(lodGroupKey, Inherited)                                                                      \
    X(lodBlendRange, Inherited)                                                                    \
    X(targetLayers, Inherited)                                                                     \
    X(castShadow, Overridable)                                                                     \
    X(castDynamicShadow, Overridable)                                                              \
    X(castStaticShadow, Overridable)                                                               \
    X(castContactShadow, Overridable)                                                              \
    X(castFarShadow, Overridable)                                                                  \
    X(castHiddenShadow, Overridable)                                                               \
    X(castShadowAsTwoSided, Overridable)                                                           \
    X(affectDistanceFieldLighting, Overridable)                                                    \
    X(affectDynamicIndirectLighting, Overridable)                                                  \
    X(lightingChannels, Overridable)                                                               \
    X(renderCustomDepth, Overridable)                                                              \
    X(customDepthStencilWriteMask, Overridable)                                                    \
    X(customDepthStencilValue, Overridable)                                                        \
    X(holdout, Overridable)                                                                        \
    X(maxDrawDistance, Overridable)                                                                \
    X(negativeZBoundsExtension, Overridable)                                                       \
    X(positiveZBoundsExtension, Overridable)

// 에디터 데이터 빌드에만 있는 공유 속성이다(UE WITH_EDITORONLY_DATA).
#define ROCKS_TERRAIN_SHARED_PROPERTIES_EDITOR(X) X(maxPaintedLayersPerComponent, Overridable)

// 표 항목 하나의 비교·쓰기다. 비교는 편집 시스템의 같은 값 규칙(ValueSame — 실수는 비트 같음)이고
// 쓰기는 깊은 복사(TryCopyValue — 실패하면 대상이 그대로)다.
struct TerrainSharedPropertyOps {
    bool (*same)(const TerrainProxy& left, const TerrainProxy& right) noexcept;
    Result<void> (*assign)(TerrainProxy& target, const TerrainProxy& source,
                           Allocator& allocator) noexcept;
};

template <auto Member>
bool TerrainSharedSame(const TerrainProxy& left, const TerrainProxy& right) noexcept {
    return detail::SameValue(left.*Member, right.*Member);
}

template <auto Member>
Result<void> TerrainSharedAssign(TerrainProxy& target, const TerrainProxy& source,
                                 Allocator& allocator) noexcept {
    return detail::TryCopyValue(target.*Member, source.*Member, allocator);
}

#define ROCKS_TERRAIN_SHARED_ENTRY(field, kind) {#field, TerrainSharedPropertyKind::kind},
#define ROCKS_TERRAIN_SHARED_OPS(field, kind)                                                      \
    {&TerrainSharedSame<&TerrainProxy::field>, &TerrainSharedAssign<&TerrainProxy::field>},

// 공개 표다.
constexpr TerrainSharedProperty TerrainSharedPropertyTable[] = {
    ROCKS_TERRAIN_SHARED_PROPERTIES_ALL(ROCKS_TERRAIN_SHARED_ENTRY)
#if ROCKS_WITH_EDITOR_DATA
        ROCKS_TERRAIN_SHARED_PROPERTIES_EDITOR(ROCKS_TERRAIN_SHARED_ENTRY)
#endif
};

// 공개 표와 같은 순서의 비교·쓰기 표다.
constexpr TerrainSharedPropertyOps TerrainSharedPropertyOpsTable[] = {
    ROCKS_TERRAIN_SHARED_PROPERTIES_ALL(ROCKS_TERRAIN_SHARED_OPS)
#if ROCKS_WITH_EDITOR_DATA
        ROCKS_TERRAIN_SHARED_PROPERTIES_EDITOR(ROCKS_TERRAIN_SHARED_OPS)
#endif
};

#undef ROCKS_TERRAIN_SHARED_OPS
#undef ROCKS_TERRAIN_SHARED_ENTRY
#undef ROCKS_TERRAIN_SHARED_PROPERTIES_EDITOR
#undef ROCKS_TERRAIN_SHARED_PROPERTIES_ALL

constexpr usize TerrainSharedPropertyCount =
    sizeof(TerrainSharedPropertyTable) / sizeof(TerrainSharedPropertyTable[0]);

static_assert(sizeof(TerrainSharedPropertyOpsTable) / sizeof(TerrainSharedPropertyOpsTable[0]) ==
                  TerrainSharedPropertyCount,
              "Terrain shared property tables must list the same fields");

#if ROCKS_WITH_EDITOR_DATA
// 복사 한 번의 상태다(EditObjects 콜백이 받는다).
struct TerrainSharedCopy {
    World* world = nullptr;
    ObjectHandle terrain{};
    // 쓰기 사본의 allocator다(region 객체 allocator — 객체 값과 같은 수명).
    Allocator* allocator = nullptr;
    // 표 순서의 이름 토큰이다(registry pool에 없으면 None — 어느 region도 그 이름을 표시하지
    // 않았다).
    Name names[TerrainSharedPropertyCount]{};
};

// 표 순서의 덮어쓰기 표지 이름 토큰을 registry 이름 pool에서 찾는다. pool에 없는 이름(NotFound)은
// 어느 region도 표시하지 않은 것이라 None으로 둔다. 그 밖의 실패는 표지를 읽을 수 없다는 뜻이라
// Error 로그와 함께 돌려준다(표지를 무시하면 덮어쓴 값을 덮는다).
Result<void> TerrainSharedLookupNames(ObjectRegistry& registry,
                                      Name (&names)[TerrainSharedPropertyCount]) noexcept {
    const NamePool* pool = registry.Names();
    if (pool == nullptr) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < TerrainSharedPropertyCount; ++index) {
        const StringView name = TerrainSharedPropertyTable[index].name;
        auto found = pool->TryFind(name);
        if (found) {
            names[index] = found.Value();
        } else if (found.Error() != ErrorCode::NotFound) {
            Log::Error(terrain::LogTerrain,
                       "Terrain shared properties were not copied: the override name '{Name}' "
                       "could not be looked up: {Error}",
                       name, ErrorCodeName(found.Error()));
            return Result<void>::Failure(found.Error());
        }
    }

    return Result<void>::Success();
}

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

                if (auto assigned = ops.assign(region, owner, *copy.allocator); !assigned) {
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

// 로그용 객체 이름이다(읽지 못하면 빈 문자열 — 로그는 handle slot도 남긴다).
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
#endif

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
    if (auto owner = world.With<Terrain>(terrain, [](Terrain&) noexcept {}); !owner) {
        return Result<EditOutcome>::Failure(owner.Error());
    }

    if (regions.IsEmpty()) {
        return Result<EditOutcome>::Success(EditOutcome{});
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
    copy.allocator = &registry.ObjectAllocator();
    Array<PropertyPathBuffer> paths(TerrainAllocator());
    Array<EditItem> items(TerrainAllocator());
    if (auto reserved = paths.TryResize(TerrainSharedPropertyCount); !reserved) {
        return Result<EditOutcome>::Failure(reserved.Error());
    }

    if (auto reserved = items.TryReserve(TerrainSharedPropertyCount); !reserved) {
        return Result<EditOutcome>::Failure(reserved.Error());
    }

    if (auto looked = TerrainSharedLookupNames(registry, copy.names); !looked) {
        return Result<EditOutcome>::Failure(looked.Error());
    }

    for (usize index = 0; index < TerrainSharedPropertyCount; ++index) {
        const StringView name = TerrainSharedPropertyTable[index].name;
        if (auto parsed = ParsePropertyPath(lease.Value(), name, paths[index]); !parsed) {
            Log::Error(terrain::LogTerrain,
                       "Terrain shared property '{Name}' is not a field of the terrain region type",
                       name);
            return Result<EditOutcome>::Failure(parsed.Error());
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

#if ROCKS_WITH_EDITOR_DATA
namespace {

// region transform 맞춤의 본체다(주인·region 값을 읽은 뒤 — 두 공개 함수가 같이 쓴다).
Result<bool> TerrainSharedAlignPlacements(World& world, ObjectHandle terrain,
                                          const TerrainSharedPlacement& owner, ObjectHandle region,
                                          const TerrainSharedPlacement& proxy) noexcept {
    auto ownerTransform = TerrainSharedRootTransform(world, owner.root);
    auto regionTransform = TerrainSharedRootTransform(world, proxy.root);
    if (!ownerTransform || !regionTransform) {
        const ErrorCode error = !ownerTransform ? ownerTransform.Error() : regionTransform.Error();
        if (error == ErrorCode::InvalidArgument) {
            Log::Error(terrain::LogTerrain,
                       "Terrain region '{Region}' (slot {RegionSlot}) cannot be aligned with "
                       "terrain '{Terrain}' (slot {TerrainSlot}): a terrain actor root must not be "
                       "attached to another component",
                       TerrainSharedObjectName(world, region).View(), region.slot,
                       TerrainSharedObjectName(world, terrain).View(), terrain.slot);
        }

        return Result<bool>::Failure(error);
    }

    const Transform& actorToWorld = ownerTransform.Value();
    const IntVec2 offset{proxy.sectionBase.x - owner.sectionBase.x,
                         proxy.sectionBase.y - owner.sectionBase.y};
    const Vec3d local(static_cast<double>(offset.x), static_cast<double>(offset.y), 0.0);
    const Transform expected(actorToWorld.rotation, actorToWorld.TransformPoint(local),
                             actorToWorld.scale);
    const Transform current = regionTransform.Value();
    if (TerrainSharedSameTransform(current, expected)) {
        return Result<bool>::Success(false);
    }

    auto moved = world.With<SceneComponent>(proxy.root, [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeTransform(expected);
    });
    if (!moved) {
        return Result<bool>::Failure(moved.Error());
    }

    Log::Info(terrain::LogTerrain,
              "Terrain region '{Region}' (slot {RegionSlot}) of terrain '{Terrain}' (slot "
              "{TerrainSlot}) realigned to its section base: location ({OldX}, {OldY}, {OldZ}) -> "
              "({NewX}, {NewY}, {NewZ})",
              TerrainSharedObjectName(world, region).View(), region.slot,
              TerrainSharedObjectName(world, terrain).View(), terrain.slot, current.translation.x,
              current.translation.y, current.translation.z, expected.translation.x,
              expected.translation.y, expected.translation.z);
    return Result<bool>::Success(true);
}

} // namespace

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

    return TerrainSharedAlignPlacements(world, terrain, owner.Value(), region, proxy.Value());
}

Result<TerrainRegionSync> SyncTerrainRegionWithOwner(World& world, const Terrain& owner,
                                                     TerrainRegion& region) noexcept {
    ObjectRegistry& registry = world.Objects();
    TerrainSharedCopy copy;
    if (auto looked = TerrainSharedLookupNames(registry, copy.names); !looked) {
        return Result<TerrainRegionSync>::Failure(looked.Error());
    }

    TerrainRegionSync sync;
    Result<void> written = Result<void>::Success();
    for (usize index = 0; index < TerrainSharedPropertyCount; ++index) {
        const TerrainSharedPropertyOps& ops = TerrainSharedPropertyOpsTable[index];
        if (!TerrainSharedCopies(copy, region, index) || ops.same(region, owner)) {
            continue;
        }

        if (auto assigned = ops.assign(region, owner, registry.ObjectAllocator()); !assigned) {
            written = Move(assigned);
            break;
        }

        ++sync.copiedFields;
    }

    // 쓴 값이 있으면 component 렌더 값을 다시 넣는다(편집 뒤 AfterEdit와 같은 일 — 직접 쓰기라
    // hook이 불리지 않는다).
    if (sync.copiedFields != 0) {
        if (auto pushed = region.PushSharedRenderSettings(); !pushed) {
            Log::Error(terrain::LogTerrain,
                       "Terrain render settings could not be applied to the components of region "
                       "'{Region}' (slot {RegionSlot}) after it was synchronized with its terrain: "
                       "{Error}",
                       TerrainSharedObjectName(world, region.Handle()).View(), region.Handle().slot,
                       ErrorCodeName(pushed.Error()));
        }
    }

    if (!written) {
        return Result<TerrainRegionSync>::Failure(written.Error());
    }

    const TerrainSharedPlacement ownerPlacement{owner.sectionBase, owner.SceneRootHandle()};
    const TerrainSharedPlacement regionPlacement{region.sectionBase, region.SceneRootHandle()};
    auto moved = TerrainSharedAlignPlacements(world, owner.Handle(), ownerPlacement,
                                              region.Handle(), regionPlacement);
    if (!moved) {
        return Result<TerrainRegionSync>::Failure(moved.Error());
    }

    sync.moved = moved.Value();
    return Result<TerrainRegionSync>::Success(sync);
}
#endif

} // namespace rocks
