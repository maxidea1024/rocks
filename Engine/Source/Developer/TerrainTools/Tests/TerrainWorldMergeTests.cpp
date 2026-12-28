// World 편집 묶음·병합 처리 시험이다(Docs/Design/Terrain 2.7절 TN2d1 세부·12.1절 "World 병합" —
// 에디터 데이터 빌드): 묶음의 layer 순서·상태·칸 키·편집 소스·frame, 사라진 component 정리, 주인
// 없음·편집 소스 없음·null layer·null 빼기 항목 오류와 로그, 처리 결과 = TerrainMerge 직접
// 병합(높이· 두 component 경계와 이웃 한 줄 법선·처리 순서 무관), bounds·LOD 오차, 질의 묶음 새 값,
// 예약 없음 무동작, full과 component 예약 합치기, Heightmap만이면 weight·배치 그대로, 0인 칠 layer
// 빼기·칠 layer 순서, 배치 필드는 집합이 바뀔 때만·같은 값은 쓰지 않음·관찰자가 Tool 편집으로 받음,
// 섞기 값 소스 실패는 오류·로그·예약 되돌림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Object/EditObjects.h>
#include <Platform/Fatal.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainWeightmapAllocation.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainStandardLayer.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainSizing.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/RenderData/TerrainWeightmapLayout.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TerrainTools/World/TerrainWorldMerge.h>
#include <TerrainTools/World/TerrainWorldMergeOptions.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "../../../Runtime/Terrain/Tests/TerrainWorldTestSupport.h"
#include "TerrainTestCollisionSource.h"

namespace rocks::test::terrain_world_merge_tests_file {

namespace {

constexpr int32 MergeQuads = TerrainSizing::DefaultComponentSizeQuads;
constexpr int32 MergeSide = MergeQuads + 1;
constexpr usize MergeVertices = static_cast<usize>(MergeSide) * MergeSide;
constexpr double MergeStep = 1.0 / 60.0;
constexpr uint64 MergeGuidHigh = 0x6d65726765746572ull;
constexpr uint64 MergeGuidLow = 0x0123456789abcdefull;
constexpr uint64 MergeLayerHigh = 0x6564697477726c64ull;
constexpr uint64 MergeBaseLow = 1;
constexpr uint64 MergeUpperLow = 2;
// 칠 layer id다. sand는 구멍 layer id보다 작고 dirt는 크다(테이블에 없는 칠 layer의 AssetId 순).
constexpr uint64 MergeRockHigh = 0x726f636b00000001ull;
constexpr uint64 MergeGrassHigh = 0x6772617373000002ull;
constexpr uint64 MergeSandHigh = 0x1000000000000003ull;
constexpr uint64 MergeDirtHigh = 0xf000000000000004ull;
constexpr uint64 MergePaintLow = 0x5555aaaa5555aaaaull;
constexpr float MergeUpperHeightAlpha = 0.5f;
constexpr float MergeUpperWeightAlpha = 0.75f;
constexpr uint8 MergeUpperRock = 30;
constexpr uint8 MergeNormalSentinel = 0;
constexpr int32 MergeHoleFirst = 10;
constexpr int32 MergeHoleLast = 12;
constexpr int32 MergeBaseSlopeX = 40;
constexpr int32 MergeBaseSlopeY = 25;
constexpr int32 MergeBumpModulo = 64;
constexpr int32 MergeBumpScale = 8;
constexpr uint8 MergeSentinelWeight = 77;
// 미룸 시험이 올리는 base 높이·모래·흙 weight다.
constexpr uint16 MergeDeferRaise = 2000;
constexpr uint8 MergeDeferSand = 40;
constexpr uint8 MergeDeferDirt = 9;
const Vec3d MergeRootScale(100.0, 150.0, 50.0);

constexpr Guid MergeTerrainGuid() noexcept {
    return Guid{MergeGuidHigh, MergeGuidLow};
}

constexpr Guid MergeBaseGuid() noexcept {
    return Guid{MergeLayerHigh, MergeBaseLow};
}

constexpr Guid MergeUpperGuid() noexcept {
    return Guid{MergeLayerHigh, MergeUpperLow};
}

constexpr AssetId MergePaint(uint64 high) noexcept {
    return AssetId{Guid{high, MergePaintLow}};
}

constexpr AssetId MergeRock = MergePaint(MergeRockHigh);
constexpr AssetId MergeGrass = MergePaint(MergeGrassHigh);
constexpr AssetId MergeSand = MergePaint(MergeSandHigh);
constexpr AssetId MergeDirt = MergePaint(MergeDirtHigh);

// 칠 layer 섞기 값 테이블이다(missing이면 그 칠 layer를 찾지 못한다).
class MergePaintTable final : public TerrainPaintLayerSource {
public:
    MergePaintTable() noexcept {
        blends[0].layerInfo = MergeRock;
        blends[0].blendMethod = TerrainLayerBlendMethod::FinalWeightBlending;
        blends[1].layerInfo = MergeGrass;
        blends[1].blendMethod = TerrainLayerBlendMethod::FinalWeightBlending;
        blends[2].layerInfo = MergeSand;
        blends[3].layerInfo = MergeDirt;
        blends[4].layerInfo = EngineTerrainHoleLayerId;
        blends[4].hole = true;
    }

    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        ++calls;
        if (layerInfo == missing) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 다른 칠 layer 값으로 답한다(소스 오류 — 처리가 InvalidArgument로 거부한다).
        if (layerInfo == wrong) {
            out = blends[1];
            return Result<void>::Success();
        }

        for (const TerrainPaintLayerBlend& blend : blends) {
            if (blend.layerInfo == layerInfo) {
                out = blend;
                return Result<void>::Success();
            }
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const TerrainPaintLayerBlend* Blend(const AssetId& layerInfo) const noexcept {
        for (const TerrainPaintLayerBlend& blend : blends) {
            if (blend.layerInfo == layerInfo) {
                return &blend;
            }
        }

        return nullptr;
    }

    TerrainPaintLayerBlend blends[5];
    AssetId missing{};
    AssetId wrong{};
    uint32 calls = 0;
};

// Tool 출처 편집을 센다(배치·bounds 필드 쓰기).
class MergeEditCounter final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        (void)batch;
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        if (batch.origin == EditOrigin::Tool) {
            ++toolEdits;
            toolObjects += static_cast<uint32>(batch.objects.Size());
        }
    }

    void OnEditCancelled(const EditBatch& batch) noexcept override {
        (void)batch;
    }

    uint32 toolEdits = 0;
    uint32 toolObjects = 0;
};

int32 MergeGlobal(int32 key, int32 local) noexcept {
    return key * MergeQuads + local;
}

uint16 MergeBaseHeight(int32 x, int32 y) noexcept {
    return static_cast<uint16>(TerrainHeightCodec::DefaultHeight + MergeBaseSlopeX * x +
                               MergeBaseSlopeY * y);
}

uint16 MergeUpperHeight(int32 x, int32 y) noexcept {
    return static_cast<uint16>(TerrainHeightCodec::DefaultHeight +
                               ((x * 13 + y * 7) % MergeBumpModulo) * MergeBumpScale);
}

uint8 MergeBaseGrass(int32 x, int32 y) noexcept {
    return static_cast<uint8>((x * 5 + y * 3) % 256);
}

uint8 MergeBaseDirt(int32 x, int32 y) noexcept {
    return static_cast<uint8>((x + y) % MergeBumpModulo);
}

// 칠 layer 평면 하나를 더해 값으로 채운다(할당 실패는 Fatal).
template <class Fill>
void MergeAddWeights(TerrainEditLayerData& layer, const AssetId& id, Fill&& fill) noexcept {
    auto added = layer.TryAddWeights(id, MergeVertices);
    if (!added) {
        platform::Fatal("Terrain merge test weights could not be added");
    }

    for (int32 y = 0; y < MergeSide; ++y) {
        for (int32 x = 0; x < MergeSide; ++x) {
            added.Value()->weights[static_cast<usize>(y * MergeSide + x)] = fill(x, y);
        }
    }
}

// key 칸 component의 편집 소스다. base layer: 기울기 높이, rock·grass·sand(0)·dirt weight. upper
// layer: 높이 무늬, rock(빼기), (0, 0) 칸만 구멍 몇 정점. 병합 결과 법선은 마커 값이다.
TerrainComponentEditData MergeEditData(IntVec2 key) noexcept {
    auto created = TerrainComponentEditData::TryCreate(MergeQuads);
    if (!created) {
        platform::Fatal("Terrain merge test edit data could not be created");
    }

    TerrainComponentEditData data = Move(created.Value());
    auto base = data.TryAddLayer(MergeBaseGuid());
    if (!base) {
        platform::Fatal("Terrain merge test base layer could not be added");
    }

    for (int32 y = 0; y < MergeSide; ++y) {
        for (int32 x = 0; x < MergeSide; ++x) {
            base.Value()->heights[static_cast<usize>(y * MergeSide + x)] =
                MergeBaseHeight(MergeGlobal(key.x, x), MergeGlobal(key.y, y));
        }
    }

    auto grass = [&](int32 x, int32 y) noexcept {
        return MergeBaseGrass(MergeGlobal(key.x, x), MergeGlobal(key.y, y));
    };
    MergeAddWeights(*base.Value(), MergeGrass, grass);
    MergeAddWeights(*base.Value(), MergeRock, [&](int32 x, int32 y) noexcept {
        return static_cast<uint8>(255 - grass(x, y));
    });
    MergeAddWeights(*base.Value(), MergeSand, [](int32, int32) noexcept { return uint8{0}; });
    MergeAddWeights(*base.Value(), MergeDirt, [&](int32 x, int32 y) noexcept {
        return MergeBaseDirt(MergeGlobal(key.x, x), MergeGlobal(key.y, y));
    });

    auto upper = data.TryAddLayer(MergeUpperGuid());
    if (!upper) {
        platform::Fatal("Terrain merge test upper layer could not be added");
    }

    for (int32 y = 0; y < MergeSide; ++y) {
        for (int32 x = 0; x < MergeSide; ++x) {
            upper.Value()->heights[static_cast<usize>(y * MergeSide + x)] =
                MergeUpperHeight(MergeGlobal(key.x, x), MergeGlobal(key.y, y));
        }
    }

    MergeAddWeights(*upper.Value(), MergeRock,
                    [](int32, int32) noexcept { return MergeUpperRock; });
    if (key == IntVec2{0, 0}) {
        MergeAddWeights(*upper.Value(), EngineTerrainHoleLayerId, [](int32 x, int32 y) noexcept {
            const bool inside = x >= MergeHoleFirst && x <= MergeHoleLast && y >= MergeHoleFirst &&
                                y <= MergeHoleLast;
            return inside ? uint8{255} : uint8{0};
        });
    }

    for (usize vertex = 0; vertex < MergeVertices; ++vertex) {
        data.merged.normalX[vertex] = MergeNormalSentinel;
        data.merged.normalY[vertex] = MergeNormalSentinel;
    }

    return data;
}

// 편집 소스의 높이 병합 기대값이다(base Additive alpha 1, upper Additive alpha 0.5).
Array<uint16> MergeExpectedHeights(const TerrainComponentEditData& data) noexcept {
    Array<uint16> heights(TerrainAllocator());
    if (!heights.TryResize(MergeVertices)) {
        platform::Fatal("Terrain merge test heights could not be allocated");
    }

    TerrainHeightMergeLayer layers[2];
    layers[0].heights = data.FindLayer(MergeBaseGuid())->heights.View();
    layers[1].heights = data.FindLayer(MergeUpperGuid())->heights.View();
    layers[1].alpha = MergeUpperHeightAlpha;
    CHECK(
        TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(layers, 2), heights.View()));
    return heights;
}

