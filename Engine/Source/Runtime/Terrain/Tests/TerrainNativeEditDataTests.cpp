// 편집 소스 hook 짝 시험(Docs/Design/Terrain 2.3절 "구조 스냅샷·복제", 12.1절 "편집 소스 hook" —
// TN2f): TerrainComponent의 WriteNativeEditData·ReadNativeEditData와 블록 왕복.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainWorldTestSupport.h"
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>
#include <Object/NativeEditData.h>
#include <Platform/Fatal.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_native_edit_data_tests_file {

namespace {

// 가장 작은 component(7 quad × subsection 1 — 정점 64개)다.
constexpr int32 NativeQuads = 7;
// 크기 검사 시험의 다른 component 크기다.
constexpr int32 NativeOtherQuads = 15;
// 시험 지형 GUID 값이다.
constexpr uint64 NativeTerrainGuidHigh = 0x4e41544956455445ull;
// 편집 소스 값을 다르게 만드는 씨앗이다.
constexpr uint16 NativeFirstSeed = 1;
constexpr uint16 NativeSecondSeed = 3;
// weight 값을 정점마다 바꾸는 곱이다.
constexpr uint32 NativeWeightStep = 3;
// layer 높이를 병합 높이와 다르게 두는 seed 곱이다.
constexpr uint16 NativeLayerSeedFactor = 2;
// edit layer GUID·칠 layer id의 high 값이다(low는 seed).
constexpr uint64 NativeLayerGuidHigh = 1;
constexpr uint64 NativePaintLayerHigh = 2;
// 시험마다 다른 지형 GUID low 값이다.
constexpr uint64 NativeHookTerrain = 1;
constexpr uint64 NativeFailureTerrain = 2;
constexpr uint64 NativeSourceTerrain = 3;
constexpr uint64 NativeTargetTerrain = 4;
constexpr uint64 NativeWriteFailureTerrain = 5;
constexpr uint64 NativePendingTerrain = 6;
// 질의로 보는 정점(첫 component만 가진 정점 — 병합 높이 번호 0)이다.
constexpr IntVec2 NativeQueryVertex{0, 0};
// byte 형식 헤더 자리(2.3절 — 마커 4·판 2)와 잘림 시험이 남기는 byte 수다.
constexpr usize NativeVersionOffset = 4;
constexpr usize NativeTruncatedSize = 10;
// 마커 첫 byte를 바꾼 값이다("T" 아님).
constexpr uint8 NativeBrokenMagic = 0x00;
// 칸 두 개(첫 칸은 편집 소스 있음, 둘째 칸은 없음)다.
constexpr IntVec2 NativeBases[] = {{0, 0}, {NativeQuads, 0}};
constexpr usize NativeWithData = 0;
constexpr usize NativeWithoutData = 1;
constexpr NativeEditDataPurpose NativePurposes[] = {
    NativeEditDataPurpose::Undo, NativeEditDataPurpose::Tryout, NativeEditDataPurpose::Duplicate};

Guid NativeGuid(uint64 high, uint64 low) noexcept {
    Guid value;
    value.high = high;
    value.low = low;
    return value;
}

// 병합 높이·layer 높이·layer weight가 seed마다 다른 편집 소스이다.
TerrainComponentEditData NativeSampleEditData(uint16 seed) noexcept {
    auto created = TerrainComponentEditData::TryCreate(NativeQuads);
    if (!created) {
        platform::Fatal("Terrain native test edit data could not be created");
    }

    TerrainComponentEditData data = Move(created.Value());
    const usize vertices = data.VertexCount();
    for (usize index = 0; index < vertices; ++index) {
        data.merged.heights[index] =
            static_cast<uint16>(TerrainHeightCodec::DefaultHeight + seed + index);
    }

    auto layer = data.TryAddLayer(NativeGuid(NativeLayerGuidHigh, seed));
    if (!layer) {
        platform::Fatal("Terrain native test layer could not be added");
    }

    for (usize index = 0; index < vertices; ++index) {
        layer.Value()->heights[index] = static_cast<uint16>(TerrainHeightCodec::DefaultHeight +
                                                            NativeLayerSeedFactor * seed + index);
    }

    auto weights =
        layer.Value()->TryAddWeights(AssetId{NativeGuid(NativePaintLayerHigh, seed)}, vertices);
    if (!weights) {
        platform::Fatal("Terrain native test weights could not be added");
    }

    for (usize index = 0; index < vertices; ++index) {
        weights.Value()->weights[index] = static_cast<uint8>(index * NativeWeightStep + seed);
    }

    return data;
}

Array<uint8> NativeFormatBytes(const TerrainComponentEditData& data,
                               const TerrainEditDataOwner& owner = {}) noexcept {
    Array<uint8> bytes(TerrainAllocator());
    if (!TerrainEditDataFormat::TryWrite(data, bytes, TerrainMergeKind::None, owner)) {
        platform::Fatal("Terrain native test bytes could not be written");
    }

    return bytes;
}

bool NativeSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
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

// 칸마다 component를 단 Terrain을 spawn한다. 첫 칸에만 seed의 편집 소스를 넣는다.
Result<ObjectHandle> NativeSpawn(World& world, const Guid& guid, uint16 seed,
                                 Array<ObjectHandle>& components) noexcept {
    using SpawnResult = Result<ObjectHandle>;
    auto spawned = world.SpawnActorDeferred<Terrain>();
    if (!spawned) {
        return SpawnResult::Failure(spawned.Error());
    }

    const ObjectHandle actor = spawned.Value();
    auto sized = world.With<TerrainProxy>(actor, [&](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = guid;
        proxy.componentSizeQuads = NativeQuads;
        proxy.subsectionSizeQuads = NativeQuads;
        proxy.numSubsections = 1;
    });
    if (!sized) {
        return SpawnResult::Failure(sized.Error());
    }

    for (usize slot = 0; slot < sizeof(NativeBases) / sizeof(NativeBases[0]); ++slot) {
        auto added = world.AddComponent<TerrainComponent>(actor);
        if (!added) {
            return SpawnResult::Failure(added.Error());
        }

        auto set =
            world.With<TerrainComponent>(added.Value(), [&](TerrainComponent& value) noexcept {
                value.sectionBase = NativeBases[slot];
                value.componentSizeQuads = NativeQuads;
                value.subsectionSizeQuads = NativeQuads;
                value.numSubsections = 1;
                if (slot == NativeWithData) {
                    if (auto data = value.SetEditData(NativeSampleEditData(seed)); !data) {
                        return data;
                    }
                }

                // 등록이 맞출 자리에 미리 둔다(맞춤 Warning 없이).
                return value.SetRelativeTransform(
                    Transform(Quatd::Identity(),
                              TerrainComponent::ExpectedRelativeLocation(NativeBases[slot], {}),
                              Vec3d::One()));
            });
        if (!set) {
            return SpawnResult::Failure(set.Error());
        }

        if (auto pushed = components.TryPushBack(added.Value()); !pushed) {
            return SpawnResult::Failure(pushed.Error());
        }
    }

    if (auto finished = world.FinishSpawning(actor); !finished) {
        return SpawnResult::Failure(finished.Error());
    }

    return SpawnResult::Success(actor);
}

// write hook이 붙인 byte다(실패면 false).
bool NativeWrite(World& world, ObjectHandle component, NativeEditDataPurpose purpose,
                 Array<uint8>& out) noexcept {
    out.Clear();
    auto written = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        NativeEditDataWriter writer(out, purpose);
        return value.WriteNativeEditData(writer).IsOk();
    });
    return written.IsOk() && written.Value();
}

