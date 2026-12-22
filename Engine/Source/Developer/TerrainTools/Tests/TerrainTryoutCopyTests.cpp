// Tryout World 복제의 편집 소스·충돌 시험(Docs/Design/Terrain 2.3절 "구조 스냅샷·복제", 12.1절
// "편집 소스 hook" — TN2f, 4.6절 5 TN3c3): 편집 World 레벨의 지형을 다른 타입 Registry의 Tryout
// World에 복제하면 component 편집 소스 byte와 충돌 짝 데이터 byte가 같고, Tryout World 높이 질의와
// 아래로 쏜 trace가 편집 World와 같은 값을 준다(RocksStrata 40.8절 NP2 — 본문 옆 native 블록, 등록
// 전 읽기).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../../../Runtime/Terrain/Tests/TerrainWorldTestSupport.h"
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Collision/BodyMaterial.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Object/ModuleRegistration.h>
#include <Platform/Fatal.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainCollisionDataFormat.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/Render/TerrainHeightmapSlot.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainWorldRenderData.h>
#include <TestSupport/Test.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

namespace rocks::test::terrain_tryout_copy_tests_file {

namespace {

// 두 component가 weightmap 한 장의 다른 채널에 칠한 layer와 그 이름이다.
constexpr AssetId TryoutGrass{Guid{0x5452594f55544752ull, 1}};
constexpr const char* TryoutGrassName = "Grass";
constexpr uint8 TryoutGrassWeight = 40;

// 가장 작은 component(7 quad × subsection 1 — 정점 8 × 8)다.
constexpr int32 TryoutQuads = 7;
constexpr int32 TryoutSide = TryoutQuads + 1;
// 시험 지형 GUID 값이다.
constexpr uint64 TryoutGuidHigh = 0x5452594f55544552ull;
constexpr uint64 TryoutGuidLow = 1;
// 칸 둘이다(편집 소스 둘 다 있음).
constexpr IntVec2 TryoutBases[] = {{0, 0}, {TryoutQuads, 0}};
// 병합 높이 평면의 기울기(정점마다 높이 값 — 16 bit 단위)다.
constexpr int32 TryoutSlopeX = 3;
constexpr int32 TryoutSlopeY = 5;
// 높이를 묻는 지형 정점 공간 점이다(두 component에 걸쳐).
constexpr double TryoutSamples[][2] = {{1.25, 2.5}, {6.75, 3.0}, {9.5, 6.25}};
// World 문맥 값이다.
constexpr uint64 TryoutContextHigh = 0x54525943504f5954ull;
constexpr uint64 TryoutEditSalt = 1;
constexpr uint64 TryoutCopySalt = 2;
constexpr double TryoutFixedStep = 1.0 / 60.0;
constexpr double TryoutMaxStep = 0.25;
constexpr uint32 TryoutMaxSubsteps = 8;
// 보간 높이와 평면 식 값의 허용 차이(cm — double 반올림)다.
constexpr double TryoutHeightTolerance = 1e-9;
// hook 블록이 있는 노드 수다(칸마다 편집 소스 component와 충돌 짝, 그리고 렌더 자료를 싣는 지형
// Actor 하나).
constexpr usize TryoutNativeNodes = 2 * (sizeof(TryoutBases) / sizeof(TryoutBases[0])) + 1;
// trace를 쏘는 높이(cm)와 Jolt float 접점의 허용 오차(cm)다.
constexpr double TryoutTraceTop = 5000.0;
constexpr double TryoutHitTolerance = 0.05;
const QueryFilter TryoutStaticBodies =
    QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));

Guid TryoutGuid() noexcept {
    Guid value;
    value.high = TryoutGuidHigh;
    value.low = TryoutGuidLow;
    return value;
}

// 지형 하나를 복제할 수 있는 타입 집합(편집기와 Tryout Engine이 따로 갖는다)이다.
struct TryoutTerrainTypes {
    TryoutTerrainTypes() noexcept : types(allocator), modules(types, allocator), names(allocator) {
        registered =
            names.Initialize().IsOk() && asset_test::RegisterAssetTestTypes(modules).IsOk() &&
            RegisterWorldTypes(modules).IsOk() && RegisterLevelAssetsTypes(modules).IsOk() &&
            RegisterTerrainTypes(modules).IsOk();
    }