// 칠 layer 목록 order로 weight 병합 기대값을 output에 쓴다(칠 layer마다 MergeVertices개).
void MergeExpectedWeights(const TerrainComponentEditData& data, const MergePaintTable& table,
                          Span<const AssetId> order, Array<uint8>& output) noexcept {
    const usize count = order.Size();
    Array<TerrainPaintLayerBlend> blends(TerrainAllocator());
    Array<TerrainWeightMergePlane> planes(TerrainAllocator());
    if (!output.TryResize(count * MergeVertices) || !planes.TryResize(count * 2)) {
        platform::Fatal("Terrain merge test weight planes could not be allocated");
    }

    const Guid guids[2] = {MergeBaseGuid(), MergeUpperGuid()};
    TerrainWeightMergeLayer layers[2];
    for (usize paint = 0; paint < count; ++paint) {
        if (!blends.TryPushBack(*table.Blend(order[paint]))) {
            platform::Fatal("Terrain merge test blends could not be allocated");
        }
    }

    for (usize layer = 0; layer < 2; ++layer) {
        const TerrainEditLayerData* layerData = data.FindLayer(guids[layer]);
        for (usize paint = 0; paint < count; ++paint) {
            TerrainWeightMergePlane& plane = planes[layer * count + paint];
            if (const TerrainEditLayerWeights* weights = layerData->FindWeights(order[paint])) {
                plane.weights = weights->weights.View();
            }

            if (layer == 1 && order[paint] == MergeRock) {
                plane.blendMode = TerrainWeightBlendMode::Subtractive;
            }
        }

        layers[layer].planes =
            Span<const TerrainWeightMergePlane>(planes.Data() + layer * count, count);
    }

    layers[1].alpha = MergeUpperWeightAlpha;
    CHECK(TerrainMerge::MergeWeights(blends.View(), Span<const TerrainWeightMergeLayer>(layers, 2),
                                     MergeVertices, output.View()));
}

// component의 병합 weight 기대값이다: 칠 layer 목록(테이블 순서 rock·grass, 그 뒤 AssetId 순
// sand·hole·dirt — hole이면 구멍 포함)으로 직접 병합해 모두 0인 칠 layer를 뺀 id와 평면.
void MergeExpectedKept(const TerrainComponentEditData& data, const MergePaintTable& table,
                       bool hole, Array<AssetId>& ids, Array<uint8>& kept) noexcept {
    const AssetId withHole[] = {MergeRock, MergeGrass, MergeSand, EngineTerrainHoleLayerId,
                                MergeDirt};
    const AssetId withoutHole[] = {MergeRock, MergeGrass, MergeSand, MergeDirt};
    const Span<const AssetId> order =
        hole ? Span<const AssetId>(withHole) : Span<const AssetId>(withoutHole);
    Array<uint8> output(TerrainAllocator());
    MergeExpectedWeights(data, table, order, output);
    for (usize paint = 0; paint < order.Size(); ++paint) {
        const Span<const uint8> plane(output.Data() + paint * MergeVertices, MergeVertices);
        bool used = false;
        for (const uint8 weight : plane) {
            used = used || weight != 0;
        }

        if (used && (!ids.TryPushBack(order[paint]) || !kept.TryAppend(plane))) {
            platform::Fatal("Terrain merge test expected weights could not be kept");
        }
    }
}

