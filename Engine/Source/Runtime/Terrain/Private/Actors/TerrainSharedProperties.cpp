// 지형 공유 속성 테이블·복사·덮어쓰기 마커 토글·region transform 맞춤(Docs/Design/Terrain 2.2절
// TN2b2a·TN2b2b1).
#include <Terrain/Actors/Terrain.generated.h>
#include <Collision/BodyCollisionDefaults.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.generated.h>
#include <Terrain/Grass/TerrainGrassTypeOverride.generated.h>
#include <Terrain/Polyte/TerrainPolyteGroup.generated.h>
#include <Terrain/Polyte/TerrainPolyteSettings.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/Render/TerrainPerLodMaterial.generated.h>
#include <Terrain/Render/TerrainPerQualityFloat.generated.h>
#include <Terrain/Render/TerrainQualityValue.generated.h>

#include "../TerrainLog.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/ValueCopy.h>
#include <Object/ValueSame.h>
#include <World/Lights/LightingChannels.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 공유 속성 목록이다(TerrainProxy 선언 순서 — 2.5절 테이블의 TN2b 몫). 공개 테이블과 비교·쓰기
// 테이블을 이 한 목록에서 만들어 이름과 멤버가 어긋날 수 없게 한다. X(필드, 종류).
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
    X(useScalableLodSettings, Inherited)                                                           \
    X(scalableLod0ScreenSize, Inherited)                                                           \
    X(scalableLod0DistributionSetting, Inherited)                                                  \
    X(scalableLodDistributionSetting, Inherited)                                                   \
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
    X(positiveZBoundsExtension, Overridable)                                                       \
    X(terrainMaterial, Overridable)                                                                \
    X(terrainHoleMaterial, Overridable)                                                            \
    X(perLodOverrideMaterials, Overridable)                                                        \
    X(useDynamicMaterialInstance, Overridable)                                                     \
    X(defaultPhysicalMaterial, Overridable)                                                        \
    X(collisionMipLevel, Overridable)                                                              \
    X(simpleCollisionMipLevel, Overridable)                                                        \
    X(bodyCollision, Overridable)                                                                  \
    X(generateOverlapEvents, Overridable)                                                          \
    X(usedForNavigation, Overridable)                                                              \
    X(fillCollisionUnderTerrainForNavmesh, Overridable)                                            \
    X(stripPhysicsWhenCookedServer, Overridable)                                                   \
    X(grassTypeOverrides, Overridable)                                                             \
    X(enablePolyte, Inherited)                                                                     \
    X(virtualTextures, Overridable)                                                                \
    X(virtualTextureRenderWithQuad, Overridable)                                                   \
    X(virtualTextureQuadHighQuality, Overridable)                                                  \
    X(virtualTextureNumLods, Overridable)                                                          \
    X(virtualTextureLodBias, Overridable)                                                          \
    X(virtualTextureMainPass, Overridable)

// 에디터 데이터 빌드에만 있는 공유 속성이다(UE WITH_EDITORONLY_DATA).
#define ROCKS_TERRAIN_SHARED_PROPERTIES_EDITOR(X)                                                  \
    X(maxPaintedLayersPerComponent, Overridable)                                                   \
    X(bakeMaterialPositionOffsetIntoCollision, Inherited)                                          \
    X(polyteLodIndex, Inherited)                                                                   \
    X(polyteSkirtEnabled, Inherited)                                                               \
    X(polyteSkirtDepth, Inherited)                                                                 \
    X(polytePositionPrecision, Inherited)                                                          \
    X(polyteMaxEdgeLengthFactor, Inherited)

// 테이블 항목 하나의 비교·쓰기다. 비교는 편집 시스템의 같은 값 규칙(ValueSame — 실수는 비트
// 같음)이고 쓰기는 깊은 복사(TryCopyValue — 실패하면 대상이 그대로)다.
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

// 공개 테이블이다.
constexpr TerrainSharedProperty TerrainSharedPropertyTable[] = {
    ROCKS_TERRAIN_SHARED_PROPERTIES_ALL(ROCKS_TERRAIN_SHARED_ENTRY)
#if ROCKS_WITH_EDITOR_DATA
        ROCKS_TERRAIN_SHARED_PROPERTIES_EDITOR(ROCKS_TERRAIN_SHARED_ENTRY)
#endif
};

