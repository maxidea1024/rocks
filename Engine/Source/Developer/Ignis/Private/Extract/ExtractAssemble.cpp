#include "../Fingerprint/BakeFingerprints.h"
#include "BakeTargetLevelLess.h"
#include "ExtractGameLane.h"
#include "ExtractState.h"
#include "IsComponent.h"
#include "LightValues.h"
#include "SharedSurfaces.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Scene/BakeShadowChannels.h>
#include <Material/EngineMaterialIds.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>
#include <string.h>

// 조립 단계다(Docs/Design/Ignis 14.8.3·14.8.4절): 장면 원점을 정하고, 14.8.3절 순서로 정렬해
// 번호를 다시 매기고, 대상 Level 테이블·IGN001·IGN006을 더하고, 진단을 정렬해 EntityRef로 바꾼다.
// 결과는 World 순회 순서·스레드 수와 관계없이 같다.
namespace rocks::bake_extract {

namespace extract_assemble {

namespace {

constexpr uint32 NoMesh = NumericLimits<uint32>::Max();

Vec3 ToFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

BakeTransform TransformOf(const Mat4d& world, const Vec3d& origin) noexcept {
    BakeTransform transform;
    transform.axisX = ToFloat(world.Row(0).Xyz());
    transform.axisY = ToFloat(world.Row(1).Xyz());
    transform.axisZ = ToFloat(world.Row(2).Xyz());
    transform.translation = ToFloat(world.Row(3).Xyz() - origin);
    return transform;
}

// 메시 인스턴스(가림 포함) world 경계 상자 중심을 cm 정수로 내린 값이다. 없으면 0이다(4.4절). 하늘
// 전용은 뺀다: Movable 물체를 옮겨도 굽는 물체의 결과가 바뀌지 않아야 한다.
Vec3d OriginOf(const ExtractState& state) noexcept {
    Vec3d low(NumericLimits<double>::Max(), NumericLimits<double>::Max(),
              NumericLimits<double>::Max());
    Vec3d high(-NumericLimits<double>::Max(), -NumericLimits<double>::Max(),
               -NumericLimits<double>::Max());
    bool isEmpty = true;
    for (const InstanceRecord& instance : state.instances) {
        const MeshComponent& component = state.meshComponents[instance.component];
        if (component.skyOnly) {
            continue;
        }

        isEmpty = false;
        const MeshBuildBounds& bounds = state.meshes[component.mesh].lods[instance.lod].bounds;
        for (uint32 corner = 0; corner < 8; ++corner) {
            const Vec3d local((corner & 1) != 0 ? bounds.boxMax.x : bounds.boxMin.x,
                              (corner & 2) != 0 ? bounds.boxMax.y : bounds.boxMin.y,
                              (corner & 4) != 0 ? bounds.boxMax.z : bounds.boxMin.z);
            const Vec3d point = InstanceWorld(component, instance.element).TransformPoint(local);
            low = Vec3d(math::Min(low.x, point.x), math::Min(low.y, point.y),
                        math::Min(low.z, point.z));
            high = Vec3d(math::Max(high.x, point.x), math::Max(high.y, point.y),
                         math::Max(high.z, point.z));
        }
    }

    if (isEmpty) {
        return Vec3d(0.0, 0.0, 0.0);
    }

    return Vec3d(math::Floor((low.x + high.x) * 0.5), math::Floor((low.y + high.y) * 0.5),
                 math::Floor((low.z + high.z) * 0.5));
}

bool InstanceLess(const InstanceRecord& left, const InstanceRecord& right) noexcept {
    if (!(left.key == right.key)) {
        return LightBakeKeyLess(left.key, right.key);
    }

    if (left.subIndex != right.subIndex) {
        return left.subIndex < right.subIndex;
    }

    return left.lod < right.lod;
}

bool AssetLess(const AssetId& left, const AssetId& right) noexcept {
    return GuidLess(left.value, right.value);
}

// 장면 메시의 순서다: 에셋, 곧은 모양 먼저, 휜 모양끼리는 모양 키 순. 모양 키가 같은 휜 모양은
// 하나뿐이라 World에 넣은 순서와 관계없다.
bool MeshShapeLess(const MeshAsset& left, const MeshAsset& right) noexcept {
    if (!(left.asset == right.asset)) {
        return AssetLess(left.asset, right.asset);
    }

    const bool leftBent = left.straightMesh != MeshAsset::NotBent;
    const bool rightBent = right.straightMesh != MeshAsset::NotBent;
    if (leftBent != rightBent) {
        return rightBent;
    }

    return memcmp(left.shapeKey.bytes, right.shapeKey.bytes, ContentHash::Bytes) < 0;
}

// 굽기 LOD 빌드 결과를 BakeMesh로 옮긴다(라이트맵 UV는 제약 뒤 좌표 번호 채널 — 없으면 빈다).
Result<void> FillMesh(const MeshAsset& asset, uint32 variant, uint32 lod, BakeMesh& out) noexcept {
    const StaticMeshBuildResult& built = asset.lods[lod];
    const usize vertices = built.VertexCount();
    out.asset = asset.asset;
    out.variant = variant;
    out.lod = lod;
    const bool hasLightmapUvs = !asset.isAssembly && asset.lightmapChannel < built.texCoordChannels;
    if (!out.positions.TryReserve(vertices) || !out.normals.TryReserve(vertices) ||
        !out.tangents.TryReserve(vertices) || !out.uv0.TryReserve(vertices) ||
        !out.lightmapUvs.TryReserve(hasLightmapUvs ? vertices : 0) ||
        !out.colors.TryReserve(built.colors.Size()) ||
        !out.indices.TryReserve(built.indices.Size()) ||
        !out.sections.TryReserve(built.sections.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize vertex = 0; vertex < vertices; ++vertex) {
        (void)out.positions.TryPushBack(built.positions[vertex]);
        (void)out.normals.TryPushBack(built.normals[vertex]);
        const Vec3& tangent = built.tangents[vertex];
        (void)out.tangents.TryPushBack(
            Vec4(tangent.x, tangent.y, tangent.z, built.binormalSigns[vertex]));
        (void)out.uv0.TryPushBack(built.texCoordChannels > 0 ? built.texCoords[vertex]
                                                             : Vec2(0.0f, 0.0f));
        if (hasLightmapUvs) {
            (void)out.lightmapUvs.TryPushBack(
                built.texCoords[asset.lightmapChannel * vertices + vertex]);
        }
    }

    for (const Vec4& color : built.colors) {
        (void)out.colors.TryPushBack(LinearColor(color.x, color.y, color.z, color.w));
    }

    for (const uint32 index : built.indices) {
        (void)out.indices.TryPushBack(index);
    }

    for (const MeshBuildSection& section : built.sections) {
        (void)out.sections.TryPushBack(BakeMeshSection{section.firstIndex, section.triangleCount});
    }

    return Result<void>::Success();
}

// 키 순서 정렬이다(광원·볼륨·portal — 같은 키는 없다).
template <class T, class KeyOf>
void SortByKey(Array<T>& values, KeyOf keyOf) noexcept {
    algo::Sort(values.View(), [&](const T& left, const T& right) noexcept {
        return LightBakeKeyLess(keyOf(left), keyOf(right));
    });
}

// bakedObjects에 아직 없는 컴포넌트다.
constexpr uint32 NoObject = NumericLimits<uint32>::Max();

// 방금 더한 할당의 객체를 적는다. object는 그 컴포넌트의 bakedObjects 번호이고, 처음이면 objects에
// 더해 매긴다(MakeBakedObjects가 objects를 bakedObjects로 바꾼다).
Result<void> AddAllocationObject(ObjectHandle component, uint32& object,
                                 Array<ObjectHandle>& objects, BakeExtractResult& out) noexcept {
    if (object == NoObject) {
        object = static_cast<uint32>(objects.Size());
        if (auto pushed = objects.TryPushBack(component); !pushed) {
            return pushed;
        }
    }

    return out.allocationObjects.TryPushBack(object);
}

// 라이트맵을 받는 메시를 out.lightmapMeshes에 적는다. isLightmapped는 state.meshes마다다. 휜 모양은
// 곧은 메시와 에셋과 UV가 같아 하나가 된다.
Result<void> ListLightmapMeshes(const ExtractState& state, Span<const bool> isLightmapped,
                                BakeExtractResult& out) noexcept {
    Array<BakeLightmapMesh> meshes(state.allocator);
    for (usize index = 0; index < state.meshes.Size(); ++index) {
        const MeshAsset& mesh = state.meshes[index];
        if (!isLightmapped[index]) {
            continue;
        }

        if (auto pushed = meshes.TryPushBack({mesh.asset, mesh.uvKey}); !pushed) {
            return pushed;
        }
    }

    algo::Sort(meshes.View(),
               [](const BakeLightmapMesh& left, const BakeLightmapMesh& right) noexcept {
                   return AssetLess(left.mesh, right.mesh);
               });
    for (const BakeLightmapMesh& mesh : meshes) {
        const usize count = out.lightmapMeshes.Size();
        if (count > 0 && out.lightmapMeshes[count - 1].mesh == mesh.mesh) {
            continue;
        }

        if (auto pushed = out.lightmapMeshes.TryPushBack(mesh); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 적어 둔 물체의 참조를 만든다. 그 사이에 사라졌으면 NotReady다. 지운 물체는 메모리를 거두기 전까지
// World 밖의 물체로 보이므로, 오류 대신 물체가 있는지를 본다.
Result<EntityRef> ReferTo(World& world, Allocator& allocator, ObjectHandle object) noexcept {
    auto reference = world.MakeEntityRef(allocator, object);
    const bool isGone = !reference && !IsA<Component>(world, object) && !IsA<Actor>(world, object);
    return isGone ? Result<EntityRef>::Failure(ErrorCode::NotReady) : Move(reference);
}

// 할당이 있는 컴포넌트의 참조를 만든다.
Result<void> MakeBakedObjects(ExtractState& state, Span<const ObjectHandle> objects,
                              BakeExtractResult& out) noexcept {
    if (auto reserved = out.bakedObjects.TryReserve(objects.Size()); !reserved) {
        return reserved;
    }

    return state.lane.RunEach(ExtractJobKind::MakeEntityRef, objects.Size(),
                              [&](ExtractGame& game, usize index) noexcept -> Result<void> {
                                  auto reference = ReferTo(
                                      game.world, out.bakedObjects.GetAllocator(), objects[index]);
                                  if (!reference) {
                                      return Result<void>::Failure(reference.Error());
                                  }

                                  return out.bakedObjects.TryPushBack(Move(reference.Value()));
                              });
}

// 순회한 Level에 번호를 준다: 주 Level이 0이고 나머지는 1부터 (에셋 id, 인스턴스 Guid) 순이다.
// 결과를 게시할 번호를 scene.bakedLevels에 담는다.
Result<void> NumberLevels(const ExtractState& state, BakeExtractResult& out) noexcept {
    BakeTargetLevel main;
    for (const TargetLevelRecord& record : state.levels) {
        main = record.main ? record.target : main;
    }

    if (!out.levels.TryReserve(state.levels.Size() + 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    (void)out.levels.TryPushBack(main);
    for (const TargetLevelRecord& record : state.levels) {
        // 저장하지 않은 Level은 여럿이어도 대상이 같다.
        if (!out.levels.Contains(record.target)) {
            (void)out.levels.TryPushBack(record.target);
        }
    }

    algo::Sort(out.levels.View().Slice(1, out.levels.Size() - 1), BakeTargetLevelLess);
    for (uint32 number = 0; number < out.levels.Size(); ++number) {
        bool isBaked = false;
        for (const TargetLevelRecord& record : state.levels) {
            isBaked = isBaked || (record.inBuildSet && record.target == out.levels[number]);
        }

        if (isBaked && !out.scene.bakedLevels.TryPushBack(number)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// NumberLevels가 준 번호다. 인스턴스는 순회한 Level의 것이므로 늘 있다.
uint32 LevelNumberOf(const BakeExtractResult& out, const BakeTargetLevel& level) noexcept {
    if (level == out.levels[0]) {
        return 0;
    }

    const Span<const BakeTargetLevel> others = out.levels.View().Slice(1, out.levels.Size() - 1);
    return static_cast<uint32>(algo::LowerBound(others, level, BakeTargetLevelLess)) + 1;
}

// 메시·인스턴스·할당·머티리얼 조합을 채운다.
Result<void> AssembleInstances(ExtractState& state, BakeExtractResult& out) noexcept {
    BakeScene& scene = out.scene;
    Allocator& allocator = state.allocator;

    // 인스턴스 정렬(번호 배열을 정렬해 큰 기록을 옮기지 않는다).
    Array<uint32>& order = state.instanceOrder;
    if (auto resized = order.TryResize(state.instances.Size()); !resized) {
        return resized;
    }

    for (uint32 index = 0; index < order.Size(); ++index) {
        order[index] = index;
    }

    algo::Sort(order.View(), [&](uint32 left, uint32 right) noexcept {
        return InstanceLess(state.instances[left], state.instances[right]);
    });
    for (usize index = 1; index < order.Size(); ++index) {
        const InstanceRecord& previous = state.instances[order[index - 1]];
        const InstanceRecord& current = state.instances[order[index]];
        if (!InstanceLess(previous, current)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    // 쓰인 (메시, LOD)를 (AssetId, 모양, LOD) 순으로 번호 매긴다.
    Array<usize> lodBase(allocator);
    usize lodTotal = 0;
    if (auto reserved = lodBase.TryReserve(state.meshes.Size()); !reserved) {
        return reserved;
    }

    for (const MeshAsset& mesh : state.meshes) {
        (void)lodBase.TryPushBack(lodTotal);
        lodTotal += mesh.lods.Size();
    }

    // 펼친 자리마다 메시 번호다.
    Array<uint32> slotMesh(allocator);
    if (auto reserved = slotMesh.TryReserve(lodTotal); !reserved) {
        return reserved;
    }

    for (uint32 mesh = 0; mesh < state.meshes.Size(); ++mesh) {
        for (usize lod = 0; lod < state.meshes[mesh].lods.Size(); ++lod) {
            (void)slotMesh.TryPushBack(mesh);
        }
    }

    Array<uint32> sceneMesh(allocator);
    Array<uint32> usedLods(allocator);
    if (auto resized = sceneMesh.TryResize(lodTotal); !resized) {
        return resized;
    }

    for (uint32& slot : sceneMesh) {
        slot = NoMesh;
    }

    for (const InstanceRecord& instance : state.instances) {
        const uint32 mesh = state.meshComponents[instance.component].mesh;
        const usize slot = lodBase[mesh] + instance.lod;
        if (sceneMesh[slot] == NoMesh) {
            sceneMesh[slot] = 0;
            if (auto pushed = usedLods.TryPushBack(static_cast<uint32>(slot)); !pushed) {
                return pushed;
            }
        }
    }

    // usedLods 원소는 (메시 번호, LOD)를 lodBase로 펼친 자리다.
    auto meshOfSlot = [&](uint32 slot) noexcept { return slotMesh[slot]; };
    algo::Sort(usedLods.View(), [&](uint32 left, uint32 right) noexcept {
        const uint32 leftMesh = meshOfSlot(left);
        const uint32 rightMesh = meshOfSlot(right);
        if (leftMesh != rightMesh) {
            return MeshShapeLess(state.meshes[leftMesh], state.meshes[rightMesh]);
        }

        return left < right;
    });
    if (auto reserved = scene.meshes.TryReserve(usedLods.Size()); !reserved) {
        return reserved;
    }

    // 앞 원소의 메시와 모양 번호다.
    uint32 lastMesh = NoMesh;
    uint32 variant = 0;
    for (uint32 number = 0; number < usedLods.Size(); ++number) {
        const uint32 slot = usedLods[number];
        const uint32 mesh = meshOfSlot(slot);
        if (mesh != lastMesh) {
            const bool isBent = state.meshes[mesh].straightMesh != MeshAsset::NotBent;
            const bool sameAsset =
                lastMesh != NoMesh && state.meshes[lastMesh].asset == state.meshes[mesh].asset;
            variant = isBent ? (sameAsset ? variant + 1 : 1) : 0;
            lastMesh = mesh;
        }

        sceneMesh[slot] = number;
        BakeMesh& bakeMesh = *scene.meshes.TryEmplaceBack(scene.GetAllocator()).Value();
        if (auto filled = FillMesh(state.meshes[mesh], variant,
                                   static_cast<uint32>(slot - lodBase[mesh]), bakeMesh);
            !filled) {
            return filled;
        }
    }

    // 머티리얼 조합은 머티리얼 단계(ResolveMaterials)가 정렬·번역한 것이다.
    if (auto reserved = scene.materialCombos.TryReserve(state.materials.Size()); !reserved) {
        return reserved;
    }

    for (const MaterialRecord& record : state.materials) {
        BakeMaterialCombo combo;
        combo.material = record.material;
        combo.variantHash = record.variantHash;
        combo.instanceChannels = record.instanceChannels;
        (void)scene.materialCombos.TryPushBack(combo);
    }

    const Span<const BakeMaterialCombo> combos = scene.materialCombos.View();
    auto comboOf = [&](const AssetId& material) noexcept {
        return static_cast<uint32>(algo::LowerBound(
            combos, material, [](const BakeMaterialCombo& combo, const AssetId& key) noexcept {
                return AssetLess(combo.material, key);
            }));
    };

    // 컴포넌트마다 out.bakedObjects 번호다.
    Array<uint32> componentObjects(state.allocator);
    Array<ObjectHandle> objects(state.allocator);
    if (!scene.instances.TryReserve(order.Size()) || !out.instanceLevels.TryReserve(order.Size()) ||
        !out.instanceOwners.TryReserve(order.Size()) ||
        !out.instanceFingerprints.TryReserve(order.Size()) ||
        !componentObjects.TryResize(state.meshComponents.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& object : componentObjects) {
        object = NoObject;
    }

    // 메시마다 라이트맵을 받는 인스턴스가 있는지다.
    Array<bool> isLightmapped(state.allocator);
    if (auto sized = isLightmapped.TryResize(state.meshes.Size()); !sized) {
        return sized;
    }

    SharedSurfaces surfaces(state, scene);
    if (auto started = surfaces.Start(); !started) {
        return started;
    }

    uint32 previousComponent = NumericLimits<uint32>::Max();
    for (const uint32 recordNumber : order) {
        const InstanceRecord& record = state.instances[recordNumber];
        const bool isFirst = record.component != previousComponent;
        previousComponent = record.component;
        const MeshComponent& component = state.meshComponents[record.component];
        const MeshAsset& mesh = state.meshes[component.mesh];
        BakeInstance instance;
        instance.key = record.key;
        instance.subIndex = record.subIndex;
        instance.mesh = sceneMesh[lodBase[component.mesh] + record.lod];
        instance.lod = record.lod;
        instance.firstMaterial = static_cast<uint32>(scene.instanceMaterials.Size());
        instance.localToWorld = TransformOf(InstanceWorld(component, record.element), scene.origin);
        instance.flags = record.flags;
        instance.diffuseBoost = component.diffuseBoost;
        instance.emissiveBoost = component.emissiveBoost;
        // 저장할 에셋이 없는 Level(World가 만드는 영구 Level, 저장하지 않은 Level)의 볼륨 벽돌은 주
        // Level이 맡는다. 그러지 않으면 어느 자료에도 들어가지 않는다(14.18.8절).
        instance.level = component.level.level.IsNull() ? 0 : LevelNumberOf(out, component.level);
        instance.lightmapResolution = record.receivableResolution;
        for (const MeshBuildSection& section : mesh.lods[record.lod].sections) {
            if (auto pushed = scene.instanceMaterials.TryPushBack(
                    comboOf(SectionMaterial(component, mesh, section.materialIndex)));
                !pushed) {
                return pushed;
            }
        }

        auto surface = surfaces.OwnerOf(record.component, instance);
        if (!surface) {
            return Result<void>::Failure(surface.Error());
        }

        instance.surfaceInstance = surface.Value();
        // 라이트맵이 없어도 직접광을 가린 물체는 자료에 남는다(9.6절). 런타임이 그 물체의 그림자가
        // 구운 mask에 이미 있는지를 묻는다.
        constexpr uint32 ShadowBit = BakeInstanceFlagBit(BakeInstanceFlags::CastShadow);
        const bool isBakedOccluder = !component.skyOnly && (record.flags & ShadowBit) != 0;
        uint64 fingerprint = 0;
        if (component.instanced) {
            // 컴포넌트의 인스턴스는 순서에서 이어져 있다. 항목은 그 첫째가 모두를 대신한다
            // (14.8.12절).
            if (isBakedOccluder && isFirst && component.givesEntry) {
                auto made =
                    InstancesFingerprint({component.world, mesh.shapeKey, component.placedHash});
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                fingerprint = made.Value();
            }
        } else if (record.resolution > 0 || isBakedOccluder) {
            const InstanceFingerprintInput input{record.lod, component.world,
                                                 component.overridesResolution,
                                                 component.overriddenResolution, mesh.shapeKey};
            auto made = InstanceFingerprint(input);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            fingerprint = made.Value();
        }

        if (record.resolution > 0) {
            isLightmapped[component.mesh] = true;
            instance.allocation = static_cast<uint32>(scene.allocations.Size());
            const BakeAllocation allocation{static_cast<uint32>(scene.instances.Size()),
                                            record.resolution, mesh.lightmapChannel};
            if (auto pushed = scene.allocations.TryPushBack(allocation); !pushed) {
                return pushed;
            }

            if (auto added = AddAllocationObject(component.component,
                                                 componentObjects[record.component], objects, out);
                !added) {
                return added;
            }
        }

        (void)scene.instances.TryPushBack(instance);
        (void)out.instanceLevels.TryPushBack(component.level);
        (void)out.instanceOwners.TryPushBack(component.owner);
        (void)out.instanceFingerprints.TryPushBack(fingerprint);
    }

    if (auto listed = ListLightmapMeshes(state, isLightmapped.View(), out); !listed) {
        return listed;
    }

    return MakeBakedObjects(state, objects.View(), out);
}

// 정적 그림자 채널을 정하고 채널이 모자란 광원마다 IGN007을 낸다(14.11.2절). state.lights와
// scene.lights는 같은 순서다.
Result<void> AssembleShadowChannels(ExtractState& state, BakeScene& scene) noexcept {
    auto channels = AssignShadowChannels(scene, scene.GetAllocator());
    if (!channels) {
        return Result<void>::Failure(channels.Error());
    }

    scene.shadowChannels = Move(channels.Value());
    for (usize index = 0; index < scene.lights.Size(); ++index) {
        const BakeLight& light = scene.lights[index];
        if (scene.shadowChannels[index] != NoShadowMapChannel || !IsShadowChannelCandidate(light)) {
            continue;
        }

        if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::StationaryChannelOverflow,
                                       IgnisDiagnosticSeverity::Warning,
                                       state.lights[index].component, light.key, 0);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 광원·하늘·볼륨·portal을 채운다(키 순, 원점 기준).
Result<void> AssembleLights(ExtractState& state, BakeExtractResult& out) noexcept {
    BakeScene& scene = out.scene;
    SortByKey(state.lights, [](const LightRecord& value) noexcept { return value.light.key; });
    if (!scene.lights.TryReserve(state.lights.Size()) ||
        !out.lightLevels.TryReserve(state.lights.Size()) ||
        !out.lightFingerprints.TryReserve(state.lights.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (LightRecord& record : state.lights) {
        SetBakeLightPosition(record.light, record.worldPosition - scene.origin);
        (void)scene.lights.TryPushBack(Move(record.light));
        (void)out.lightLevels.TryPushBack(record.level);
        (void)out.lightFingerprints.TryPushBack(record.fingerprint);
    }

    SortByKey(state.skyOnlyLights,
              [](const LightRecord& value) noexcept { return value.light.key; });
    for (LightRecord& record : state.skyOnlyLights) {
        SetBakeLightPosition(record.light, record.worldPosition - scene.origin);
    }

    if (auto channels = AssembleShadowChannels(state, scene); !channels) {
        return channels;
    }

    if (!state.skies.IsEmpty() && state.skies[0].usable && state.skies[0].sky.resolution > 0) {
        scene.sky.Emplace(Move(state.skies[0].sky));
    }

    auto volumeKey = [](const VolumeRecord& value) noexcept { return value.key; };
    SortByKey(state.importanceVolumes, volumeKey);
    SortByKey(state.densityVolumes, volumeKey);
    const usize volumes = state.importanceVolumes.Size() + state.densityVolumes.Size();
    if (!scene.importanceVolumes.TryReserve(state.importanceVolumes.Size()) ||
        !scene.densityVolumes.TryReserve(state.densityVolumes.Size()) ||
        !out.volumeLevels.TryReserve(volumes) || !scene.portals.TryReserve(state.portals.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const VolumeRecord& record : state.importanceVolumes) {
        BakeImportanceVolume volume{record.key, record.shape};
        volume.shape.center = record.shape.center - scene.origin;
        (void)scene.importanceVolumes.TryPushBack(volume);
        (void)out.volumeLevels.TryPushBack(record.level);
    }

    for (const VolumeRecord& record : state.densityVolumes) {
        BakeDensityVolume volume{record.key, record.shape, record.allowedMipLevelMin,
                                 record.allowedMipLevelMax};
        volume.shape.center = record.shape.center - scene.origin;
        (void)scene.densityVolumes.TryPushBack(volume);
        (void)out.volumeLevels.TryPushBack(record.level);
    }

    SortByKey(state.portals, [](const PortalRecord& value) noexcept { return value.key; });
    for (const PortalRecord& record : state.portals) {
        (void)scene.portals.TryPushBack(
            BakePortal{record.key, TransformOf(record.world, scene.origin)});
    }

    return Result<void>::Success();
}

// 장면 단위 진단이다: IGN001(광원·하늘·emissive 인스턴스 없음), IGN006(중요도 볼륨 없음).
Result<void> AddSceneDiagnostics(ExtractState& state, const BakeScene& scene) noexcept {
    bool emissive = false;
    for (const InstanceRecord& instance : state.instances) {
        const bool isEmissive =
            (instance.flags &
             BakeInstanceFlagBit(BakeInstanceFlags::UseEmissiveForStaticLighting)) != 0;
        emissive = emissive || (isEmissive && !state.meshComponents[instance.component].skyOnly);
    }

    if (scene.lights.IsEmpty() && state.skies.IsEmpty() && !emissive) {
        if (auto added =
                AddDiagnostic(state, IgnisDiagnosticCode::NothingToBake,
                              IgnisDiagnosticSeverity::Warning, ObjectHandle{}, LightBakeKey{}, 0);
            !added) {
            return added;
        }
    }

    if (scene.importanceVolumes.IsEmpty()) {
        return AddDiagnostic(state, IgnisDiagnosticCode::ImportanceVolumeMissing,
                             IgnisDiagnosticSeverity::Warning, ObjectHandle{}, LightBakeKey{}, 0);
    }

    return Result<void>::Success();
}

bool DiagnosticLess(const PendingDiagnostic& left, const PendingDiagnostic& right) noexcept {
    if (left.code != right.code) {
        return static_cast<uint16>(left.code) < static_cast<uint16>(right.code);
    }

    if (left.hasObject != right.hasObject) {
        return !left.hasObject;
    }

    if (!(left.objectKey == right.objectKey)) {
        return LightBakeKeyLess(left.objectKey, right.objectKey);
    }

    if (left.detail != right.detail) {
        return left.detail < right.detail;
    }

    if (!(left.asset == right.asset)) {
        return GuidLess(left.asset.value, right.asset.value);
    }

    return GuidLess(left.node, right.node);
}

// 진단을 정렬해 EntityRef로 바꾸고 상태를 정한다.
Result<void> FillDiagnostics(ExtractState& state, BakeExtractResult& out) noexcept {
    algo::Sort(state.diagnostics.View(), DiagnosticLess);
    out.hasPassingFailure = state.hasPassingFailure;
    if (auto reserved = out.diagnostics.TryReserve(state.diagnostics.Size()); !reserved) {
        return reserved;
    }

    Allocator& allocator = out.diagnostics.GetAllocator();
    for (const PendingDiagnostic& pending : state.diagnostics) {
        BakeDiagnostic diagnostic(allocator);
        diagnostic.code = pending.code;
        diagnostic.severity = pending.severity;
        diagnostic.objectKey = pending.objectKey;
        diagnostic.detail = pending.detail;
        diagnostic.asset = pending.asset;
        diagnostic.node = pending.node;
        if (pending.severity == IgnisDiagnosticSeverity::Error) {
            out.status = BakeExtractStatus::Blocked;
        }

        (void)out.diagnostics.TryPushBack(Move(diagnostic));
    }

    return state.lane.RunEach(ExtractJobKind::MakeEntityRef, state.diagnostics.Size(),
                              [&](ExtractGame& game, usize index) noexcept -> Result<void> {
                                  const PendingDiagnostic& pending = state.diagnostics[index];
                                  if (!pending.hasObject) {
                                      return Result<void>::Success();
                                  }

                                  auto reference = ReferTo(game.world, allocator, pending.object);
                                  if (!reference) {
                                      return Result<void>::Failure(reference.Error());
                                  }

                                  out.diagnostics[index].object = Move(reference.Value());
                                  return Result<void>::Success();
                              });
}

} // namespace

} // namespace extract_assemble

AssetId SectionMaterial(const MeshComponent& component, const MeshAsset& mesh,
                        uint32 slot) noexcept {
    if (slot < component.overrides.Size() && !component.overrides[slot].IsNull()) {
        return component.overrides[slot];
    }

    if (slot < mesh.slotMaterials.Size() && !mesh.slotMaterials[slot].IsNull()) {
        return mesh.slotMaterials[slot];
    }

    return EngineDefaultSurfaceMaterialId;
}

Result<void> AddDiagnostic(ExtractState& state, IgnisDiagnosticCode code,
                           IgnisDiagnosticSeverity severity, ObjectHandle object,
                           const LightBakeKey& objectKey, uint64 detail) noexcept {
    PendingDiagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.severity = severity;
    diagnostic.object = object;
    diagnostic.objectKey = object.IsNull() ? LightBakeKey{} : objectKey;
    diagnostic.hasObject = !object.IsNull();
    diagnostic.detail = detail;
    return state.diagnostics.TryPushBack(diagnostic);
}

bool HasError(const ExtractState& state) noexcept {
    for (const PendingDiagnostic& diagnostic : state.diagnostics) {
        if (diagnostic.severity == IgnisDiagnosticSeverity::Error) {
            return true;
        }
    }

    return false;
}

Result<void> AssembleScene(ExtractState& state, BakeExtractResult& out) noexcept {
    out.scene.settings = state.settings;
    out.scene.origin = extract_assemble::OriginOf(state);
    if (auto levels = extract_assemble::NumberLevels(state, out); !levels) {
        return levels;
    }

    if (auto instances = extract_assemble::AssembleInstances(state, out); !instances) {
        return instances;
    }

    if (auto lights = extract_assemble::AssembleLights(state, out); !lights) {
        return lights;
    }

    return extract_assemble::AddSceneDiagnostics(state, out.scene);
}

Result<void> AssembleDiagnostics(ExtractState& state, BakeExtractResult& out) noexcept {
    return extract_assemble::FillDiagnostics(state, out);
}

} // namespace rocks::bake_extract