// actor(지연 spawn 중인 proxy, sectionBase proxyBase)에 keys 칸 component(편집 소스)를 더한다.
Result<void> MergeAddComponents(World& world, ObjectHandle actor, Span<const IntVec2> keys,
                                IntVec2 proxyBase, Array<ObjectHandle>& components) noexcept {
    for (const IntVec2 key : keys) {
        auto added = world.AddComponent<TerrainComponent>(actor);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        const IntVec2 base{key.x * MergeQuads, key.y * MergeQuads};
        auto set = world.With<TerrainComponent>(
            added.Value(), [&](TerrainComponent& value) noexcept -> Result<void> {
                value.sectionBase = base;
                if (auto data = value.SetEditData(MergeEditData(key)); !data) {
                    return data;
                }

                return value.SetRelativeTransform(Transform(
                    Quatd::Identity(), TerrainComponent::ExpectedRelativeLocation(base, proxyBase),
                    Vec3d::One()));
            });
        if (!set) {
            return set;
        }

        if (auto pushed = components.TryPushBack(added.Value()); !pushed) {
            return pushed;
        }

        // 같은 칸의 충돌 짝이다(만들기와 같다 — 4.6절 5).
        auto collision = world.AddComponent<TerrainCollisionComponent>(actor);
        if (!collision) {
            return Result<void>::Failure(collision.Error());
        }

        auto placed = world.With<TerrainCollisionComponent>(
            collision.Value(), [&](TerrainCollisionComponent& value) noexcept {
                value.sectionBase = base;
                return value.SetRelativeTransform(Transform(
                    Quatd::Identity(), TerrainComponent::ExpectedRelativeLocation(base, proxyBase),
                    Vec3d::One()));
            });
        if (!placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

// 같은 지형의 region(sectionBase base)을 keys 칸 component와 함께 spawn한다(주인 뒤에 둔다).
Result<ObjectHandle> MergeSpawnRegion(World& world, IntVec2 base, Span<const IntVec2> keys,
                                      Array<ObjectHandle>& components) noexcept {
    auto spawned = world.SpawnActorDeferred<TerrainRegion>();
    if (!spawned) {
        return spawned;
    }

    if (auto set = world.With<TerrainProxy>(spawned.Value(),
                                            [&](TerrainProxy& proxy) noexcept {
                                                proxy.terrainGuid = MergeTerrainGuid();
                                                proxy.sectionBase = base;
                                                proxy.componentSizeQuads = MergeQuads;
                                                proxy.subsectionSizeQuads = MergeQuads;
                                                proxy.numSubsections = 1;
                                            });
        !set) {
        return Result<ObjectHandle>::Failure(set.Error());
    }

    if (auto added = MergeAddComponents(world, spawned.Value(), keys, base, components); !added) {
        return Result<ObjectHandle>::Failure(added.Error());
    }

    if (auto finished = world.FinishSpawning(spawned.Value()); !finished) {
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    return spawned;
}

// 지형 주인(targetLayers Rock·Grass 순)을 keys 칸 component와 함께 spawn하고 edit layer 둘(base,
// upper — upper는 rock을 뺀다)을 더한다. components에 칸 순서로 담는다.
Result<ObjectHandle> MergeSpawn(TerrainTestWorld& fixture, Span<const IntVec2> keys,
                                Array<ObjectHandle>& components) noexcept {
    using SpawnResult = Result<ObjectHandle>;
    World& world = *fixture.world;
    Allocator& objects = world.Objects().ObjectAllocator();
    auto spawned = world.SpawnActorDeferred<Terrain>();
    if (!spawned) {
        return SpawnResult::Failure(spawned.Error());
    }

    const ObjectHandle owner = spawned.Value();
    auto rootHandle = world.With<TerrainProxy>(owner, [&](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = MergeTerrainGuid();
        proxy.componentSizeQuads = MergeQuads;
        proxy.subsectionSizeQuads = MergeQuads;
        proxy.numSubsections = 1;
        const AssetId infos[2] = {MergeRock, MergeGrass};
        const char* names[2] = {"Rock", "Grass"};
        for (usize index = 0; index < 2; ++index) {
            TerrainTargetLayerSettings settings(objects);
            if (!settings.layerInfo.TryAssign(infos[index], StringView()) ||
                !proxy.targetLayers.Insert(fixture.Intern(names[index]), Move(settings))) {
                platform::Fatal("Terrain merge test target layers could not be added");
            }
        }

        return proxy.SceneRootHandle();
    });
    if (!rootHandle) {
        return SpawnResult::Failure(rootHandle.Error());
    }

    if (auto placed = world.With<SceneComponent>(rootHandle.Value(),
                                                 [&](SceneComponent& scene) noexcept {
                                                     return scene.SetRelativeTransform(
                                                         Transform(Quatd::Identity(), Vec3d::Zero(),
                                                                   MergeRootScale));
                                                 });
        !placed) {
        return SpawnResult::Failure(placed.Error());
    }

    if (auto added = MergeAddComponents(world, owner, keys, IntVec2{0, 0}, components); !added) {
        return SpawnResult::Failure(added.Error());
    }

    if (auto finished = world.FinishSpawning(owner); !finished) {
        return SpawnResult::Failure(finished.Error());
    }

    const char* layerNames[2] = {"BaseLayer", "UpperLayer"};
    const Guid layerGuids[2] = {MergeBaseGuid(), MergeUpperGuid()};
    for (usize index = 0; index < 2; ++index) {
        auto made = world.Objects().NewObject<TerrainStandardLayer>(
            world.Access(), ObjectTypeIdOf<TerrainStandardLayer>(), owner, layerNames[index]);
        if (!made) {
            return SpawnResult::Failure(made.Error());
        }

        const ObjectHandle layer = made.Value().Handle();
        auto set = world.With<TerrainStandardLayer>(
            layer, [&](TerrainStandardLayer& value) noexcept -> Result<void> {
                value.guid = layerGuids[index];
                if (index == 0) {
                    return Result<void>::Success();
                }

                value.heightAlpha = MergeUpperHeightAlpha;
                value.weightAlpha = MergeUpperWeightAlpha;
                SoftObjectRef<TerrainLayerInfo> rock(objects);
                if (auto assigned = rock.TryAssign(MergeRock, StringView()); !assigned) {
                    return assigned;
                }

                return value.subtractiveLayers.TryPushBack(Move(rock));
            });
        if (!set) {
            return SpawnResult::Failure(set.Error());
        }

        if (auto linked = world.With<Terrain>(owner,
                                              [&](Terrain& terrain) noexcept {
                                                  return world.Objects().AddReference(
                                                      world.Access(), owner, terrain.editLayers,
                                                      layer);
                                              });
            !linked) {
            return SpawnResult::Failure(linked.Error());
        }
    }

    return SpawnResult::Success(owner);
}

// component 값을 읽는다(읽기 실패는 시험 실패).
template <class Read>
void MergeReadComponent(World& world, ObjectHandle component, Read&& read) noexcept {
    CHECK(world.With<TerrainComponent>(component,
                                       [&](TerrainComponent& value) noexcept { read(value); }));
}

// component 편집 소스를 고친다.
template <class Change>
void MergeChangeData(World& world, ObjectHandle component, Change&& change) noexcept {
    MergeReadComponent(world, component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        change(*value.EditData());
    });
}

// 세 칸 component의 병합 높이·법선 byte를 차례로 이어 snapshot에 담는다.
void MergeSnapshot(World& world, Span<const ObjectHandle> components,
                   Array<uint8>& snapshot) noexcept {
    snapshot.Clear();
    for (const ObjectHandle component : components) {
        MergeReadComponent(world, component, [&](TerrainComponent& value) noexcept {
            const TerrainMergedData& merged = value.EditData()->merged;
            for (const uint16 height : merged.heights) {
                CHECK(snapshot.TryPushBack(static_cast<uint8>(height & 0xff)));
                CHECK(snapshot.TryPushBack(static_cast<uint8>(height >> 8)));
            }

            CHECK(snapshot.TryAppend(merged.normalX.View()));
            CHECK(snapshot.TryAppend(merged.normalY.View()));
        });
    }
}

const IntVec2 MergeThreeKeys[] = {IntVec2{0, 0}, IntVec2{1, 0}, IntVec2{2, 0}};

// 칸 충돌 짝의 높이다(짝이나 데이터가 없으면 빈 배열).
Array<uint16> MergeCollisionHeights(World& world, TerrainWorldSubsystem& subsystem,
                                    IntVec2 key) noexcept {
    Array<uint16> heights(TerrainAllocator());
    const TerrainInfo* info = subsystem.FindInfo(MergeTerrainGuid());
    CHECK(info != nullptr);
    const ObjectHandle pair = info != nullptr ? info->FindCollisionComponent(key) : ObjectHandle{};
    CHECK(!pair.IsNull());
    if (pair.IsNull()) {
        return heights;
    }

    CHECK(
        world.With<TerrainCollisionComponent>(pair, [&](TerrainCollisionComponent& value) noexcept {
            if (value.CollisionData() != nullptr) {
                CHECK(heights.TryAppend(value.CollisionData()->heights.View()));
            }
        }));
    return heights;
}

bool MergeSameHeights(Span<const uint16> left, Span<const uint16> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 세 칸 장면을 만들고 (2, 0) 칸 병합 높이를 미리 기대값으로 둔 뒤(예약하지 않는 이웃) (1, 0)·
// (0, 0)의 Heightmap 예약을 따로 처리한다.
void MergeRunSplit(Array<uint8>& snapshot) noexcept {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(MergeThreeKeys), components));
    MergeChangeData(world, components[2], [](TerrainComponentEditData& data) noexcept {
        data.merged.heights = MergeExpectedHeights(data);
    });

    MergePaintTable table;
    const Guid guid = MergeTerrainGuid();
    REQUIRE(subsystem->RequestMerge(guid, components[1], TerrainMergeKind::Heightmap));
    auto first =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(first);
    CHECK(first.Value().heightComponents == 1u);
    REQUIRE(subsystem->RequestMerge(guid, components[0], TerrainMergeKind::Heightmap));
    auto second =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(second);
    CHECK(second.Value().heightComponents == 1u);

    CHECK(!subsystem->HasMergeRequests(guid));
    CHECK(table.calls == 0u);
    MergeSnapshot(world, components.View(), snapshot);
    CHECK(logs.ToolErrors() == 0 && logs.ToolWarnings() == 0);
    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
}

} // namespace

// 묶음은 주인 editLayers 순서의 layer 상태(guid·alpha·weight alpha·빼기 목록)와 칸 키 행 우선
// component(편집 소스 포인터 그대로)를 담고, frame은 root scale을 갖는다. World API 밖에서 파괴된
// component는 열 때 Warning과 함께 정리된다.
TEST(TerrainTools_WorldEditOpensTheTerrainIndex) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const IntVec2 keys[] = {IntVec2{1, 1}, IntVec2{0, 1}, IntVec2{1, 0}};
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(keys), components));
    REQUIRE(world.Objects().RequestDestroy(world.Access(), components[0]));
    REQUIRE(world.Tick(MergeStep));

    TerrainDiscardChangeSink sink;
    auto opened = TerrainWorldEdit::Open(world, MergeTerrainGuid(), sink);
    REQUIRE(opened);
    TerrainWorldEdit& edit = opened.Value();
    CHECK(logs.Warnings() == 1u);
    REQUIRE(edit.ComponentCount() == 2u);
    // 행 우선(y 다음 x)이다: (1, 0), (0, 1).
    CHECK(edit.ComponentAt(0) == components[2] && edit.ComponentKey(0) == IntVec2(1, 0));
    CHECK(edit.ComponentAt(1) == components[1] && edit.ComponentKey(1) == IntVec2(0, 1));
    for (usize index = 0; index < edit.ComponentCount(); ++index) {
        MergeReadComponent(world, edit.ComponentAt(index), [&](TerrainComponent& value) noexcept {
            CHECK(value.EditData() == &edit.EditData(index));
        });
    }

    REQUIRE(edit.LayerCount() == 2u);
    CHECK(edit.LayerAt(0).state.layerGuid == MergeBaseGuid());
    CHECK(edit.LayerAt(0).state.heightAlpha == 1.0f && edit.LayerAt(0).weightAlpha == 1.0f);
    CHECK(edit.LayerAt(0).subtractiveLayers.IsEmpty());
    CHECK(edit.LayerAt(1).state.layerGuid == MergeUpperGuid());
    CHECK(edit.LayerAt(1).state.heightAlpha == MergeUpperHeightAlpha);
    CHECK(edit.LayerAt(1).weightAlpha == MergeUpperWeightAlpha);
    REQUIRE(edit.LayerAt(1).subtractiveLayers.Size() == 1u);
    CHECK(edit.LayerAt(1).IsSubtractive(MergeRock) && !edit.LayerAt(1).IsSubtractive(MergeGrass));

    auto frame = edit.Frame();
    REQUIRE(frame);
    CHECK(frame.Value().scale == MergeRootScale);

    // 묶음 자리는 칸 키 × CSQ다: (1, 0) 칸 첫 정점의 base 높이를 그 자리로 읽는다.
    uint16 height = 0;
    const TerrainVertexRect corner{IntVec2{MergeQuads + 1, 1}, IntVec2{MergeQuads + 1, 1}};
    REQUIRE(edit.Data().ReadHeights(MergeBaseGuid(), corner, Span<uint16>(&height, 1)));
    CHECK(height == MergeBaseHeight(MergeQuads + 1, 1));
    CHECK(logs.ToolErrors() == 0 && logs.ToolWarnings() == 0 && logs.Errors() == 0);
}

