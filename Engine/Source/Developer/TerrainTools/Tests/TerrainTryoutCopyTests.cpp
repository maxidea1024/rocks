// Tryout World 복제의 편집 원천 시험(Docs/Design/Terrain 2.3절 "구조 스냅샷·복제", 12.1절 "편집
// 원천 hook" — TN2f): 편집 World 레벨의 지형을 다른 타입 Registry의 Tryout World에 복제하면
// component 편집 원천 byte가 같고 Tryout World 높이 질의가 편집 World와 같은 값을 준다(RocksStrata
// 40.8절 NP2 — 본문 옆 native 블록, 등록 전 읽기).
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
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Object/ModuleRegistration.h>
#include <Platform/Fatal.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/World.h>

namespace rocks::test::terrain_tryout_copy_tests_file {

namespace {

// 가장 작은 component(7 quad × subsection 1 — 정점 8 × 8)다.
constexpr int32 TryoutQuads = 7;
constexpr int32 TryoutSide = TryoutQuads + 1;
// 시험 지형 GUID 값이다.
constexpr uint64 TryoutGuidHigh = 0x5452594f55544552ull;
constexpr uint64 TryoutGuidLow = 1;
// 칸 둘이다(편집 원천 둘 다 있음).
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

// 지형 색인 subsystem을 넣은 World다(초기화까지 — 실패면 빈 포인터).
UniquePtr<World> TryoutMakeWorld(TryoutTerrainTypes& set, WorldKind kind, uint64 salt,
                                 const WorldSubsystemType& subsystem) noexcept {
    WorldDesc desc;
    desc.name = kind == WorldKind::Tryout ? "TerrainTryout" : "TerrainEdit";
    desc.kind = kind;
    desc.context = {TryoutContextHigh, salt};
    desc.timeStep = {TryoutFixedStep, TryoutMaxStep, TryoutMaxSubsteps};
    desc.subsystems = Span<const WorldSubsystemType>(&subsystem, 1);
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

    return data;
}

// level에 칸마다 편집 원천을 가진 component를 단 지형을 둔다.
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

                // 등록이 맞출 자리에 미리 둔다(맞춤 Warning 없이).
                return value.SetRelativeTransform(
                    Transform(Quatd::Identity(),
                              TerrainComponent::ExpectedRelativeLocation(base, {}), Vec3d::One()));
            });
        if (!set || !components.TryPushBack(added.Value())) {
            return false;
        }
    }

    return edit.FinishSpawning(actor).IsOk();
}

// 지형 색인에서 칸 key의 component 편집 원천 byte(2.3절 형식)다. 없으면 false.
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
    const WorldSubsystemType editSubsystem = TerrainWorldSubsystem::Type();
    const WorldSubsystemType tryoutSubsystem = TerrainWorldSubsystem::Type();

    UniquePtr<World> edit =
        TryoutMakeWorld(editTypes, WorldKind::Editor, TryoutEditSalt, editSubsystem);
    REQUIRE(edit.Get() != nullptr);
    ObjectHandle level{};
    Array<ObjectHandle> components(editTypes.allocator);
    REQUIRE(TryoutBuildLevel(*edit, level, components));

    REQUIRE(SyncLevelsForTryout(*edit));
    TryoutLevelBody body(editTypes.allocator);
    REQUIRE(EncodeLevelForTryout(editTypes.allocator, *edit, level, nullptr, body));
    // native 노드는 편집 원천 hook이 있는 component 둘이다(Actor·edit layer는 hook이 없다).
    CHECK(body.nativeNodes.Size() == sizeof(TryoutBases) / sizeof(TryoutBases[0]));
    CHECK(!body.nativeData.IsEmpty());

    UniquePtr<World> tryout =
        TryoutMakeWorld(tryoutTypes, WorldKind::Tryout, TryoutCopySalt, tryoutSubsystem);
    REQUIRE(tryout.Get() != nullptr);
    auto adopted = AdoptTryoutLevel(tryoutTypes.allocator, *tryout, body, nullptr, nullptr);
    REQUIRE(adopted);
    CHECK(adopted.Value().nativeDataError == ErrorCode::None);
    CHECK(adopted.Value().nativeDataNodes == sizeof(TryoutBases) / sizeof(TryoutBases[0]));

    // 편집 원천 byte가 칸마다 같다(색인에 든 component가 복제한 편집 원천을 갖는다).
    Array<uint8> original(editTypes.allocator);
    Array<uint8> copied(tryoutTypes.allocator);
    for (const IntVec2 base : TryoutBases) {
        const IntVec2 key{base.x / TryoutQuads, base.y / TryoutQuads};
        REQUIRE(TryoutComponentBytes(*edit, key, original));
        REQUIRE(TryoutComponentBytes(*tryout, key, copied));
        CHECK(TryoutSameBytes(original.View(), copied.View()));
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
    }

    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(tryout->Shutdown());
    REQUIRE(edit->Shutdown());
}

} // namespace rocks::test::terrain_tryout_copy_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