    ~TryoutTerrainTypes() noexcept {
        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    bool registered = false;
};

// subsystems(물리·지형 색인)를 넣은 World다(초기화까지 — 실패면 빈 포인터).
UniquePtr<World> TryoutMakeWorld(TryoutTerrainTypes& set, WorldKind kind, uint64 salt,
                                 Span<const WorldSubsystemType> subsystems) noexcept {
    WorldDesc desc;
    desc.name = kind == WorldKind::Tryout ? "TerrainTryout" : "TerrainEdit";
    desc.kind = kind;
    desc.context = {TryoutContextHigh, salt};
    desc.timeStep = {TryoutFixedStep, TryoutMaxStep, TryoutMaxSubsteps};
    desc.subsystems = subsystems;
    desc.objects.names = &set.names;
    auto made = UniquePtr<World>::TryMake(set.allocator, set.allocator, set.types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

// 정점 (x, y)(지형 좌표)의 병합 높이 값이다.
uint16 TryoutHeight(int32 x, int32 y) noexcept {
    return static_cast<uint16>(TerrainHeightCodec::DefaultHeight + x * TryoutSlopeX +
                               y * TryoutSlopeY);
}

TerrainComponentEditData TryoutEditData(IntVec2 base) noexcept {
    auto created = TerrainComponentEditData::TryCreate(TryoutQuads);
    if (!created) {
        platform::Fatal("Terrain tryout test edit data could not be created");
    }

    TerrainComponentEditData data = Move(created.Value());
    for (int32 y = 0; y < TryoutSide; ++y) {
        for (int32 x = 0; x < TryoutSide; ++x) {
            data.merged.heights[static_cast<usize>(y * TryoutSide + x)] =
                TryoutHeight(base.x + x, base.y + y);
        }
    }

    TerrainMergedWeights grass;
    grass.layerInfo = TryoutGrass;
    if (!grass.weights.TryResize(static_cast<usize>(TryoutSide) * TryoutSide)) {
        platform::Fatal("Terrain tryout test weights could not be created");
    }

    for (usize vertex = 0; vertex < grass.weights.Size(); ++vertex) {
        grass.weights[vertex] = static_cast<uint8>(TryoutGrassWeight + base.x + vertex);
    }

    if (!data.merged.weights.TryPushBack(Move(grass))) {
        platform::Fatal("Terrain tryout test weights could not be added");
    }

    return data;
}

// base 칸 component와 같은 높이(mip 0, 재질 하나 — 엔진 기본)의 충돌 데이터다.
TerrainCollisionData TryoutCollisionData(Allocator& allocator, IntVec2 base) noexcept {
    TerrainCollisionData data(allocator);
    data.collisionSizeQuads = TryoutQuads;
    data.collisionScale = 1.0f;
    double low = 0.0;
    double high = 0.0;
    for (int32 y = 0; y < TryoutSide; ++y) {
        for (int32 x = 0; x < TryoutSide; ++x) {
            const uint16 height = TryoutHeight(base.x + x, base.y + y);
            const double z = TerrainHeightCodec::ToLocalHeight(height);
            low = (x == 0 && y == 0) || z < low ? z : low;
            high = (x == 0 && y == 0) || z > high ? z : high;
            (void)data.heights.TryPushBack(height);
        }
    }

    for (int32 cell = 0; cell < TryoutQuads * TryoutQuads; ++cell) {
        (void)data.cellMaterials.TryPushBack(0);
    }

    (void)data.materials.TryPushBack(BodyMaterial{});
    data.cachedLocalBox = Box<double>(Vec3d(0.0, 0.0, low), Vec3d(TryoutQuads, TryoutQuads, high));
    return data;
}

// level에 칸마다 편집 소스를 가진 component와 데이터를 가진 충돌 짝을 단 지형을 둔다.
bool TryoutBuildLevel(World& edit, ObjectHandle& level, Array<ObjectHandle>& components) noexcept {
    auto made = edit.CreateLevel("TerrainTryout");
    if (!made) {
        return false;
    }

    level = made.Value();
    SpawnParams params;
    params.level = level;
    auto spawned = edit.SpawnActorDeferred<Terrain>(params);
    if (!spawned) {
        return false;
    }

    const ObjectHandle actor = spawned.Value();
    auto sized = edit.With<TerrainProxy>(actor, [](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = TryoutGuid();
        proxy.componentSizeQuads = TryoutQuads;
        proxy.subsectionSizeQuads = TryoutQuads;
        proxy.numSubsections = 1;
    });
    if (!sized) {
        return false;
    }

    auto grassName = edit.Objects().Names()->TryIntern(TryoutGrassName);
    if (!grassName) {
        return false;
    }

    for (const IntVec2 base : TryoutBases) {
        auto added = edit.AddComponent<TerrainComponent>(actor);
        if (!added) {
            return false;
        }

        auto set =
            edit.With<TerrainComponent>(added.Value(), [&](TerrainComponent& value) noexcept {
                value.sectionBase = base;
                value.componentSizeQuads = TryoutQuads;
                value.subsectionSizeQuads = TryoutQuads;
                value.numSubsections = 1;
                if (auto data = value.SetEditData(TryoutEditData(base)); !data) {
                    return data;
                }

                TerrainWeightmapAllocation grass(TerrainAllocator());
                grass.layerInfo.asset = TryoutGrass;
                grass.layerName = grassName.Value();
                grass.channel = base.x / TryoutQuads;
                if (auto placed = value.weightmapLayerAllocations.TryPushBack(Move(grass));
                    !placed) {
                    return placed;
                }

                // 등록이 맞출 자리에 미리 둔다(맞춤 Warning 없이).
                return value.SetRelativeTransform(
                    Transform(Quatd::Identity(),
                              TerrainComponent::ExpectedRelativeLocation(base, {}), Vec3d::One()));
            });
        if (!set || !components.TryPushBack(added.Value())) {
            return false;
        }

        auto pair = edit.AddComponent<TerrainCollisionComponent>(actor);
        if (!pair) {
            return false;
        }

        auto paired = edit.With<TerrainCollisionComponent>(
            pair.Value(), [&](TerrainCollisionComponent& value) noexcept {
                value.sectionBase = base;
                if (auto placed = value.SetRelativeTransform(Transform(
                        Quatd::Identity(), TerrainComponent::ExpectedRelativeLocation(base, {}),
                        Vec3d::One()));
                    !placed) {
                    return placed;
                }

                return value.SetCollisionData(TryoutCollisionData(TerrainAllocator(), base));
            });
        if (!paired) {
            return false;
        }
    }

    return edit.FinishSpawning(actor).IsOk();
}

// 지형 색인에서 칸 key의 component 편집 소스 byte(2.3절 형식)다. 없으면 false.
bool TryoutComponentBytes(World& world, IntVec2 key, Array<uint8>& out) noexcept {
    out.Clear();
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return false;
    }

    const TerrainInfo* info = subsystem->FindInfo(TryoutGuid());
    if (info == nullptr) {
        return false;
    }

    const ObjectHandle component = info->FindComponent(key);
    auto written = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        const TerrainComponentEditData* data = value.EditData();
        return data != nullptr && TerrainEditDataFormat::TryWrite(*data, out).IsOk();
    });
    return written.IsOk() && written.Value();
}