// 열기 실패: 없는 지형·region만(주인 없음 — Warning)은 NotFound, 편집 소스 없는 component·null edit
// layer·null 빼기 항목은 InvalidArgument와 Error 로그다.
TEST(TerrainTools_WorldEditOpenFailures) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainDiscardChangeSink sink;
    auto missing = TerrainWorldEdit::Open(world, MergeTerrainGuid(), sink);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(logs.ToolWarnings() == 0 && logs.ToolErrors() == 0);

    // region만 있으면 주인이 없다.
    auto region = world.SpawnActorDeferred<TerrainRegion>();
    REQUIRE(region);
    REQUIRE(world.With<TerrainProxy>(region.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = MergeTerrainGuid();
        proxy.componentSizeQuads = MergeQuads;
        proxy.subsectionSizeQuads = MergeQuads;
        proxy.numSubsections = 1;
    }));
    REQUIRE(world.FinishSpawning(region.Value()));
    auto ownerless = TerrainWorldEdit::Open(world, MergeTerrainGuid(), sink);
    REQUIRE(!ownerless);
    CHECK(ownerless.Error() == ErrorCode::NotFound);
    CHECK(logs.ToolWarnings() == 1u && logs.ToolErrors() == 0);
    REQUIRE(world.DestroyActor(region.Value()));

    Array<ObjectHandle> components(TerrainAllocator());
    const IntVec2 keys[] = {IntVec2{0, 0}};
    auto owner = MergeSpawn(fixture, Span<const IntVec2>(keys), components);
    REQUIRE(owner);

    // null edit layer 항목.
    REQUIRE(world.With<Terrain>(owner.Value(), [&](Terrain& terrain) noexcept {
        return world.Objects().InsertReferenceAt(world.Access(), owner.Value(), terrain.editLayers,
                                                 0, ObjectHandle{});
    }));
    auto nullLayer = TerrainWorldEdit::Open(world, MergeTerrainGuid(), sink);
    REQUIRE(!nullLayer);
    CHECK(nullLayer.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.ToolErrors() == 1u);
    REQUIRE(world.With<Terrain>(owner.Value(), [&](Terrain& terrain) noexcept {
        return world.Objects().RemoveReferenceAt(world.Access(), owner.Value(), terrain.editLayers,
                                                 0);
    }));

    // null 빼기 항목.
    ObjectHandle upper{};
    REQUIRE(world.With<Terrain>(owner.Value(),
                                [&](Terrain& terrain) noexcept { upper = terrain.editLayers[1]; }));
    REQUIRE(world.With<TerrainStandardLayer>(upper, [&](TerrainStandardLayer& layer) noexcept {
        return layer.subtractiveLayers.TryPushBack(
            SoftObjectRef<TerrainLayerInfo>(world.Objects().ObjectAllocator()));
    }));
    auto nullSubtractive = TerrainWorldEdit::Open(world, MergeTerrainGuid(), sink);
    REQUIRE(!nullSubtractive);
    CHECK(nullSubtractive.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.ToolErrors() == 2u);
    REQUIRE(world.With<TerrainStandardLayer>(upper, [&](TerrainStandardLayer& layer) noexcept {
        return layer.subtractiveLayers.TryPopBack();
    }));
    REQUIRE(TerrainWorldEdit::Open(world, MergeTerrainGuid(), sink));

    // 편집 소스 없는 component.
    REQUIRE(world.With<TerrainComponent>(
        components[0], [](TerrainComponent& value) noexcept { value.ResetEditData(); }));
    auto noData = TerrainWorldEdit::Open(world, MergeTerrainGuid(), sink);
    REQUIRE(!noData);
    CHECK(noData.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.ToolErrors() == 3u && logs.ToolWarnings() == 1u);
}

// 처리 결과는 같은 입력을 TerrainMerge로 직접 병합한 값이다: 높이, 두 component 경계와 예약하지
// 않은 이웃 (2, 0)의 첫 두 열 법선(나머지는 그대로), bounds·LOD 오차, 질의 묶음의 새 높이. 두
// 예약을 한 번에 처리한 결과와 (1, 0)·(0, 0)을 따로 처리한 결과가 같다(처리 순서 무관).
TEST(TerrainTools_WorldMergeMatchesTheDirectMerge) {
    Array<uint8> splitSnapshot(TerrainAllocator());
    MergeRunSplit(splitSnapshot);

    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(MergeThreeKeys), components));
    MergeChangeData(world, components[2], [](TerrainComponentEditData& data) noexcept {
        data.merged.heights = MergeExpectedHeights(data);
    });
    MergePaintTable table;
    const Guid guid = MergeTerrainGuid();
    REQUIRE(subsystem->RequestMerge(guid, components[1], TerrainMergeKind::Heightmap));
    REQUIRE(subsystem->RequestMerge(guid, components[0], TerrainMergeKind::Heightmap));
    auto processed =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(processed);
    CHECK(processed.Value().heightComponents == 2u);
    // (0, 0)·(1, 0)과 사각형이 닿는 이웃 (2, 0)이다.
    CHECK(processed.Value().normalComponents == 3u);
    CHECK(processed.Value().weightComponents == 0u);
    CHECK(processed.Value().allocationComponents == 0u);

    // 높이: 칸마다 직접 병합과 같다.
    constexpr int32 width = 3 * MergeQuads + 1;
    Array<uint16> grid(TerrainAllocator());
    REQUIRE(grid.TryResize(static_cast<usize>(width) * MergeSide));
    for (usize index = 0; index < components.Size(); ++index) {
        MergeReadComponent(world, components[index], [&](TerrainComponent& value) noexcept {
            const TerrainComponentEditData& data = *value.EditData();
            const Array<uint16> expected = MergeExpectedHeights(data);
            bool same = true;
            for (usize vertex = 0; vertex < MergeVertices; ++vertex) {
                same = same && data.merged.heights[vertex] == expected[vertex];
            }

            CHECK(same);
            for (int32 y = 0; y < MergeSide; ++y) {
                for (int32 x = 0; x < MergeSide; ++x) {
                    grid[static_cast<usize>(y * width +
                                            MergeGlobal(static_cast<int32>(index), x))] =
                        data.merged.heights[static_cast<usize>(y * MergeSide + x)];
                }
            }
        });
    }

    // 법선: 지형 전체 격자로 직접 구한 값과 같다. (2, 0)은 첫 두 열만 바뀐다.
    TerrainNormalGrid normalGrid;
    normalGrid.width = width;
    normalGrid.height = MergeSide;
    normalGrid.heights = grid.View();
    normalGrid.scale = MergeRootScale;
    Array<uint8> normalX(TerrainAllocator());
    Array<uint8> normalY(TerrainAllocator());
    REQUIRE(normalX.TryResize(grid.Size()) && normalY.TryResize(grid.Size()));
    REQUIRE(TerrainMerge::ComputeNormals(normalGrid, 0, 0, width, MergeSide, normalX.View(),
                                         normalY.View()));
    for (usize index = 0; index < components.Size(); ++index) {
        MergeReadComponent(world, components[index], [&](TerrainComponent& value) noexcept {
            const TerrainMergedData& merged = value.EditData()->merged;
            bool same = true;
            for (int32 y = 0; y < MergeSide; ++y) {
                for (int32 x = 0; x < MergeSide; ++x) {
                    const usize local = static_cast<usize>(y * MergeSide + x);
                    const usize global =
                        static_cast<usize>(y * width + MergeGlobal(static_cast<int32>(index), x));
                    const bool updated = index < 2 || x <= 1;
                    const uint8 expectedX = updated ? normalX[global] : MergeNormalSentinel;
                    const uint8 expectedY = updated ? normalY[global] : MergeNormalSentinel;
                    same = same && merged.normalX[local] == expectedX &&
                           merged.normalY[local] == expectedY;
                }
            }

            CHECK(same);
        });
    }

    // bounds·LOD 오차: 병합 결과로 직접 구한 값과 같다(예약한 두 칸만 쓴다).
    auto texels = TerrainComponentTexels::Create(MergeQuads, 1);
    REQUIRE(texels);
    Array<uint8> chain(TerrainAllocator());
    Array<double> deltas(TerrainAllocator());
    REQUIRE(chain.TryResize(texels.Value().MipChainByteSize()));
    REQUIRE(deltas.TryResize(texels.Value().MipToMipMaxDeltaCount()));
    for (usize index = 0; index < components.Size(); ++index) {
        MergeReadComponent(world, components[index], [&](TerrainComponent& value) noexcept {
            const TerrainMergedData& merged = value.EditData()->merged;
            REQUIRE(TerrainRenderData::BuildHeightmapMips(texels.Value(), merged.heights.View(),
                                                          merged.normalX.View(),
                                                          merged.normalY.View(), chain.View()));
            auto box =
                TerrainRenderData::ComputeHeightBounds(texels.Value(), chain.View(), deltas.View());
            REQUIRE(box);
            if (index == 2) {
                CHECK(value.mipToMipMaxDeltas.IsEmpty());
                return;
            }

            CHECK(value.cachedLocalBox.min == box.Value().min);
            CHECK(value.cachedLocalBox.max == box.Value().max);
            REQUIRE(value.mipToMipMaxDeltas.Size() == deltas.Size());
            bool same = true;
            for (usize delta = 0; delta < deltas.Size(); ++delta) {
                same = same && value.mipToMipMaxDeltas[delta] == deltas[delta];
            }

            CHECK(same);
        });
    }

    // 질의 묶음은 새 높이로 답한다.
    const IntVec2 probe{MergeQuads + 5, 9};
    auto sampled = subsystem->SampleHeight(guid, probe);
    REQUIRE(sampled.HasValue());
    CHECK(*sampled ==
          TerrainHeightCodec::ToLocalHeight(grid[static_cast<usize>(probe.y * width + probe.x)]));

    // 따로 처리한 결과(다른 World)와 같다.
    Array<uint8> snapshot(TerrainAllocator());
    MergeSnapshot(world, components.View(), snapshot);
    REQUIRE(splitSnapshot.Size() == snapshot.Size());
    bool same = true;
    for (usize index = 0; index < snapshot.Size(); ++index) {
        same = same && splitSnapshot[index] == snapshot[index];
    }

    CHECK(same);
    CHECK(logs.ToolErrors() == 0 && logs.ToolWarnings() == 0);
}