// write hook의 결과 오류다(성공이면 None). out은 먼저 비운다.
ErrorCode NativeWriteError(World& world, ObjectHandle component, Array<uint8>& out) noexcept {
    out.Clear();
    auto written = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        NativeEditDataWriter writer(out, NativeEditDataPurpose::Undo);
        auto result = value.WriteNativeEditData(writer);
        return result ? ErrorCode::None : result.Error();
    });
    return written ? written.Value() : written.Error();
}

// 병합 높이 seed의 정점 0 로컬 높이다(NativeSampleEditData 규칙).
float NativeSeedHeight(uint16 seed) noexcept {
    return TerrainHeightCodec::ToLocalHeight(
        static_cast<uint16>(TerrainHeightCodec::DefaultHeight + seed));
}

// read hook의 결과 오류다(성공이면 None).
ErrorCode NativeRead(World& world, ObjectHandle component, Span<const uint8> bytes,
                     NativeEditDataPurpose purpose) noexcept {
    auto read = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        NativeEditDataReader reader(bytes, purpose);
        auto result = value.ReadNativeEditData(reader);
        return result ? ErrorCode::None : result.Error();
    });
    return read ? read.Value() : read.Error();
}

// component 편집 소스의 byte 형식이다(없으면 빈 배열). 빌리지 못하면 false.
bool NativeCurrentBytes(World& world, ObjectHandle component, Array<uint8>& out) noexcept {
    out.Clear();
    auto current = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        const TerrainComponentEditData* data = value.EditData();
        return data == nullptr || TerrainEditDataFormat::TryWrite(*data, out).IsOk();
    });
    return current.IsOk() && current.Value();
}