// 지형 색인에서 칸 key의 충돌 짝 데이터 byte(4.6절 1 형식)다. 없으면 false.
bool TryoutCollisionBytes(World& world, IntVec2 key, Array<uint8>& out) noexcept {
    out.Clear();
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = subsystem == nullptr ? nullptr : subsystem->FindInfo(TryoutGuid());
    if (info == nullptr) {
        return false;
    }

    auto written = world.With<TerrainCollisionComponent>(
        info->FindCollisionComponent(key), [&](TerrainCollisionComponent& value) noexcept {
            const TerrainCollisionData* data = value.CollisionData();
            return data != nullptr && TerrainCollisionDataFormat::TryWrite(*data, out).IsOk();
        });
    return written.IsOk() && written.Value();
}

// (x, y)(world cm — 지형 정점 공간과 같다, root scale 1)에서 아래로 쏜 trace의 접점 높이다.
Optional<double> TryoutTraceDown(const World& world, double x, double y) noexcept {
    QueryParams params;
    params.traceComplex = true;
    HitResult hit;
    if (!LineTraceFirst(world, Vec3d(x, y, TryoutTraceTop), Vec3d(x, y, -TryoutTraceTop),
                        TryoutStaticBodies, params, hit)) {
        return Optional<double>{};
    }

    return Optional<double>{hit.impactPoint.z};
}

// 칸 base component의 렌더 자료 자리 사본이다. 읽지 못하면 false.
bool TryoutHeightmapSlot(World& world, IntVec2 base, TerrainHeightmapSlot& out) noexcept {
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = subsystem == nullptr ? nullptr : subsystem->FindInfo(TryoutGuid());
    if (info == nullptr) {
        return false;
    }

    const IntVec2 key{base.x / TryoutQuads, base.y / TryoutQuads};
    return world
        .With<TerrainComponent>(
            info->FindComponent(key),
            [&](TerrainComponent& value) noexcept -> Result<void> {
                const TerrainHeightmapSlot& slot = value.HeightmapSlot();
                out.heightmap = slot.heightmap;
                out.texelOffset = slot.texelOffset;
                out.scaleBias = slot.scaleBias;
                out.localBox = slot.localBox;
                if (auto added = out.mipToMipMaxDeltas.TryAppend(slot.mipToMipMaxDeltas.View());
                    !added) {
                    return added;
                }

                return out.heightBlocks.TryAppend(slot.heightBlocks.View());
            })
        .IsOk();
}