// 예약이 없으면 아무것도 하지 않고(주인 없는 지형도 열지 않아 성공), full과 component 예약은
// 합친다. Heightmap만이면 weight·배치는 그대로다.
TEST(TerrainTools_WorldMergeRequests) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    MergePaintTable table;
    const Guid guid = MergeTerrainGuid();
    auto unknown =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);

    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(MergeThreeKeys), components));
    auto idle =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(idle);
    CHECK(idle.Value().heightComponents == 0u && idle.Value().normalComponents == 0u &&
          idle.Value().weightComponents == 0u && idle.Value().allocationComponents == 0u);
    MergeReadComponent(world, components[0], [](TerrainComponent& value) noexcept {
        CHECK(value.EditData()->merged.heights[0] == TerrainHeightCodec::DefaultHeight);
        CHECK(value.EditData()->merged.normalX[0] == MergeNormalSentinel);
    });

    // Heightmap만: 마커 weight와 배치가 그대로다.
    for (const ObjectHandle component : components) {
        MergeChangeData(world, component, [](TerrainComponentEditData& data) noexcept {
            TerrainMergedWeights sentinel;
            sentinel.layerInfo = MergeSand;
            CHECK(sentinel.weights.TryResize(MergeVertices));
            sentinel.weights[0] = MergeSentinelWeight;
            CHECK(data.merged.weights.TryPushBack(Move(sentinel)));
        });
    }

    REQUIRE(subsystem->RequestMerge(guid, components[1], TerrainMergeKind::Heightmap));
    auto heights =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(heights);
    CHECK(heights.Value().heightComponents == 1u && heights.Value().weightComponents == 0u);
    CHECK(table.calls == 0u);
    for (const ObjectHandle component : components) {
        MergeReadComponent(world, component, [](TerrainComponent& value) noexcept {
            const TerrainMergedData& merged = value.EditData()->merged;
            REQUIRE(merged.weights.Size() == 1u);
            CHECK(merged.weights[0].layerInfo == MergeSand);
            CHECK(merged.weights[0].weights[0] == MergeSentinelWeight);
            CHECK(value.weightmapLayerAllocations.IsEmpty());
        });
    }

    // component Heightmap + full Weightmap: (0, 0)은 둘 다, 나머지는 weight만이다.
    REQUIRE(subsystem->RequestMerge(guid, components[0], TerrainMergeKind::Heightmap));
    REQUIRE(subsystem->RequestFullMerge(guid, TerrainMergeKind::Weightmap));
    auto combined =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(combined);
    CHECK(combined.Value().heightComponents == 1u);
    CHECK(combined.Value().weightComponents == 3u);
    CHECK(combined.Value().allocationComponents == 3u);
    CHECK(!subsystem->HasMergeRequests(guid));

    // 예약하지 못해 편집 소스에 남은 병합은 그 지형의 다음 처리가 함께 한다.
    MergeChangeData(world, components[1], [](TerrainComponentEditData& data) noexcept {
        data.merged.pending = TerrainMergeKind::Heightmap;
    });
    REQUIRE(subsystem->ClearModifiedProxies(guid));
    REQUIRE(subsystem->RequestMerge(guid, components[0], TerrainMergeKind::Heightmap));
    auto retried =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(retried);
    CHECK(retried.Value().heightComponents == 2u);
    CHECK(!subsystem->HasMergeRequests(guid));
    // 병합한 결과가 저장되게 재저장 목록에 든다.
    CHECK(subsystem->FindInfo(guid)->ModifiedProxyCount() == 1u);
    MergeReadComponent(world, components[1], [](TerrainComponent& value) noexcept {
        CHECK(value.EditData()->merged.pending == TerrainMergeKind::None);
    });

    // World API 밖에서 파괴된 component의 예약은 버린다(정리 Warning 하나, 되돌리지 않는다).
    REQUIRE(subsystem->RequestMerge(guid, components[2], TerrainMergeKind::Heightmap));
    REQUIRE(world.Objects().RequestDestroy(world.Access(), components[2]));
    REQUIRE(world.Tick(MergeStep));
    auto pruned =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(pruned);
    CHECK(pruned.Value().heightComponents == 0u && pruned.Value().normalComponents == 0u);
    CHECK(!subsystem->HasMergeRequests(guid));
    CHECK(logs.Warnings() == 1u);
    CHECK(logs.ToolErrors() == 0 && logs.ToolWarnings() == 0);
}