// 공개 테이블과 같은 순서의 비교·쓰기 테이블이다.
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
    // 테이블 순서의 이름 토큰이다(registry pool에 없으면 None — 어느 region도 그 이름을 표시하지
    // 않았다).
    Name names[TerrainSharedPropertyCount]{};
};

// 테이블 순서의 덮어쓰기 마커 이름 토큰을 registry 이름 pool에서 찾는다. pool에 없는
// 이름(NotFound)은 어느 region도 표시하지 않은 것이라 None으로 둔다. 그 밖의 실패는 마커를 읽을 수
// 없다는 뜻이라 Error 로그와 함께 돌려준다(마커를 무시하면 덮어쓴 값을 덮는다).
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
                       "Terrain shared property override name '{Name}' could not be looked up: "
                       "{Error}",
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

// regions 가운데 하나라도 쓸 필드를 fields(테이블 순서)에 표시한다. 편집 항목은 이 필드만이다 —
// undo 기록이 region마다 항목 수만큼 값을 담는다.
Result<void> TerrainSharedFindDiffering(const TerrainSharedCopy& copy,
                                        Span<const ObjectHandle> regions,
                                        bool (&fields)[TerrainSharedPropertyCount]) noexcept {
    World& world = *copy.world;
    return world.With<Terrain>(copy.terrain, [&](Terrain& owner) noexcept -> Result<void> {
        for (const ObjectHandle handle : regions) {
            auto compared = world.With<TerrainRegion>(handle, [&](TerrainRegion& region) noexcept {
                for (usize index = 0; index < TerrainSharedPropertyCount; ++index) {
                    fields[index] = fields[index] ||
                                    (TerrainSharedCopies(copy, region, index) &&
                                     !TerrainSharedPropertyOpsTable[index].same(region, owner));
                }
            });
            if (!compared) {
                return compared;
            }
        }

        return Result<void>::Success();
    });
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

// 테이블에 없는 이름의 색인이다.
constexpr usize TerrainSharedNoIndex = TerrainSharedPropertyCount;

// 덮어쓰기 마커 필드 이름이다.
constexpr StringView TerrainSharedOverrideField = "overriddenSharedProperties";

// 마커 토글 한 번의 상태다(EditObjects 콜백이 받는다).
struct TerrainSharedOverride {
    World* world = nullptr;
    ObjectHandle terrain{};
    // 쓰기 사본의 allocator다(region 객체 allocator).
    Allocator* allocator = nullptr;
    // 마커 필드의 테이블 색인과 이름 토큰이다.
    usize index = 0;
    Name name{};
    bool overridden = false;
    // 테이블 순서의 이름 토큰이다(넣을 자리 찾기 — pool에 없으면 None).
    Name names[TerrainSharedPropertyCount]{};
};

// 이름의 테이블 색인이다(FindTerrainSharedProperty 규칙 — 없으면 TerrainSharedNoIndex).
usize TerrainSharedIndexOf(StringView name) noexcept {
    const TerrainSharedProperty* found = FindTerrainSharedProperty(name);
    return found == nullptr ? TerrainSharedNoIndex
                            : static_cast<usize>(found - TerrainSharedPropertyTable);
}

// 마커 하나의 테이블 색인이다(테이블에 없는 이름은 TerrainSharedNoIndex — 맨 뒤로 본다).
usize TerrainSharedMarkIndex(const TerrainSharedOverride& state, Name marked) noexcept {
    for (usize index = 0; index < TerrainSharedPropertyCount; ++index) {
        if (state.names[index] != Name{} && state.names[index] == marked) {
            return index;
        }
    }

    return TerrainSharedNoIndex;
}

// 붙이기는 마커가 없는 region, 떼기는 마커가 있거나 값이 주인과 다른 region이 바뀐다(UE 떼기는
// 마커와 관계없이 주인 값을 복사한다 — 바뀔 것이 없는 region만 뺀다).
bool TerrainSharedOverrideDiffers(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& state = *static_cast<const TerrainSharedOverride*>(user);
    World& world = *state.world;
    auto differs = world.With<Terrain>(state.terrain, [&](Terrain& owner) noexcept {
        return world.With<TerrainRegion>(object, [&](TerrainRegion& region) noexcept {
            const bool marked = TerrainSharedIsOverridden(region, state.name);
            if (state.overridden) {
                return !marked;
            }

            return marked || !TerrainSharedPropertyOpsTable[state.index].same(region, owner);
        });
    });
    // 판정할 수 없으면 참이다(쓰기가 그 오류를 낸다 — EditDiffersFunction 규칙).
    return !differs || differs.Value();
}

// 마커를 테이블 순서 자리에 넣는다(테이블 순서상 뒤에 오는 첫 이름 앞).
EditWrite TerrainSharedAddMark(const TerrainSharedOverride& state, TerrainRegion& region) noexcept {
    EditWrite result;
    Array<Name>& marks = region.overriddenSharedProperties;
    usize position = marks.Size();
    for (usize at = 0; at < marks.Size(); ++at) {
        if (TerrainSharedMarkIndex(state, marks[at]) > state.index) {
            position = at;
            break;
        }
    }

    if (auto inserted = marks.TryInsert(state.name, position); !inserted) {
        result.error = inserted.Error();
        return result;
    }

    result.state = EditWriteState::Written;
    result.changed = true;
    return result;
}

// 주인 값을 쓴 뒤 마커를 모두 뺀다(값 쓰기가 실패하면 아무것도 쓰지 않는다).
EditWrite TerrainSharedRemoveMark(const TerrainSharedOverride& state, const Terrain& owner,
                                  TerrainRegion& region) noexcept {
    EditWrite result;
    const TerrainSharedPropertyOps& ops = TerrainSharedPropertyOpsTable[state.index];
    if (!ops.same(region, owner)) {
        if (auto assigned = ops.assign(region, owner, *state.allocator); !assigned) {
            result.error = assigned.Error();
            return result;
        }

        result.changed = true;
    }

    // 이름이 pool에 없으면(None) 어느 region도 표시하지 않았다 — 값만 쓴다.
    Array<Name>& marks = region.overriddenSharedProperties;
    for (usize at = state.name == Name{} ? 0 : marks.Size(); at > 0; --at) {
        if (marks[at - 1] != state.name) {
            continue;
        }

        if (auto removed = marks.TryRemoveAt(at - 1); !removed) {
            result.error = removed.Error();
            result.state = result.changed ? EditWriteState::Partial : EditWriteState::NotWritten;
            return result;
        }

        result.changed = true;
    }

    result.state = EditWriteState::Written;
    return result;
}

EditWrite TerrainSharedOverrideWrite(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& state = *static_cast<const TerrainSharedOverride*>(user);
    World& world = *state.world;
    auto written = world.With<Terrain>(state.terrain, [&](Terrain& owner) noexcept {
        return world.With<TerrainRegion>(object, [&](TerrainRegion& region) noexcept {
            return state.overridden ? TerrainSharedAddMark(state, region)
                                    : TerrainSharedRemoveMark(state, owner, region);
        });
    });
    if (!written) {
        EditWrite failed;
        failed.error = written.Error();
        return failed;
    }

    return written.Value();
}

// 마커 없는 region의 떼기 쓰기다: 값 필드만 주인 값으로 쓴다(마커 필드는 이 편집의 항목이 아니라
// 건드리지 않는다). 나눈 뒤 마커가 생겼으면 쓰지 않고 Busy와 Error 로그다(기록 밖 변경을 막는다).
EditWrite TerrainSharedCopyWrite(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& state = *static_cast<const TerrainSharedOverride*>(user);
    World& world = *state.world;
    auto written = world.With<Terrain>(state.terrain, [&](Terrain& owner) noexcept {
        return world.With<TerrainRegion>(object, [&](TerrainRegion& region) noexcept {
            EditWrite result;
            if (TerrainSharedIsOverridden(region, state.name)) {
                Log::Error(terrain::LogTerrain,
                           "Terrain shared property '{Name}' was not reset on region (slot "
                           "{Slot}): the region was marked as overriding it during the reset",
                           TerrainSharedPropertyTable[state.index].name, object.slot);
                result.error = ErrorCode::Busy;
                return result;
            }

            const TerrainSharedPropertyOps& ops = TerrainSharedPropertyOpsTable[state.index];
            if (!ops.same(region, owner)) {
                if (auto assigned = ops.assign(region, owner, *state.allocator); !assigned) {
                    result.error = assigned.Error();
                    return result;
                }

                result.changed = true;
            }

            result.state = EditWriteState::Written;
            return result;
        });
    });
    if (!written) {
        EditWrite failed;
        failed.error = written.Error();
        return failed;
    }

    return written.Value();
}

// 편집 결과를 더한다(firstError는 먼저 난 것).
void TerrainSharedAddOutcome(EditOutcome& total, const EditOutcome& part) noexcept {
    total.written += part.written;
    total.partial += part.partial;
    total.failed += part.failed;
    total.unchanged += part.unchanged;
    if (total.firstError == ErrorCode::None) {
        total.firstError = part.firstError;
    }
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

namespace {

// 테이블 항목마다의 TerrainProxy 필드 id다(테이블 순서 — 필드가 없으면 0 id, 시험이 왕복으로
// 막는다).
struct TerrainSharedFieldIds {
    Guid ids[TerrainSharedPropertyCount]{};
};

TerrainSharedFieldIds TerrainSharedMakeFieldIds() noexcept {
    TerrainSharedFieldIds made;
    for (const FieldSchema& schema : GeneratedType<TerrainProxy>::Schema().fields) {
        const TerrainSharedProperty* found =
            FindTerrainSharedProperty(StringView(schema.name.Data(), schema.name.Size()));
        if (found != nullptr) {
            made.ids[found - TerrainSharedPropertyTable] = schema.id;
        }
    }

    return made;
}

} // namespace

const TerrainSharedProperty* FindTerrainSharedPropertyByField(Guid field) noexcept {
    if (field == Guid{}) {
        return nullptr;
    }

    // 처음 부를 때 한 번 만든다(함수 안 static 초기화는 스레드 안전 — 생성 스키마는 정적 수명).
    static const TerrainSharedFieldIds fieldIds = TerrainSharedMakeFieldIds();
    for (usize index = 0; index < TerrainSharedPropertyCount; ++index) {
        if (fieldIds.ids[index] == field) {
            return &TerrainSharedPropertyTable[index];
        }
    }

    return nullptr;
}

const TerrainSharedProperty* FindTerrainSharedProperty(StringView name) noexcept {
    for (const TerrainSharedProperty& property : TerrainSharedPropertyTable) {
        if (EqualsIgnoringAsciiCase(property.name, name)) {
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

    bool differing[TerrainSharedPropertyCount] = {};
    if (auto found = TerrainSharedFindDiffering(copy, regions, differing); !found) {
        return Result<EditOutcome>::Failure(found.Error());
    }

    for (usize index = 0; index < TerrainSharedPropertyCount; ++index) {
        if (!differing[index]) {
            continue;
        }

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

    if (items.IsEmpty()) {
        EditOutcome same;
        same.unchanged = static_cast<uint32>(regions.Size());
        return Result<EditOutcome>::Success(same);
    }

    const EditRequest request{
        .objects = regions, .items = items.View(), .origin = EditOrigin::Propagation};
    return EditObjects(registry, world.Access(), request, &TerrainSharedWrite, &copy,
                       &TerrainSharedDiffers);
}

Result<EditOutcome> SetTerrainSharedPropertyOverride(World& world, ObjectHandle terrain,
                                                     Span<const ObjectHandle> regions,
                                                     StringView name, bool overridden,
                                                     EditOrigin origin) noexcept {
    const usize index = TerrainSharedIndexOf(name);
    if (index == TerrainSharedNoIndex ||
        TerrainSharedPropertyTable[index].kind != TerrainSharedPropertyKind::Overridable) {
        Log::Error(terrain::LogTerrain,
                   "Terrain shared property override was rejected: '{Name}' is not an "
                   "overridable terrain shared property",
                   name);
        return Result<EditOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    if (origin != EditOrigin::User && origin != EditOrigin::Tool) {
        Log::Error(terrain::LogTerrain,
                   "Terrain shared property override of '{Name}' was rejected: it must be a user "
                   "or tool edit",
                   name);
        return Result<EditOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    auto ownerGuid =
        world.With<Terrain>(terrain, [](Terrain& owner) noexcept { return owner.terrainGuid; });
    if (!ownerGuid) {
        return Result<EditOutcome>::Failure(ownerGuid.Error());
    }

    // region은 그 지형의 것이어야 한다(UE 떼기는 region 자신의 주인 값을 쓴다 — 소유는 지형 GUID).
    for (const ObjectHandle region : regions) {
        auto regionGuid = world.With<TerrainRegion>(
            region, [](TerrainRegion& value) noexcept { return value.terrainGuid; });
        if (!regionGuid) {
            return Result<EditOutcome>::Failure(regionGuid.Error());
        }

        if (regionGuid.Value() != ownerGuid.Value()) {
            Log::Error(terrain::LogTerrain,
                       "Terrain shared property override of '{Name}' was rejected: region "
                       "'{Region}' (slot {RegionSlot}) does not belong to terrain '{Terrain}' "
                       "(slot {TerrainSlot})",
                       name, TerrainSharedObjectName(world, region).View(), region.slot,
                       TerrainSharedObjectName(world, terrain).View(), terrain.slot);
            return Result<EditOutcome>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (regions.IsEmpty()) {
        return Result<EditOutcome>::Success(EditOutcome{});
    }

    ObjectRegistry& registry = world.Objects();
    NamePool* pool = registry.Names();
    const StringView field = TerrainSharedPropertyTable[index].name;
    if (pool == nullptr) {
        Log::Error(terrain::LogTerrain,
                   "Terrain shared property override of '{Name}' needs the object name pool",
                   field);
        return Result<EditOutcome>::Failure(ErrorCode::Unsupported);
    }

    TerrainSharedOverride state;
    state.world = &world;
    state.terrain = terrain;
    state.allocator = &registry.ObjectAllocator();
    state.index = index;
    state.overridden = overridden;
    auto token = overridden ? pool->TryIntern(field) : pool->TryFind(field);
    // 떼는 이름이 pool에 없으면(NotFound) 어느 region도 표시하지 않았다 — 이름은 None으로 두고 값만
    // 주인 값으로 쓴다(UE 떼기와 같다).
    if (token) {
        state.name = token.Value();
    } else if (overridden || token.Error() != ErrorCode::NotFound) {
        Log::Error(terrain::LogTerrain,
                   "Terrain shared property override name '{Name}' could not be resolved: "
                   "{Error}",
                   field, ErrorCodeName(token.Error()));
        return Result<EditOutcome>::Failure(token.Error());
    }

    if (auto looked = TerrainSharedLookupNames(registry, state.names); !looked) {
        return Result<EditOutcome>::Failure(looked.Error());
    }

    auto lease = registry.Types().Acquire(ObjectTypeIdOf<TerrainRegion>());
    if (!lease) {
        return Result<EditOutcome>::Failure(lease.Error());
    }

    constexpr usize TerrainSharedOverrideItems = 2;
    Array<PropertyPathBuffer> paths(TerrainAllocator());
    if (auto reserved = paths.TryResize(TerrainSharedOverrideItems); !reserved) {
        return Result<EditOutcome>::Failure(reserved.Error());
    }

    const StringView itemNames[TerrainSharedOverrideItems] = {TerrainSharedOverrideField, field};
    for (usize item = 0; item < TerrainSharedOverrideItems; ++item) {
        if (auto parsed = ParsePropertyPath(lease.Value(), itemNames[item], paths[item]); !parsed) {
            Log::Error(terrain::LogTerrain,
                       "Terrain shared property override field '{Name}' is not a field of the "
                       "terrain region type",
                       itemNames[item]);
            return Result<EditOutcome>::Failure(parsed.Error());
        }
    }

    // 붙이기는 마커만, 떼기는 마커와 그 값 필드를 쓴다(undo가 둘을 함께 되돌린다).
    const EditItem items[TerrainSharedOverrideItems] = {
        {paths[0].View(), EditChangeKind::Committed}, {paths[1].View(), EditChangeKind::Committed}};
    if (overridden) {
        const EditRequest request{
            .objects = regions, .items = Span<const EditItem>(items, 1), .origin = origin};
        return EditObjects(registry, world.Access(), request, &TerrainSharedOverrideWrite, &state,
                           &TerrainSharedOverrideDiffers);
    }

    // 떼기는 region을 마커로 나눈다. 마커 없는 region의 값 쓰기는 주인 값 복사라 Propagation이다
    // (TerrainRegion::CanEdit는 마커 없는 필드의 User·Tool 편집을 잠근다 — UE CopyProperty도
    // CanEditChange를 거치지 않는다).
    Array<ObjectHandle> markedRegions(TerrainAllocator());
    Array<ObjectHandle> unmarkedRegions(TerrainAllocator());
    for (const ObjectHandle region : regions) {
        auto marked = world.With<TerrainRegion>(region, [&](TerrainRegion& value) noexcept {
            return TerrainSharedIsOverridden(value, state.name);
        });
        if (!marked) {
            return Result<EditOutcome>::Failure(marked.Error());
        }

        auto pushed = marked.Value() ? markedRegions.TryPushBack(region)
                                     : unmarkedRegions.TryPushBack(region);
        if (!pushed) {
            return Result<EditOutcome>::Failure(pushed.Error());
        }
    }

    EditOutcome outcome;
    if (!markedRegions.IsEmpty()) {
        const EditRequest request{.objects = markedRegions.View(),
                                  .items = Span<const EditItem>(items, TerrainSharedOverrideItems),
                                  .origin = origin};
        auto edited = EditObjects(registry, world.Access(), request, &TerrainSharedOverrideWrite,
                                  &state, &TerrainSharedOverrideDiffers);
        if (!edited) {
            return edited;
        }

        TerrainSharedAddOutcome(outcome, edited.Value());
    }

    if (!unmarkedRegions.IsEmpty()) {
        const EditRequest request{.objects = unmarkedRegions.View(),
                                  .items = Span<const EditItem>(items + 1, 1),
                                  .origin = EditOrigin::Propagation};
        auto edited = EditObjects(registry, world.Access(), request, &TerrainSharedCopyWrite,
                                  &state, &TerrainSharedOverrideDiffers);
        // 앞 편집이 이미 쓰였으면 Failure로 돌려줄 수 없다(Failure는 아무것도 쓰지 않음이다) —
        // 마커 없는 region 모두를 실패로 센다.
        if (!edited && markedRegions.IsEmpty()) {
            return edited;
        }

        if (!edited) {
            Log::Error(terrain::LogTerrain,
                       "Terrain shared property '{Name}' was reset on {Written} marked region(s) "
                       "but not on {Unmarked} unmarked region(s): {Error}",
                       field, outcome.written, unmarkedRegions.Size(),
                       ErrorCodeName(edited.Error()));
            EditOutcome rejected;
            rejected.failed = static_cast<uint32>(unmarkedRegions.Size());
            rejected.firstError = edited.Error();
            TerrainSharedAddOutcome(outcome, rejected);
        } else {
            TerrainSharedAddOutcome(outcome, edited.Value());
        }
    }

    return Result<EditOutcome>::Success(outcome);
}
#endif

#if ROCKS_WITH_EDITOR_DATA
namespace {

// 지금 값(current)과 주인에 맞는 값(expected)이다.
struct TerrainSharedAlignment {
    Transform current = Transform::Identity();
    Transform expected = Transform::Identity();
};

// region root의 지금 transform과 맞는 transform을 읽는다. 어느 root가 다른 component에 붙어 있으면
// InvalidArgument(Error 로그)다.
Result<TerrainSharedAlignment>
TerrainSharedReadAlignment(World& world, ObjectHandle terrain, const TerrainSharedPlacement& owner,
                           ObjectHandle region, const TerrainSharedPlacement& proxy) noexcept {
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

        return Result<TerrainSharedAlignment>::Failure(error);
    }

    const Transform& actorToWorld = ownerTransform.Value();
    const IntVec2 offset{proxy.sectionBase.x - owner.sectionBase.x,
                         proxy.sectionBase.y - owner.sectionBase.y};
    const Vec3d local(static_cast<double>(offset.x), static_cast<double>(offset.y), 0.0);
    TerrainSharedAlignment alignment;
    alignment.current = regionTransform.Value();
    alignment.expected =
        Transform(actorToWorld.rotation, actorToWorld.TransformPoint(local), actorToWorld.scale);
    return Result<TerrainSharedAlignment>::Success(alignment);
}

// region transform 맞춤의 본체다(주인·region 값을 읽은 뒤 — 직접 쓰는 두 공개 함수가 같이 쓴다).
Result<bool> TerrainSharedAlignPlacements(World& world, ObjectHandle terrain,
                                          const TerrainSharedPlacement& owner, ObjectHandle region,
                                          const TerrainSharedPlacement& proxy) noexcept {
    auto alignment = TerrainSharedReadAlignment(world, terrain, owner, region, proxy);
    if (!alignment) {
        return Result<bool>::Failure(alignment.Error());
    }

    const Transform& current = alignment.Value().current;
    const Transform& expected = alignment.Value().expected;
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

// 주인·region의 배치 값을 읽는다(형이 다르면 그 조회 오류).
template <typename Proxy>
Result<TerrainSharedPlacement> TerrainSharedReadPlacement(World& world,
                                                          ObjectHandle proxy) noexcept {
    return world.With<Proxy>(proxy, [](Proxy& value) noexcept {
        return TerrainSharedPlacement{value.sectionBase, value.SceneRootHandle()};
    });
}

// transform 멤버 하나의 경로 이름과 값이다.
struct TerrainSharedTransformMember {
    StringView path;
    double (*read)(const Transform& transform) noexcept;
};

constexpr TerrainSharedTransformMember TerrainSharedTransformMembers[] = {
    {"relativeTransform.translation.x",
     [](const Transform& value) noexcept { return value.translation.x; }},
    {"relativeTransform.translation.y",
     [](const Transform& value) noexcept { return value.translation.y; }},
    {"relativeTransform.translation.z",
     [](const Transform& value) noexcept { return value.translation.z; }},
    {"relativeTransform.rotation.x",
     [](const Transform& value) noexcept { return value.rotation.x; }},
    {"relativeTransform.rotation.y",
     [](const Transform& value) noexcept { return value.rotation.y; }},
    {"relativeTransform.rotation.z",
     [](const Transform& value) noexcept { return value.rotation.z; }},
    {"relativeTransform.rotation.w",
     [](const Transform& value) noexcept { return value.rotation.w; }},
    {"relativeTransform.scale.x", [](const Transform& value) noexcept { return value.scale.x; }},
    {"relativeTransform.scale.y", [](const Transform& value) noexcept { return value.scale.y; }},
    {"relativeTransform.scale.z", [](const Transform& value) noexcept { return value.scale.z; }},
};

constexpr usize TerrainSharedTransformMemberCount =
    sizeof(TerrainSharedTransformMembers) / sizeof(TerrainSharedTransformMembers[0]);

// region transform 편집 한 번의 상태다(EditObjects 콜백이 받는다). expected는 대상 순서, paths는
// TerrainSharedTransformMembers 순서다.
struct TerrainSharedTransformEdit {
    World* world = nullptr;
    Span<const Transform> expected;
    PropertyPathBuffer paths[TerrainSharedTransformMemberCount];
};

bool TerrainSharedTransformDiffers(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    const auto& edit = *static_cast<const TerrainSharedTransformEdit*>(user);
    auto differs = edit.world->With<SceneComponent>(object, [&](SceneComponent& scene) noexcept {
        return !TerrainSharedSameTransform(scene.RelativeTransform(), edit.expected[objectIndex]);
    });
    // 판정할 수 없으면 참이다(쓰기가 그 오류를 낸다 — EditDiffersFunction 규칙).
    return !differs || differs.Value();
}

EditWrite TerrainSharedTransformWrite(void* user, ObjectHandle object,
                                      uint32 objectIndex) noexcept {
    // 경로 쓰기는 생성 setter를 지나 변환 전파를 미룬다. 실행 중 API(SetRelativeTransform)는 통지
    // 묶음 안에서 바로 전파해 구독자가 나머지 region이 옛 자리인 상태를 본다(Docs/Design/
    // WorldEditing.ko.md 3.1절 3항).
    const auto& edit = *static_cast<const TerrainSharedTransformEdit*>(user);
    World& world = *edit.world;
    const Transform& expected = edit.expected[objectIndex];
    EditWrite result;
    for (usize index = 0; index < TerrainSharedTransformMemberCount; ++index) {
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::Float64;
        value.float64 = TerrainSharedTransformMembers[index].read(expected);
        if (auto written =
                PathWrite(world.Objects(), world.Access(), object, edit.paths[index].View(), value);
            !written) {
            result.error = written.Error();
            result.state = result.changed ? EditWriteState::Partial : EditWriteState::NotWritten;
            return result;
        }

        // 대상은 differs가 고른 객체라 끝까지 쓰면 값이 다르다.
        result.changed = true;
    }

    result.state = EditWriteState::Written;
    return result;
}

} // namespace

Result<EditOutcome> EditTerrainRegionTransforms(World& world, ObjectHandle terrain,
                                                Span<const ObjectHandle> regions) noexcept {
    auto owner = TerrainSharedReadPlacement<Terrain>(world, terrain);
    if (!owner) {
        return Result<EditOutcome>::Failure(owner.Error());
    }

    EditOutcome rejected;
    Array<ObjectHandle> roots(TerrainAllocator());
    Array<Transform> expected(TerrainAllocator());
    for (const ObjectHandle region : regions) {
        auto proxy = TerrainSharedReadPlacement<TerrainRegion>(world, region);
        if (!proxy) {
            return Result<EditOutcome>::Failure(proxy.Error());
        }

        auto alignment =
            TerrainSharedReadAlignment(world, terrain, owner.Value(), region, proxy.Value());
        if (!alignment) {
            // 이 region만 빼고 나머지를 맞춘다.
            EditOutcome failed;
            failed.failed = 1;
            failed.firstError = alignment.Error();
            TerrainSharedAddOutcome(rejected, failed);
            continue;
        }

        if (auto added = roots.TryPushBack(proxy.Value().root); !added) {
            return Result<EditOutcome>::Failure(added.Error());
        }

        if (auto added = expected.TryPushBack(alignment.Value().expected); !added) {
            return Result<EditOutcome>::Failure(added.Error());
        }
    }

    if (roots.IsEmpty()) {
        return Result<EditOutcome>::Success(rejected);
    }

    ObjectRegistry& registry = world.Objects();
    auto lease = registry.Types().Acquire(ObjectTypeIdOf<SceneComponent>());
    if (!lease) {
        return Result<EditOutcome>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), "relativeTransform", path); !parsed) {
        Log::Error(terrain::LogTerrain,
                   "Terrain region transforms could not be edited: the scene component type has no "
                   "relativeTransform field");
        return Result<EditOutcome>::Failure(parsed.Error());
    }

    TerrainSharedTransformEdit edit;
    edit.world = &world;
    edit.expected = expected.View();
    for (usize index = 0; index < TerrainSharedTransformMemberCount; ++index) {
        const StringView member = TerrainSharedTransformMembers[index].path;
        if (auto parsed = ParsePropertyPath(lease.Value(), member, edit.paths[index]); !parsed) {
            Log::Error(terrain::LogTerrain,
                       "Terrain region transforms could not be edited: the scene component type "
                       "has no {Member} member",
                       member);
            return Result<EditOutcome>::Failure(parsed.Error());
        }
    }

    const EditItem items[] = {EditItem{path.View(), EditChangeKind::Committed}};
    const EditRequest request{
        .objects = roots.View(), .items = items, .origin = EditOrigin::Propagation};
    auto edited = EditObjects(registry, world.Access(), request, &TerrainSharedTransformWrite,
                              &edit, &TerrainSharedTransformDiffers);
    if (!edited) {
        return edited;
    }

    TerrainSharedAddOutcome(rejected, edited.Value());
    return Result<EditOutcome>::Success(rejected);
}

Result<bool> AlignTerrainRegionTransform(World& world, ObjectHandle terrain,
                                         ObjectHandle region) noexcept {
    auto owner = TerrainSharedReadPlacement<Terrain>(world, terrain);
    if (!owner) {
        return Result<bool>::Failure(owner.Error());
    }

    auto proxy = TerrainSharedReadPlacement<TerrainRegion>(world, region);
    if (!proxy) {
        return Result<bool>::Failure(proxy.Error());
    }

    return TerrainSharedAlignPlacements(world, terrain, owner.Value(), region, proxy.Value());
}

Result<void> AssignTerrainSharedProperties(World& world, const TerrainProxy& source,
                                           TerrainProxy& target) noexcept {
    for (const TerrainSharedPropertyOps& ops : TerrainSharedPropertyOpsTable) {
        if (auto assigned = ops.assign(target, source, world.Objects().ObjectAllocator());
            !assigned) {
            return assigned;
        }
    }

    return Result<void>::Success();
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

        if (auto resent = region.ResendRenderValues(); !resent) {
            Log::Error(
                terrain::LogTerrain,
                "Terrain render values of region '{Region}' (slot {RegionSlot}) could not be "
                "sent again after it was synchronized with its terrain: {Error}",
                TerrainSharedObjectName(world, region.Handle()).View(), region.Handle().slot,
                ErrorCodeName(resent.Error()));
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