// 칸 base component의 weightmap 묶음이다(없으면 null).
SharedPtr<const TerrainWeightmaps> TryoutWeightmaps(World& world, IntVec2 base) noexcept {
    SharedPtr<const TerrainWeightmaps> found;
    TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = subsystem == nullptr ? nullptr : subsystem->FindInfo(TryoutGuid());
    if (info != nullptr) {
        const IntVec2 key{base.x / TryoutQuads, base.y / TryoutQuads};
        (void)world.With<TerrainComponent>(
            info->FindComponent(key),
            [&](TerrainComponent& value) noexcept { found = value.Weightmaps(); });
    }

    return found;
}

bool TryoutSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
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

} // namespace

TEST(TerrainTools_TryoutCopyCarriesEditData) {
    TerrainTestLogs logs;
    TryoutTerrainTypes editTypes;
    REQUIRE(editTypes.registered);
    TryoutTerrainTypes tryoutTypes;
    REQUIRE(tryoutTypes.registered);
    const WorldSubsystemType editSubsystems[] = {PhysicsWorldSubsystem::Type(),
                                                 TerrainWorldSubsystem::Type()};
    const WorldSubsystemType tryoutSubsystems[] = {PhysicsWorldSubsystem::Type(),
                                                   TerrainWorldSubsystem::Type()};

    UniquePtr<World> edit = TryoutMakeWorld(editTypes, WorldKind::Editor, TryoutEditSalt,
                                            Span<const WorldSubsystemType>(editSubsystems));
    REQUIRE(edit.Get() != nullptr);
    ObjectHandle level{};
    Array<ObjectHandle> components(editTypes.allocator);
    REQUIRE(TryoutBuildLevel(*edit, level, components));

    // 렌더 자료를 만든다(셸에서는 병합 처리기의 Tick이 Tryout 시작 앞에서 한다).
    auto built = TerrainWorldRenderData::Process(*edit, TryoutGuid());
    REQUIRE(built);
    CHECK(built.Value().builtHeightmaps == 1 && built.Value().builtWeightmaps == 1);

    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(editTypes.allocator);
    REQUIRE(EncodeLevelForTryout(editTypes.allocator, *edit, level, nullptr, body));
    // native 노드는 지형 Actor와 component 넷이다(편집 소스 component 둘과 충돌 짝 둘 — edit
    // layer는 hook이 없다).
    CHECK(body.nativeNodes.Size() == TryoutNativeNodes);
    CHECK(!body.nativeData.IsEmpty());

    UniquePtr<World> tryout = TryoutMakeWorld(tryoutTypes, WorldKind::Tryout, TryoutCopySalt,
                                              Span<const WorldSubsystemType>(tryoutSubsystems));
    REQUIRE(tryout.Get() != nullptr);
    auto adopted = AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, nullptr, nullptr);
    REQUIRE(adopted);
    CHECK(adopted.Value().nativeDataError == ErrorCode::None);
    CHECK(adopted.Value().nativeDataNodes == TryoutNativeNodes);

    // 편집 소스 byte가 칸마다 같다(색인에 든 component가 복제한 편집 소스를 갖는다).
    Array<uint8> original(editTypes.allocator);
    Array<uint8> copied(tryoutTypes.allocator);
    for (const IntVec2 base : TryoutBases) {
        const IntVec2 key{base.x / TryoutQuads, base.y / TryoutQuads};
        REQUIRE(TryoutComponentBytes(*edit, key, original));
        REQUIRE(TryoutComponentBytes(*tryout, key, copied));
        CHECK(TryoutSameBytes(original.View(), copied.View()));
        REQUIRE(TryoutCollisionBytes(*edit, key, original));
        REQUIRE(TryoutCollisionBytes(*tryout, key, copied));
        CHECK(TryoutSameBytes(original.View(), copied.View()));
    }

    // 렌더 자료도 같다: 두 component가 사본 하나를 나누고 자리와 byte가 편집 World와 같다.
    SharedPtr<TerrainRenderTexture> shared;
    for (const IntVec2 base : TryoutBases) {
        TerrainHeightmapSlot source;
        TerrainHeightmapSlot target;
        REQUIRE(TryoutHeightmapSlot(*edit, base, source));
        REQUIRE(TryoutHeightmapSlot(*tryout, base, target));
        REQUIRE(source.heightmap && target.heightmap);
        CHECK(!(source.heightmap == target.heightmap));
        CHECK(!shared || shared == target.heightmap);
        shared = target.heightmap;
        CHECK(target.texelOffset == source.texelOffset);
        CHECK(target.scaleBias.x == source.scaleBias.x && target.scaleBias.z == source.scaleBias.z);
        CHECK(target.localBox.max.z == source.localBox.max.z);
        CHECK(target.mipToMipMaxDeltas.Size() == source.mipToMipMaxDeltas.Size());
        REQUIRE(!source.heightBlocks.IsEmpty() &&
                target.heightBlocks.Size() == source.heightBlocks.Size());
        for (usize block = 0; block < source.heightBlocks.Size(); ++block) {
            CHECK(target.heightBlocks[block].x == source.heightBlocks[block].x &&
                  target.heightBlocks[block].y == source.heightBlocks[block].y);
        }

        CHECK(TryoutSameBytes(target.heightmap->MipChain(), source.heightmap->MipChain()));
    }

    // weightmap도 두 component가 사본 한 장을 나눈다. 이름은 Tryout World의 pool에 든다.
    SharedPtr<TerrainRenderTexture> sharedWeights;
    for (const IntVec2 base : TryoutBases) {
        const SharedPtr<const TerrainWeightmaps> source = TryoutWeightmaps(*edit, base);
        const SharedPtr<const TerrainWeightmaps> target = TryoutWeightmaps(*tryout, base);
        REQUIRE(source && target);
        REQUIRE(source->textures.Size() == 1 && target->textures.Size() == 1);
        CHECK(!(source->textures[0] == target->textures[0]));
        CHECK(!sharedWeights || sharedWeights == target->textures[0]);
        sharedWeights = target->textures[0];
        CHECK(TryoutSameBytes(source->textures[0]->MipChain(), target->textures[0]->MipChain()));
        REQUIRE(target->allocations.Size() == 1);
        const TerrainWeightmapAllocation& copy = target->allocations[0];
        CHECK(copy.layerInfo.asset == TryoutGrass && copy.textureIndex == 0);
        CHECK(copy.channel == base.x / TryoutQuads);
        auto name = tryout->Objects().Names()->TryFind(TryoutGrassName);
        REQUIRE(name);
        CHECK(copy.layerName == name.Value());
    }

    // Tryout World 높이 질의가 편집 World와 같고 평면 식의 값이다(병합 높이가 x·y에 선형이라
    // 삼각형 보간도 같은 식이다).
    TerrainWorldSubsystem* editIndex = edit->GetSubsystem<TerrainWorldSubsystem>();
    TerrainWorldSubsystem* tryoutIndex = tryout->GetSubsystem<TerrainWorldSubsystem>();
    REQUIRE(editIndex != nullptr);
    REQUIRE(tryoutIndex != nullptr);
    for (const auto& sample : TryoutSamples) {
        const Optional<double> expected =
            editIndex->SampleHeightAt(TryoutGuid(), sample[0], sample[1]);
        const Optional<double> actual =
            tryoutIndex->SampleHeightAt(TryoutGuid(), sample[0], sample[1]);
        REQUIRE(expected.HasValue());
        REQUIRE(actual.HasValue());
        CHECK(*actual == *expected);
        const double analytic =
            (sample[0] * TryoutSlopeX + sample[1] * TryoutSlopeY) * TerrainHeightCodec::HeightScale;
        CHECK(math::Abs(*actual - analytic) <= TryoutHeightTolerance);

        // 충돌도 같은 면이다(Tryout World의 짝이 복제한 데이터로 body를 만들었다).
        const Optional<double> editHit = TryoutTraceDown(*edit, sample[0], sample[1]);
        const Optional<double> tryoutHit = TryoutTraceDown(*tryout, sample[0], sample[1]);
        REQUIRE(editHit.HasValue());
        REQUIRE(tryoutHit.HasValue());
        CHECK(*tryoutHit == *editHit);
        CHECK(math::Abs(*tryoutHit - analytic) <= TryoutHitTolerance);
    }

    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(tryout->Shutdown());
    REQUIRE(edit->Shutdown());
}

} // namespace rocks::test::terrain_tryout_copy_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