// weight: 칠 layer 목록(테이블 순서 rock·grass, 그 뒤 AssetId 순 sand·hole·dirt)으로 직접 병합한
// 값에서 모두 0인 칠 layer(sand, (1, 0)·(2, 0)의 구멍)를 뺀 것이다. 배치 필드는 직접 배치와 같고,
// 집합이 그대로인 두 번째 처리는 쓰지 않는다. 관찰자는 Tool 편집으로 받는다(bounds도 같은 값이면
// 쓰지 않는다).
TEST(TerrainTools_WorldMergeWeights) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(MergeThreeKeys), components));
    MergeEditCounter counter;
    EditObservers observers(fixture.allocator);
    REQUIRE(observers.Add(counter));
    world.Objects().SetEditObservers(&observers);

    MergePaintTable table;
    const Guid guid = MergeTerrainGuid();
    REQUIRE(subsystem->RequestFullMerge(guid, TerrainMergeKind::Weightmap));
    auto processed =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(processed);
    CHECK(processed.Value().weightComponents == 3u);
    CHECK(processed.Value().allocationComponents == 3u);
    CHECK(processed.Value().heightComponents == 0u);
    CHECK(counter.toolEdits == 1u && counter.toolObjects == 3u);

    const AssetId withHole[] = {MergeRock, MergeGrass, MergeSand, EngineTerrainHoleLayerId,
                                MergeDirt};
    const AssetId withoutHole[] = {MergeRock, MergeGrass, MergeSand, MergeDirt};
    Array<Array<uint8>> expectedPlanes(TerrainAllocator());
    Array<Array<AssetId>> expectedIds(TerrainAllocator());
    for (usize index = 0; index < components.Size(); ++index) {
        MergeReadComponent(world, components[index], [&](TerrainComponent& value) noexcept {
            const TerrainComponentEditData& data = *value.EditData();
            const Span<const AssetId> order =
                index == 0 ? Span<const AssetId>(withHole) : Span<const AssetId>(withoutHole);
            Array<uint8> output(TerrainAllocator());
            MergeExpectedWeights(data, table, order, output);
            Array<uint8> kept(TerrainAllocator());
            Array<AssetId> ids(TerrainAllocator());
            for (usize paint = 0; paint < order.Size(); ++paint) {
                const Span<const uint8> plane(output.Data() + paint * MergeVertices, MergeVertices);
                bool used = false;
                for (const uint8 weight : plane) {
                    used = used || weight != 0;
                }

                if (used) {
                    CHECK(ids.TryPushBack(order[paint]));
                    CHECK(kept.TryAppend(plane));
                }
            }

            // sand는 늘 빠지고 구멍은 (0, 0)에만 남는다.
            CHECK(!ids.Contains(MergeSand));
            CHECK(ids.Contains(EngineTerrainHoleLayerId) == (index == 0));
            REQUIRE(data.merged.weights.Size() == ids.Size());
            bool same = true;
            for (usize paint = 0; paint < ids.Size(); ++paint) {
                same = same && data.merged.weights[paint].layerInfo == ids[paint];
                for (usize vertex = 0; vertex < MergeVertices; ++vertex) {
                    same = same && data.merged.weights[paint].weights[vertex] ==
                                       kept[paint * MergeVertices + vertex];
                }
            }

            CHECK(same);
            CHECK(expectedIds.TryPushBack(Move(ids)));
            CHECK(expectedPlanes.TryPushBack(Move(kept)));
        });
    }

    // 배치 필드는 같은 평면으로 직접 만든 배치와 같다.
    auto texels = TerrainComponentTexels::Create(MergeQuads, 1);
    REQUIRE(texels);
    Array<Span<const uint8>> planes(TerrainAllocator());
    Array<TerrainWeightmapComponentLayers> inputs(TerrainAllocator());
    REQUIRE(planes.TryReserve(16));
    for (usize index = 0; index < components.Size(); ++index) {
        const usize first = planes.Size();
        for (usize paint = 0; paint < expectedIds[index].Size(); ++paint) {
            REQUIRE(planes.TryPushBack(Span<const uint8>(
                expectedPlanes[index].Data() + paint * MergeVertices, MergeVertices)));
        }

        TerrainWeightmapComponentLayers input;
        input.coordinate = MergeThreeKeys[index];
        input.layers =
            Span<const Span<const uint8>>(planes.Data() + first, expectedIds[index].Size());
        REQUIRE(inputs.TryPushBack(input));
    }

    auto layout = TerrainWeightmapLayout::Create(texels.Value(), inputs.View());
    REQUIRE(layout);
    for (usize index = 0; index < components.Size(); ++index) {
        MergeReadComponent(world, components[index], [&](TerrainComponent& value) noexcept {
            const TerrainWeightmapComponentLayout& placed = layout.Value().Components()[index];
            REQUIRE(value.weightmapLayerAllocations.Size() == placed.layers.Size());
            for (usize slot = 0; slot < placed.layers.Size(); ++slot) {
                const TerrainWeightmapAllocation& allocation =
                    value.weightmapLayerAllocations[slot];
                const TerrainWeightmapLayerChannel& channel = placed.layers[slot];
                CHECK(allocation.layerInfo.asset ==
                      expectedIds[index][static_cast<usize>(channel.layerIndex)]);
                CHECK(allocation.textureIndex == channel.textureIndex);
                CHECK(allocation.channel == channel.channel);
            }
        });
    }

    // 집합이 그대로면 배치를 다시 쓰지 않는다.
    REQUIRE(subsystem->RequestFullMerge(guid, TerrainMergeKind::Weightmap));
    auto again =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(again);
    CHECK(again.Value().weightComponents == 3u && again.Value().allocationComponents == 0u);
    CHECK(counter.toolEdits == 1u);

    // bounds는 처음에 한 번 쓰고, 같은 값이면 다시 쓰지 않는다.
    REQUIRE(subsystem->RequestFullMerge(guid, TerrainMergeKind::Heightmap));
    REQUIRE(TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access()));
    CHECK(counter.toolEdits == 2u && counter.toolObjects == 6u);
    REQUIRE(subsystem->RequestFullMerge(guid, TerrainMergeKind::Heightmap));
    REQUIRE(TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access()));
    CHECK(counter.toolEdits == 2u);

    // 질의 묶음은 새 weight로 답한다(dirt는 섞기 방식 None이라 base 값 그대로다).
    auto weight = subsystem->GetLayerWeightAt(guid, MergeDirt, 20.0, 3.0);
    REQUIRE(weight.HasValue());
    CHECK(*weight > 0.0f);
    world.Objects().SetEditObservers(nullptr);
    CHECK(logs.ToolErrors() == 0 && logs.ToolWarnings() == 0);
}

// 섞기 값 소스 실패: 그 칠 layer를 쓰는 component weight는 그대로이고 오류·Error 로그와 함께 예약이
// 남는다. 소스를 고치면 다음 처리가 끝낸다.
TEST(TerrainTools_WorldMergePaintSourceFailure) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    Array<ObjectHandle> components(TerrainAllocator());
    const IntVec2 keys[] = {IntVec2{0, 0}, IntVec2{1, 0}};
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(keys), components));
    MergePaintTable table;
    table.missing = MergeDirt;
    const Guid guid = MergeTerrainGuid();
    REQUIRE(subsystem->RequestFullMerge(guid, TerrainMergeKind::Heightmap));
    REQUIRE(subsystem->RequestMerge(guid, components[1], TerrainMergeKind::Weightmap));
    auto failed =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::NotFound);
    // 섞기 값 로그와 component 병합 실패 로그다.
    CHECK(logs.ToolErrors() == 2u);
    CHECK(subsystem->HasMergeRequests(guid));
    MergeReadComponent(world, components[1], [](TerrainComponent& value) noexcept {
        CHECK(value.EditData()->merged.weights.IsEmpty());
        CHECK(value.weightmapLayerAllocations.IsEmpty());
        // 높이는 component마다 독립이라 병합됐다.
        CHECK(value.EditData()->merged.heights[0] != TerrainHeightCodec::DefaultHeight);
    });

    // 되돌린 예약은 weight뿐이다(높이는 끝났다).
    table.missing = AssetId{};
    auto retried =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(retried);
    CHECK(retried.Value().heightComponents == 0u && retried.Value().weightComponents == 1u);
    CHECK(retried.Value().allocationComponents == 1u);
    CHECK(!subsystem->HasMergeRequests(guid));
    MergeReadComponent(world, components[1], [](TerrainComponent& value) noexcept {
        CHECK(!value.EditData()->merged.weights.IsEmpty());
    });
    CHECK(logs.ToolErrors() == 2u && logs.ToolWarnings() == 0);
}

// 법선은 아래·위 줄, 대각 이웃, 빈 칸(표본 없음), 음수 칸 키에서도 지형 전체 격자로 직접 구한 값과
// 같다(칸 (−1, −1)·(0, −1)·(−1, 0), (0, 0)은 비어 있다).
TEST(TerrainTools_WorldMergeNormalsAcrossRowsAndGaps) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const IntVec2 keys[] = {IntVec2{-1, -1}, IntVec2{0, -1}, IntVec2{-1, 0}};
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(keys), components));
    MergePaintTable table;
    const Guid guid = MergeTerrainGuid();
    REQUIRE(subsystem->RequestFullMerge(guid, TerrainMergeKind::Heightmap));
    auto processed =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(processed);
    CHECK(processed.Value().heightComponents == 3u && processed.Value().normalComponents == 3u);

    constexpr int32 side = 2 * MergeQuads + 1;
    constexpr int32 origin = -MergeQuads;
    const usize count = static_cast<usize>(side) * side;
    Array<uint16> heights(TerrainAllocator());
    Array<uint8> valid(TerrainAllocator());
    Array<uint8> normalX(TerrainAllocator());
    Array<uint8> normalY(TerrainAllocator());
    REQUIRE(heights.TryResize(count) && valid.TryResize(count));
    REQUIRE(normalX.TryResize(count) && normalY.TryResize(count));
    auto gridIndex = [](const IntVec2& key, int32 x, int32 y) noexcept {
        return static_cast<usize>((MergeGlobal(key.y, y) - origin) * side +
                                  (MergeGlobal(key.x, x) - origin));
    };
    for (usize index = 0; index < components.Size(); ++index) {
        MergeReadComponent(world, components[index], [&](TerrainComponent& value) noexcept {
            const TerrainMergedData& merged = value.EditData()->merged;
            for (int32 y = 0; y < MergeSide; ++y) {
                for (int32 x = 0; x < MergeSide; ++x) {
                    heights[gridIndex(keys[index], x, y)] =
                        merged.heights[static_cast<usize>(y * MergeSide + x)];
                    valid[gridIndex(keys[index], x, y)] = 1;
                }
            }
        });
    }

    TerrainNormalGrid grid;
    grid.width = side;
    grid.height = side;
    grid.originX = origin;
    grid.originY = origin;
    grid.heights = heights.View();
    grid.valid = valid.View();
    grid.scale = MergeRootScale;
    REQUIRE(TerrainMerge::ComputeNormals(grid, 0, 0, side, side, normalX.View(), normalY.View()));
    for (usize index = 0; index < components.Size(); ++index) {
        MergeReadComponent(world, components[index], [&](TerrainComponent& value) noexcept {
            const TerrainMergedData& merged = value.EditData()->merged;
            bool same = true;
            for (int32 y = 0; y < MergeSide; ++y) {
                for (int32 x = 0; x < MergeSide; ++x) {
                    const usize local = static_cast<usize>(y * MergeSide + x);
                    same = same && merged.normalX[local] == normalX[gridIndex(keys[index], x, y)] &&
                           merged.normalY[local] == normalY[gridIndex(keys[index], x, y)];
                }
            }

            CHECK(same);
        });
    }

    CHECK(logs.ToolErrors() == 0 && logs.ToolWarnings() == 0);
}