bool NativeHasData(World& world, ObjectHandle component) noexcept {
    auto has = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.EditData() != nullptr; });
    return has.IsOk() && has.Value();
}

} // namespace

TEST(Terrain_NativeEditDataHookRoundTrip) {
    TerrainTestLogs logs;
    TerrainTestWorld env;
    REQUIRE(env.Ready());
    World& world = *env.world;
    Array<ObjectHandle> components(env.allocator);
    REQUIRE(NativeSpawn(world, NativeGuid(NativeTerrainGuidHigh, NativeHookTerrain),
                        NativeFirstSeed, components));
    const Array<uint8> expected = NativeFormatBytes(NativeSampleEditData(NativeFirstSeed));

    // 용도와 관계없이 2.3절 byte 형식 그대로이고 앞에 주인이 있다.
    TerrainEditDataOwner owner;
    owner.terrainGuid = NativeGuid(NativeTerrainGuidHigh, NativeHookTerrain);
    owner.sectionBase = NativeBases[NativeWithData];
    const Array<uint8> owned = NativeFormatBytes(NativeSampleEditData(NativeFirstSeed), owner);
    Array<uint8> bytes(env.allocator);
    for (const NativeEditDataPurpose purpose : NativePurposes) {
        REQUIRE(NativeWrite(world, components[NativeWithData], purpose, bytes));
        CHECK(NativeSameBytes(bytes.View(), owned.View()));
    }

    // 주인은 읽은 component의 값을 바꾸지 않고, 다시 적으면 그 component의 것이다.
    REQUIRE(NativeRead(world, components[NativeWithoutData], owned.View(),
                       NativeEditDataPurpose::Duplicate) == ErrorCode::None);
    REQUIRE(
        NativeWrite(world, components[NativeWithoutData], NativeEditDataPurpose::LevelSave, bytes));
    auto rewritten = TerrainEditDataFormat::TryReadHeader(bytes.View());
    REQUIRE(rewritten);
    CHECK(rewritten.Value().owner.terrainGuid == owner.terrainGuid);
    CHECK(rewritten.Value().owner.sectionBase == NativeBases[NativeWithoutData]);
    REQUIRE(NativeRead(world, components[NativeWithoutData], Span<const uint8>(),
                       NativeEditDataPurpose::Undo) == ErrorCode::None);

    // 편집 소스가 없으면 아무것도 쓰지 않는다.
    REQUIRE(NativeWrite(world, components[NativeWithoutData], NativeEditDataPurpose::Undo, bytes));
    CHECK(bytes.IsEmpty());

    // 읽기는 같은 편집 소스를 만든다(용도마다 — 먼저 비운다).
    Array<uint8> current(env.allocator);
    for (const NativeEditDataPurpose purpose : NativePurposes) {
        REQUIRE(NativeRead(world, components[NativeWithoutData], Span<const uint8>(), purpose) ==
                ErrorCode::None);
        CHECK(!NativeHasData(world, components[NativeWithoutData]));
        CHECK(NativeRead(world, components[NativeWithoutData], expected.View(), purpose) ==
              ErrorCode::None);
        REQUIRE(NativeCurrentBytes(world, components[NativeWithoutData], current));
        CHECK(NativeSameBytes(current.View(), expected.View()));
    }

    // 등록된 component에 읽으면 World 질의 묶음이 새 편집 소스로 다시 만들어진다(2.7절 TN2c2b).
    TerrainWorldSubsystem* subsystem = env.Subsystem();
    REQUIRE(subsystem != nullptr);
    const Guid terrainGuid = NativeGuid(NativeTerrainGuidHigh, NativeHookTerrain);
    const Optional<float> before = subsystem->SampleHeight(terrainGuid, NativeQueryVertex);
    REQUIRE(before.HasValue());
    CHECK(*before == NativeSeedHeight(NativeFirstSeed));
    const Array<uint8> replaced = NativeFormatBytes(NativeSampleEditData(NativeSecondSeed));
    CHECK(NativeRead(world, components[NativeWithData], replaced.View(),
                     NativeEditDataPurpose::Undo) == ErrorCode::None);
    const Optional<float> after = subsystem->SampleHeight(terrainGuid, NativeQueryVertex);
    REQUIRE(after.HasValue());
    CHECK(*after == NativeSeedHeight(NativeSecondSeed));

    // 0 byte 읽기는 있던 편집 소스를 비운다(편집 소스 없음도 옮긴다).
    CHECK(NativeRead(world, components[NativeWithoutData], Span<const uint8>(),
                     NativeEditDataPurpose::Undo) == ErrorCode::None);
    CHECK(!NativeHasData(world, components[NativeWithoutData]));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

// World의 색인에 아직 없는 지형의 component도 주인을 적는다.
TEST(Terrain_NativeEditDataOwnerBeforeRegistration) {
    TerrainTestWorld env;
    REQUIRE(env.Ready());
    World& world = *env.world;
    const Guid terrainGuid = NativeGuid(NativeTerrainGuidHigh, NativeHookTerrain);
    auto actor = world.SpawnActorDeferred<Terrain>();
    REQUIRE(actor);
    REQUIRE(world.With<TerrainProxy>(
        actor.Value(), [&](TerrainProxy& proxy) noexcept { proxy.terrainGuid = terrainGuid; }));
    auto component = world.AddComponent<TerrainComponent>(actor.Value());
    REQUIRE(component);
    REQUIRE(world.With<TerrainComponent>(component.Value(), [&](TerrainComponent& value) noexcept {
        value.sectionBase = NativeBases[NativeWithData];
        value.componentSizeQuads = NativeQuads;
        return value.SetEditData(NativeSampleEditData(NativeFirstSeed));
    }));
    REQUIRE(env.Subsystem() != nullptr && env.Subsystem()->FindInfo(terrainGuid) == nullptr);
    Array<uint8> bytes(env.allocator);
    REQUIRE(NativeWrite(world, component.Value(), NativeEditDataPurpose::LevelSave, bytes));
    auto header = TerrainEditDataFormat::TryReadHeader(bytes.View());
    REQUIRE(header);
    CHECK(header.Value().owner.terrainGuid == terrainGuid);
    CHECK(header.Value().owner.sectionBase == NativeBases[NativeWithData]);
    CHECK(header.Value().componentSizeQuads == NativeQuads);
}

// 끝나지 않은 병합은 byte로 옮겨 가고, 읽은 쪽의 예약으로 되살아난다(5.4절 "남은 병합의 저장").
TEST(Terrain_NativeEditDataKeepsPendingMerge) {
    TerrainTestLogs logs;
    TerrainTestWorld env;
    REQUIRE(env.Ready());
    World& world = *env.world;
    const Guid terrainGuid = NativeGuid(NativeTerrainGuidHigh, NativePendingTerrain);
    Array<ObjectHandle> components(env.allocator);
    REQUIRE(NativeSpawn(world, terrainGuid, NativeFirstSeed, components));
    TerrainWorldSubsystem* subsystem = env.Subsystem();
    REQUIRE(subsystem != nullptr);
    const ObjectHandle source = components[NativeWithData];
    const ObjectHandle target = components[NativeWithoutData];
    const auto savedPending = [](Span<const uint8> bytes) noexcept {
        auto read = TerrainEditDataFormat::TryRead(bytes);
        CHECK(read);
        return read ? read.Value().merged.pending : TerrainMergeKind::None;
    };

    // component 예약과 지형 전체 예약을 합친 값이다.
    REQUIRE(subsystem->RequestMerge(terrainGuid, source, TerrainMergeKind::Heightmap));
    REQUIRE(subsystem->RequestFullMerge(terrainGuid, TerrainMergeKind::Collision));
    Array<uint8> bytes(env.allocator);
    REQUIRE(NativeWrite(world, source, NativeEditDataPurpose::LevelSave, bytes));
    constexpr TerrainMergeKind Expected = TerrainMergeKind::Heightmap | TerrainMergeKind::Collision;
    CHECK(savedPending(bytes.View()) == Expected);

    // 쓰기는 예약을 비우지 않는다. 비우면 다음 byte에는 없다.
    TerrainMergeBatch batch;
    REQUIRE(subsystem->TakeMergeRequests(terrainGuid, batch));
    CHECK(batch.full == TerrainMergeKind::Collision && batch.components.Size() == 1);
    Array<uint8> clean(env.allocator);
    REQUIRE(NativeWrite(world, source, NativeEditDataPurpose::LevelSave, clean));
    CHECK(savedPending(clean.View()) == TerrainMergeKind::None);

    // 등록된 component가 읽으면 그 component의 예약이 되고 값은 None으로 돌아간다.
    CHECK(!subsystem->HasMergeRequests(terrainGuid));
    REQUIRE(subsystem->ClearModifiedProxies(terrainGuid));
    const uint64 restored = subsystem->RestoredMergeSerial();
    REQUIRE(NativeRead(world, target, bytes.View(), NativeEditDataPurpose::LevelSave) ==
            ErrorCode::None);
    // 에디터가 알아채고, 병합한 결과가 저장된다.
    CHECK(subsystem->RestoredMergeSerial() == restored + 1);
    CHECK(subsystem->FindInfo(terrainGuid)->ModifiedProxyCount() == 1);
    CHECK(world.With<TerrainComponent>(target, [](TerrainComponent& value) noexcept {
        CHECK(value.EditData()->merged.pending == TerrainMergeKind::None);
    }));
    REQUIRE(subsystem->TakeMergeRequests(terrainGuid, batch));
    REQUIRE(batch.components.Size() == 1);
    CHECK(batch.full == TerrainMergeKind::None && batch.components[0].component == target &&
          batch.components[0].kind == Expected);
    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
}

TEST(Terrain_NativeEditDataReadFailuresLeaveNoData) {
    TerrainTestLogs logs;
    TerrainTestWorld env;
    REQUIRE(env.Ready());
    World& world = *env.world;
    Array<ObjectHandle> components(env.allocator);
    REQUIRE(NativeSpawn(world, NativeGuid(NativeTerrainGuidHigh, NativeFailureTerrain),
                        NativeFirstSeed, components));
    const ObjectHandle component = components[NativeWithData];
    const Array<uint8> expected = NativeFormatBytes(NativeSampleEditData(NativeSecondSeed));

    // 마커가 다르면 손상이고 편집 소스를 비운다.
    Array<uint8> broken(env.allocator);
    REQUIRE(broken.TryAppend(expected.View()));
    broken[0] = NativeBrokenMagic;
    CHECK(NativeHasData(world, component));
    CHECK(NativeRead(world, component, broken.View(), NativeEditDataPurpose::Undo) ==
          ErrorCode::CorruptData);
    CHECK(!NativeHasData(world, component));

    // 이 코드보다 새 판은 Unsupported다.
    REQUIRE(NativeRead(world, component, expected.View(), NativeEditDataPurpose::Undo) ==
            ErrorCode::None);
    broken.Clear();
    REQUIRE(broken.TryAppend(expected.View()));
    broken[NativeVersionOffset] = static_cast<uint8>(TerrainEditDataFormat::Version + 1);
    CHECK(NativeRead(world, component, broken.View(), NativeEditDataPurpose::Tryout) ==
          ErrorCode::Unsupported);
    CHECK(!NativeHasData(world, component));

    // 잘린 byte는 손상이다.
    REQUIRE(NativeRead(world, component, expected.View(), NativeEditDataPurpose::Undo) ==
            ErrorCode::None);
    CHECK(NativeRead(world, component, Span<const uint8>(expected.Data(), NativeTruncatedSize),
                     NativeEditDataPurpose::Duplicate) == ErrorCode::CorruptData);
    CHECK(!NativeHasData(world, component));

    // 크기가 이 component와 다른 편집 소스는 InvalidArgument다(SetEditData 규칙).
    REQUIRE(NativeRead(world, component, expected.View(), NativeEditDataPurpose::Undo) ==
            ErrorCode::None);
    auto other = TerrainComponentEditData::TryCreate(NativeOtherQuads);
    REQUIRE(other);
    const Array<uint8> otherBytes = NativeFormatBytes(other.Value());
    CHECK(NativeRead(world, component, otherBytes.View(), NativeEditDataPurpose::Undo) ==
          ErrorCode::InvalidArgument);
    CHECK(!NativeHasData(world, component));
    // 로그는 부르는 쪽(ApplyNativeEditData)이 남긴다.
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

TEST(Terrain_NativeEditDataWriteFailurePassesTheError) {
    TerrainTestLogs logs;
    TerrainTestWorld env;
    REQUIRE(env.Ready());
    World& world = *env.world;
    Array<ObjectHandle> components(env.allocator);
    REQUIRE(NativeSpawn(world, NativeGuid(NativeTerrainGuidHigh, NativeWriteFailureTerrain),
                        NativeFirstSeed, components));
    const ObjectHandle component = components[NativeWithData];

    // Validate를 지나지 못하는 편집 소스(병합 높이 길이가 정점 수가 아님)은 0 byte로 바뀌지 않고
    // TryWrite의 오류다 — 스냅샷이 편집 소스를 조용히 잃지 않는다.
    REQUIRE(world.With<TerrainComponent>(component, [](TerrainComponent& value) noexcept {
        return value.EditData()->merged.heights.TryResize(1);
    }));
    Array<uint8> bytes(env.allocator);
    CHECK(NativeWriteError(world, component, bytes) == ErrorCode::InvalidArgument);
    CHECK(bytes.IsEmpty());

    // 블록 쓰기도 그 오류로 실패하고 아무것도 붙이지 않는다.
    Array<uint8> block(env.allocator);
    auto appended = AppendNativeEditData(world.Objects(), world.Access(),
                                         Span<const ObjectHandle>(&component, 1), block);
    CHECK(appended.Error() == ErrorCode::InvalidArgument);
    CHECK(block.IsEmpty());
    CHECK(logs.Warnings() == 0);
}

TEST(Terrain_NativeEditDataBlockRoundTrip) {
    TerrainTestLogs logs;
    TerrainTestWorld env;
    REQUIRE(env.Ready());
    World& world = *env.world;
    Array<ObjectHandle> first(env.allocator);
    Array<ObjectHandle> second(env.allocator);
    auto actor = NativeSpawn(world, NativeGuid(NativeTerrainGuidHigh, NativeSourceTerrain),
                             NativeFirstSeed, first);
    REQUIRE(actor);
    REQUIRE(NativeSpawn(world, NativeGuid(NativeTerrainGuidHigh, NativeTargetTerrain),
                        NativeSecondSeed, second));

    // 형의 hook 판정: component와 Actor 모두 있다(Actor는 Tryout 복제의 렌더 자료 — 3.10.3절).
    auto hooked = HasNativeEditData(world.Objects(), world.Access(), first[NativeWithData]);
    REQUIRE(hooked);
    CHECK(hooked.Value());
    auto actorHooked = HasNativeEditData(world.Objects(), world.Access(), actor.Value());
    REQUIRE(actorHooked);
    CHECK(actorHooked.Value());

    // 첫 지형의 두 component(편집 소스 있음·없음)를 블록으로 써서 둘째 지형의 두 component(없음·
    // 있음 — 순서를 바꿔)에 읽는다.
    const ObjectHandle sources[] = {first[NativeWithData], first[NativeWithoutData]};
    const ObjectHandle targets[] = {second[NativeWithoutData], second[NativeWithData]};
    const Array<uint8> expected = NativeFormatBytes(NativeSampleEditData(NativeFirstSeed));
    Array<uint8> current(env.allocator);
    for (const NativeEditDataPurpose purpose : NativePurposes) {
        Array<uint8> block(env.allocator);
        REQUIRE(AppendNativeEditData(world.Objects(), world.Access(),
                                     Span<const ObjectHandle>(sources), block, purpose));
        CHECK(!block.IsEmpty());
        REQUIRE(ApplyNativeEditData(world.Objects(), world.Access(),
                                    Span<const ObjectHandle>(targets), block.View(), purpose));
        REQUIRE(NativeCurrentBytes(world, targets[0], current));
        CHECK(NativeSameBytes(current.View(), expected.View()));
        CHECK(!NativeHasData(world, targets[1]));
        // 다음 용도를 위해 둘째 지형을 처음 상태로 둔다.
        REQUIRE(NativeRead(world, targets[0], Span<const uint8>(), purpose) == ErrorCode::None);
        const Array<uint8> restored = NativeFormatBytes(NativeSampleEditData(NativeSecondSeed));
        REQUIRE(NativeRead(world, targets[1], restored.View(), purpose) == ErrorCode::None);
    }

    CHECK(logs.Errors() == 0);
}

} // namespace rocks::test::terrain_native_edit_data_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