// 배치 필드는 proxy 묶음마다 따로 만들고 묶음 격자 좌표는 칸 키 − 묶음 최소 칸 키다(주인 (0, 0),
// region (2, 1)·(3, 1) → 묶음 좌표 (0, 0)·(1, 0)).
TEST(TerrainTools_WorldMergeLayoutPerProxyBatch) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const IntVec2 ownerKeys[] = {IntVec2{0, 0}};
    const IntVec2 regionKeys[] = {IntVec2{2, 1}, IntVec2{3, 1}};
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(ownerKeys), components));
    auto region = MergeSpawnRegion(world, IntVec2{2 * MergeQuads, MergeQuads},
                                   Span<const IntVec2>(regionKeys), components);
    REQUIRE(region);
    const TerrainInfo* info = subsystem->FindInfo(MergeTerrainGuid());
    REQUIRE(info != nullptr);
    CHECK(info->ComponentProxy(regionKeys[0]) == region.Value());
    CHECK(info->ComponentProxy(regionKeys[1]) == region.Value());
    CHECK(info->ComponentProxy(ownerKeys[0]) != region.Value());

    MergePaintTable table;
    const Guid guid = MergeTerrainGuid();
    REQUIRE(subsystem->RequestFullMerge(guid, TerrainMergeKind::Weightmap));
    auto processed =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(processed);
    CHECK(processed.Value().weightComponents == 3u);
    CHECK(processed.Value().allocationComponents == 3u);

    Array<Array<AssetId>> ids(TerrainAllocator());
    Array<Array<uint8>> kept(TerrainAllocator());
    for (usize index = 0; index < components.Size(); ++index) {
        Array<AssetId> componentIds(TerrainAllocator());
        Array<uint8> componentKept(TerrainAllocator());
        MergeReadComponent(world, components[index], [&](TerrainComponent& value) noexcept {
            MergeExpectedKept(*value.EditData(), table, index == 0, componentIds, componentKept);
        });
        REQUIRE(ids.TryPushBack(Move(componentIds)) && kept.TryPushBack(Move(componentKept)));
    }

    auto texels = TerrainComponentTexels::Create(MergeQuads, 1);
    REQUIRE(texels);
    // 묶음마다(주인 [0], region [1, 2]) 묶음 좌표로 직접 배치한다.
    const usize batches[2][2] = {{0, 0}, {1, 2}};
    const usize batchSizes[2] = {1, 2};
    const IntVec2 batchMinimum[2] = {ownerKeys[0], regionKeys[0]};
    for (usize batch = 0; batch < 2; ++batch) {
        Array<Span<const uint8>> planes(TerrainAllocator());
        Array<TerrainWeightmapComponentLayers> inputs(TerrainAllocator());
        REQUIRE(planes.TryReserve(16));
        for (usize member = 0; member < batchSizes[batch]; ++member) {
            const usize index = batches[batch][member];
            const usize first = planes.Size();
            for (usize paint = 0; paint < ids[index].Size(); ++paint) {
                REQUIRE(planes.TryPushBack(
                    Span<const uint8>(kept[index].Data() + paint * MergeVertices, MergeVertices)));
            }

            const IntVec2 key = index == 0 ? ownerKeys[0] : regionKeys[index - 1];
            TerrainWeightmapComponentLayers input;
            input.coordinate =
                IntVec2{key.x - batchMinimum[batch].x, key.y - batchMinimum[batch].y};
            input.layers = Span<const Span<const uint8>>(planes.Data() + first, ids[index].Size());
            REQUIRE(inputs.TryPushBack(input));
        }

        auto layout = TerrainWeightmapLayout::Create(texels.Value(), inputs.View());
        REQUIRE(layout);
        for (usize member = 0; member < batchSizes[batch]; ++member) {
            const usize index = batches[batch][member];
            const TerrainWeightmapComponentLayout& placed = layout.Value().Components()[member];
            MergeReadComponent(world, components[index], [&](TerrainComponent& value) noexcept {
                REQUIRE(value.weightmapLayerAllocations.Size() == placed.layers.Size());
                for (usize slot = 0; slot < placed.layers.Size(); ++slot) {
                    const TerrainWeightmapAllocation& allocation =
                        value.weightmapLayerAllocations[slot];
                    const TerrainWeightmapLayerChannel& channel = placed.layers[slot];
                    CHECK(allocation.layerInfo.asset ==
                          ids[index][static_cast<usize>(channel.layerIndex)]);
                    CHECK(allocation.textureIndex == channel.textureIndex);
                    CHECK(allocation.channel == channel.channel);
                }
            });
        }
    }

    CHECK(logs.ToolErrors() == 0 && logs.ToolWarnings() == 0);
}

// 섞기 값 소스가 다른 칠 layer 값으로 답하거나 구멍 마커가 구멍 layer id와 어긋나면
// InvalidArgument와 Error 로그(소스·component 둘)이고 weight는 그대로, 예약은 남는다.
TEST(TerrainTools_WorldMergeRejectsInconsistentBlends) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const IntVec2 keys[] = {IntVec2{0, 0}};
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(keys), components));
    MergePaintTable table;
    const Guid guid = MergeTerrainGuid();

    table.wrong = MergeDirt;
    REQUIRE(subsystem->RequestMerge(guid, components[0], TerrainMergeKind::Weightmap));
    auto wrongId =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(!wrongId);
    CHECK(wrongId.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.ToolErrors() == 2u);
    CHECK(subsystem->HasMergeRequests(guid));

    table.wrong = AssetId{};
    table.blends[4].hole = false;
    auto wrongHole =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(!wrongHole);
    CHECK(wrongHole.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.ToolErrors() == 4u);
    CHECK(subsystem->HasMergeRequests(guid));
    MergeReadComponent(world, components[0], [](TerrainComponent& value) noexcept {
        CHECK(value.EditData()->merged.weights.IsEmpty());
        CHECK(value.weightmapLayerAllocations.IsEmpty());
    });

    table.blends[4].hole = true;
    auto fixed =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(fixed);
    CHECK(fixed.Value().weightComponents == 1u && fixed.Value().allocationComponents == 1u);
    CHECK(!subsystem->HasMergeRequests(guid));
    CHECK(logs.ToolErrors() == 4u && logs.ToolWarnings() == 0);
}

// 미룸 처리(deferFieldWrites — 5.7절 TN2d4c2): (0, 0)은 높이를 바꿔 경계 값이 달라지고, (1, 0)은
// 모래 weight를 칠해 칠 layer 집합이 늘고, (2, 0)은 흙 weight 값만 바꾼다. 미룸은 높이·법선과 (2,
// 0) weight만 넣고 경계·(1, 0) weight·배치를 그대로 두며 두 component의 예약을 되돌린다(Error
// 없음). 보통 처리가 그 둘을 마저 쓴다.
TEST(TerrainTools_WorldMergeDeferFieldWrites) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    MergePaintTable table;
    const Guid guid = MergeTerrainGuid();
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(MergeThreeKeys), components));
    REQUIRE(subsystem->RequestFullMerge(guid,
                                        TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap));
    REQUIRE(TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access()));
    REQUIRE(!subsystem->HasMergeRequests(guid));

    Box<double> box{};
    uint16 height = 0;
    usize allocations = 0;
    usize weightPlanes = 0;
    Array<uint8> dirtBefore(TerrainAllocator());
    MergeReadComponent(world, components[0], [&](TerrainComponent& value) noexcept {
        box = value.cachedLocalBox;
        height = value.EditData()->merged.heights[0];
    });
    // 높이를 미룬 component의 충돌은 미루는 동안 그대로이고 놓은 뒤 새 높이로 다시 만든다.
    const Array<uint16> collisionBefore =
        MergeCollisionHeights(world, *subsystem, MergeThreeKeys[0]);
    REQUIRE(!collisionBefore.IsEmpty());
    Array<uint8> neighborNormals(TerrainAllocator());
    MergeReadComponent(world, components[1], [&](TerrainComponent& value) noexcept {
        allocations = value.weightmapLayerAllocations.Size();
        weightPlanes = value.EditData()->merged.weights.Size();
        CHECK(neighborNormals.TryAppend(value.EditData()->merged.normalX.View()));
    });
    Box<double> unchangedBox{};
    MergeReadComponent(world, components[2], [&](TerrainComponent& value) noexcept {
        unchangedBox = value.cachedLocalBox;
    });
    MergeReadComponent(world, components[2], [&](TerrainComponent& value) noexcept {
        for (const TerrainMergedWeights& weights : value.EditData()->merged.weights) {
            if (weights.layerInfo == MergeDirt) {
                CHECK(dirtBefore.TryAppend(weights.weights.View()));
            }
        }
    });
    REQUIRE(!dirtBefore.IsEmpty());

    MergeChangeData(world, components[0], [](TerrainComponentEditData& data) noexcept {
        TerrainEditLayerData* base = data.FindLayer(MergeBaseGuid());
        REQUIRE(base != nullptr);
        for (uint16& value : base->heights) {
            value = static_cast<uint16>(value + MergeDeferRaise);
        }
    });
    MergeChangeData(world, components[1], [](TerrainComponentEditData& data) noexcept {
        TerrainEditLayerWeights* sand = data.FindLayer(MergeBaseGuid())->FindWeights(MergeSand);
        REQUIRE(sand != nullptr);
        for (uint8& value : sand->weights) {
            value = MergeDeferSand;
        }
    });
    MergeChangeData(world, components[2], [](TerrainComponentEditData& data) noexcept {
        TerrainEditLayerWeights* dirt = data.FindLayer(MergeBaseGuid())->FindWeights(MergeDirt);
        REQUIRE(dirt != nullptr);
        for (uint8& value : dirt->weights) {
            value = MergeDeferDirt;
        }
    });

    REQUIRE(subsystem->RequestMerge(guid, components[0], TerrainMergeKind::Heightmap));
    REQUIRE(subsystem->RequestMerge(guid, components[1], TerrainMergeKind::Weightmap));
    // components[2]의 높이는 그대로라 병합해도 경계가 같다: 미루지 않고 예약도 되돌리지 않는다.
    REQUIRE(subsystem->RequestMerge(guid, components[2],
                                    TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap));
    TerrainWorldMergeOptions defer;
    defer.deferFieldWrites = true;
    auto deferred = TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(),
                                               world.Access(), defer);
    REQUIRE(deferred);
    CHECK(deferred.Value().heightComponents == 2u);
    CHECK(deferred.Value().normalComponents >= 2u);
    CHECK(deferred.Value().weightComponents == 1u);
    CHECK(deferred.Value().allocationComponents == 0u);
    CHECK(deferred.Value().deferredComponents == 2u);
    MergeReadComponent(world, components[0], [&](TerrainComponent& value) noexcept {
        CHECK(value.EditData()->merged.heights[0] != height);
        CHECK(value.cachedLocalBox.min == box.min && value.cachedLocalBox.max == box.max);
    });
    CHECK(MergeSameHeights(MergeCollisionHeights(world, *subsystem, MergeThreeKeys[0]).View(),
                           collisionBefore.View()));
    MergeReadComponent(world, components[1], [&](TerrainComponent& value) noexcept {
        CHECK(value.weightmapLayerAllocations.Size() == allocations);
        CHECK(value.EditData()->merged.weights.Size() == weightPlanes);
        // 이웃(높이를 바꾼 components[0]에 붙은 줄)의 법선도 끄는 동안 병합한다.
        const Array<uint8>& normals = value.EditData()->merged.normalX;
        REQUIRE(normals.Size() == neighborNormals.Size());
        bool changed = false;
        for (usize vertex = 0; vertex < normals.Size(); ++vertex) {
            changed = changed || normals[vertex] != neighborNormals[vertex];
        }

        CHECK(changed);
    });
    MergeReadComponent(world, components[2], [&](TerrainComponent& value) noexcept {
        bool changed = false;
        for (const TerrainMergedWeights& weights : value.EditData()->merged.weights) {
            if (weights.layerInfo == MergeDirt) {
                REQUIRE(weights.weights.Size() == dirtBefore.Size());
                for (usize vertex = 0; vertex < dirtBefore.Size(); ++vertex) {
                    changed = changed || weights.weights[vertex] != dirtBefore[vertex];
                }
            }
        }

        CHECK(changed);
        CHECK(value.cachedLocalBox.min == unchangedBox.min &&
              value.cachedLocalBox.max == unchangedBox.max);
    });

    TerrainMergeBatch batch;
    REQUIRE(subsystem->TakeMergeRequests(guid, batch));
    CHECK(batch.full == TerrainMergeKind::None);
    REQUIRE(batch.components.Size() == 2u);
    for (const TerrainMergeRequest& request : batch.components) {
        if (request.component == components[0]) {
            // 높이를 미룬 component는 충돌도 만들지 않아 Collision 예약이 함께 돌아온다(4.6절 5).
            CHECK(request.kind == (TerrainMergeKind::Heightmap | TerrainMergeKind::Collision));
        } else {
            CHECK(request.component == components[1]);
            CHECK(request.kind == TerrainMergeKind::Weightmap);
        }

        REQUIRE(subsystem->RequestMerge(guid, request.component, request.kind));
    }

    auto written =
        TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
    REQUIRE(written);
    CHECK(written.Value().deferredComponents == 0u);
    CHECK(written.Value().allocationComponents >= 1u);
    CHECK(!subsystem->HasMergeRequests(guid));
    MergeReadComponent(world, components[0], [&](TerrainComponent& value) noexcept {
        CHECK(!(value.cachedLocalBox.min == box.min && value.cachedLocalBox.max == box.max));
        CHECK(MergeSameHeights(MergeCollisionHeights(world, *subsystem, MergeThreeKeys[0]).View(),
                               value.EditData()->merged.heights.View()));
    });
    MergeReadComponent(world, components[1], [&](TerrainComponent& value) noexcept {
        bool sand = false;
        for (const TerrainWeightmapAllocation& allocation : value.weightmapLayerAllocations) {
            sand = sand || allocation.layerInfo.asset == MergeSand;
        }

        CHECK(sand);
        CHECK(value.EditData()->merged.weights.Size() == weightPlanes + 1);
    });
    CHECK(logs.ToolErrors() == 0 && logs.ToolWarnings() == 0);
}

// 배치는 섞기 값의 이름을 적는다. 이름만 바뀌어도 배치를 다시 쓰고, 한 component에 같은 이름이
// 둘이면 알린다(Docs/Design/Terrain 14.7.1절).
TEST(TerrainTools_WorldMergeWritesLayerNames) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    Array<ObjectHandle> components(TerrainAllocator());
    const IntVec2 keys[] = {IntVec2{0, 0}};
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(keys), components));
    MergePaintTable table;
    const char* names[] = {"Rock", "Grass", "Sand", "Dirt", "Hole"};
    for (usize index = 0; index < 5; ++index) {
        table.blends[index].layerName = fixture.Intern(names[index]);
    }

    const Guid guid = MergeTerrainGuid();
    const auto merge = [&]() noexcept {
        CHECK(subsystem->RequestFullMerge(guid, TerrainMergeKind::Weightmap));
        auto done =
            TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(), world.Access());
        CHECK(done);
        return done ? done.Value().allocationComponents : 0u;
    };
    const auto named = [&]() noexcept {
        bool same = false;
        MergeReadComponent(world, components[0], [&](TerrainComponent& value) noexcept {
            same = value.weightmapLayerAllocations.Size() > 1;
            for (const TerrainWeightmapAllocation& allocation : value.weightmapLayerAllocations) {
                const TerrainPaintLayerBlend* blend = table.Blend(allocation.layerInfo.asset);
                same = same && blend != nullptr && blend->layerName == allocation.layerName;
            }
        });
        return same;
    };
    CHECK(merge() == 1u);
    CHECK(named());
    CHECK(merge() == 0u);

    table.blends[3].layerName = fixture.Intern("Mud");
    CHECK(merge() == 1u);
    CHECK(named());
    CHECK(merge() == 0u);
    CHECK(logs.ToolWarnings() == 0u);

    // dirt와 grass의 이름이 같다. 배치는 그대로 쓴다.
    table.blends[3].layerName = fixture.Intern("grass");
    CHECK(merge() == 1u);
    CHECK(named());
    CHECK(logs.ToolWarnings() == 1u);
    CHECK(logs.LastToolWarning().Contains("same layer name"));
    CHECK(logs.ToolErrors() == 0u);
}

// 읽지 못하는 layer를 칠한 component가 같은 proxy에 있어도 다른 component의 배치를 쓴다. 그
// component는 적혀 있던 이름을 지킨다. 같은 이름 알림은 배치가 바뀐 component만 낸다.
TEST(TerrainTools_WorldMergeUnreadableNeighborLayer) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    Array<ObjectHandle> components(TerrainAllocator());
    const IntVec2 keys[] = {IntVec2{0, 0}, IntVec2{1, 0}};
    REQUIRE(MergeSpawn(fixture, Span<const IntVec2>(keys), components));
    MergePaintTable table;
    const char* names[] = {"Rock", "Grass", "Sand", "Dirt", "Hole"};
    for (usize index = 0; index < 5; ++index) {
        table.blends[index].layerName = fixture.Intern(names[index]);
    }

    const Guid guid = MergeTerrainGuid();
    const auto merge = [&]() noexcept {
        return TerrainWorldMerge::Process(world, guid, table, TerrainTestCollision(),
                                          world.Access());
    };
    REQUIRE(subsystem->RequestFullMerge(guid, TerrainMergeKind::Weightmap));
    REQUIRE(merge());
    const auto allocated = [&](usize component, const AssetId& layerInfo) noexcept {
        Optional<Name> name;
        MergeReadComponent(world, components[component], [&](TerrainComponent& value) noexcept {
            for (const TerrainWeightmapAllocation& allocation : value.weightmapLayerAllocations) {
                if (allocation.layerInfo.asset == layerInfo) {
                    name = allocation.layerName;
                }
            }
        });
        return name;
    };

    // dirt를 component 1에만 남기고 읽을 수 없게 한 뒤 component 0만 병합한다.
    REQUIRE(allocated(0, MergeDirt).HasValue() && allocated(1, MergeDirt).HasValue());
    table.missing = MergeDirt;
    MergeChangeData(world, components[0], [](TerrainComponentEditData& data) noexcept {
        for (TerrainEditLayerData& layer : data.layers) {
            for (usize plane = layer.weights.Size(); plane-- > 0;) {
                if (layer.weights[plane].layerInfo == MergeDirt) {
                    REQUIRE(layer.weights.TryRemoveAt(plane));
                }
            }
        }
    });
    REQUIRE(subsystem->RequestMerge(guid, components[0], TerrainMergeKind::Weightmap));
    auto merged = merge();
    REQUIRE(merged);
    CHECK(merged.Value().allocationComponents >= 1u);
    CHECK(!subsystem->HasMergeRequests(guid));
    CHECK(!allocated(0, MergeDirt).HasValue());
    const Optional<Name> kept = allocated(1, MergeDirt);
    REQUIRE(kept.HasValue());
    CHECK(*kept == table.blends[3].layerName);
    CHECK(logs.ToolErrors() == 0u && logs.ToolWarnings() == 1u);
    CHECK(logs.LastToolWarning().Contains("could not be read"));
}

} // namespace rocks::test::terrain_world_merge_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
