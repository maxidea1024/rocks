// 지형 충돌 component 시험이다(Docs/Design/Terrain 4.6절 TN3a·12.1절 "충돌"): 데이터 규칙과 같음
// 비교, 편집 원천 형식 왕복·손상·새 판, 생성 기본(UE 생성자 대조), 충돌 칸 표 등록·거부, body가
// 높이·구멍·칸 재질을 따름(ray·sweep·overlap), 단순·복잡 원소의 질의 표지, ReplaceHeightfield
// 반영과 원소 구성 변경 재생성, 거울 scale, override가 칸 재질을 바꾸지 않음, hook 왕복·손상·새 판,
// 주인 충돌 값 넣기(등록 때·편집 뒤).
#include <Base/Compiler.h>
#include <Collision/BodyMaterial.h>
#include <Collision/CollisionShape.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Object/AssetId.h>
#include <Object/EditObjects.h>
#include <Object/NativeEditData.h>
#include <Object/PropertyPath.h>
#include <Object/SoftObjectRef.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainCollisionDataFormat.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_collision_tests_file {

namespace {

// 지형 component 한 변 quad 수다(subsection 7 하나).
constexpr int32 CollisionQuads = 7;
// 지형 root scale이다(quad 하나 = 1 m — 높이도 같은 배율).
constexpr double CollisionRootScale = 100.0;
// 로컬 높이 1(quad)의 표본 값이다(2.1절 — 1/128 단위).
constexpr int32 CollisionUnitsPerQuad = 128;
constexpr uint64 CollisionGuidHigh = 0x434f4c4c4953494full;
constexpr uint64 CollisionMaterialHigh = 0x504859534d41544cull;
constexpr AssetId CollisionMaterialA{Guid{CollisionMaterialHigh, 1}};
constexpr AssetId CollisionMaterialB{Guid{CollisionMaterialHigh, 2}};
constexpr AssetId CollisionMaterialC{Guid{CollisionMaterialHigh, 3}};
constexpr AssetId CollisionOverrideMaterial{Guid{CollisionMaterialHigh, 4}};
constexpr AssetId CollisionLayerInfo{Guid{CollisionMaterialHigh, 5}};
// 구멍 칸과 재질 B 칸이다(나머지 칸은 재질 A).
constexpr int32 CollisionHoleX = 3;
constexpr int32 CollisionHoleY = 4;
constexpr int32 CollisionOtherX = 5;
constexpr int32 CollisionOtherY = 1;
// 재질 B의 마찰이다(재질 A는 기본값 — 둘을 값으로도 구별한다).
constexpr double CollisionOtherFriction = 0.2;
// 단순 원소 높이다(로컬 quad — 경사 꼭대기 7보다 높다).
constexpr int32 CollisionSimpleLift = 20;
constexpr double CollisionTraceTop = 5000.0;
// Jolt float 접점과 double 기대값의 허용 오차다(cm).
constexpr double CollisionHitTolerance = 0.05;
constexpr double CollisionProbeRadius = 10.0;
constexpr double CollisionTickSeconds = 1.0 / 60.0;
// 형식의 표지 byte 위치다(표지 4 + 판 2 + 예약 2, 크기 셋 12, 상자 48, layer 수 4 — layer 0개).
constexpr usize CollisionFormatVersionOffset = 4;
constexpr usize CollisionFormatReservedOffset = 6;
constexpr usize CollisionFormatFlagsOffset = 72;
constexpr uint8 CollisionFormatUnknownFlag = 0x80;
// 크기 셋 첫 값(collisionSizeQuads, u32)과 상자 min.x(f64)의 위치다.
constexpr usize CollisionFormatSizeOffset = 8;
constexpr usize CollisionFormatBoxOffset = 20;
// 재질 한 칸 byte 수(f64 다섯·u8 셋·guid 16)와 재질 수(u32) byte 수다.
constexpr usize CollisionFormatMaterialBytes = 59;
constexpr usize CollisionFormatCountBytes = 4;
// 재질 뒤에 오는 값이다: 머티리얼 출력의 물리 머티리얼 수(u32)와 충돌 map의 해시.
constexpr usize CollisionFormatOutputBytes = CollisionFormatCountBytes + ContentHash::Bytes;
// 재질 한 칸에서 마찰 결합 byte의 위치다(f64 다섯 뒤).
constexpr usize CollisionFormatCombineOffset = 40;
constexpr uint8 CollisionFormatUnknownCombine = 0xff;
// 물리 heightfield 상한을 넘는 크기다(표본 4097).
constexpr uint32 CollisionFormatOversize = 4096;
// f64 quiet NaN의 little endian byte다.
constexpr uint8 CollisionFormatNaN[] = {0, 0, 0, 0, 0, 0, 0xf8, 0x7f};
// 재질 칸 번호 범위 밖 값이다(재질 표 2칸).
constexpr uint8 CollisionOutOfRangeCell = 9;
constexpr usize CollisionComplexCells = static_cast<usize>(CollisionQuads) * CollisionQuads;

constexpr Guid CollisionGuid(uint64 low) noexcept {
    return Guid{CollisionGuidHigh, low};
}

const QueryFilter CollisionStaticBodies =
    QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));

// 경사 데이터다: 정점 (x, y)의 로컬 높이는 x + lift quad이고, 칸은 재질 first(번호 0)이며 구멍 칸은
// 255, 재질 B 칸은 번호 1이다. cachedLocalBox는 (0, 0, −1)–(7, 7, 8)이다.
TerrainCollisionData CollisionRampData(Allocator& allocator, int32 lift = 0,
                                       AssetId first = CollisionMaterialA) noexcept {
    TerrainCollisionData data(allocator);
    data.collisionSizeQuads = CollisionQuads;
    data.collisionScale = 1.0f;
    data.cachedLocalBox =
        Box<double>(Vec3d(0.0, 0.0, -1.0), Vec3d(CollisionQuads, CollisionQuads, 8.0));
    for (int32 y = 0; y <= CollisionQuads; ++y) {
        for (int32 x = 0; x <= CollisionQuads; ++x) {
            (void)data.heights.TryPushBack(
                static_cast<uint16>(HeightfieldZeroHeight + (x + lift) * CollisionUnitsPerQuad));
        }
    }

    for (int32 y = 0; y < CollisionQuads; ++y) {
        for (int32 x = 0; x < CollisionQuads; ++x) {
            uint8 cell = 0;
            if (x == CollisionHoleX && y == CollisionHoleY) {
                cell = HeightfieldHoleMaterial;
            } else if (x == CollisionOtherX && y == CollisionOtherY) {
                cell = 1;
            }

            (void)data.cellMaterials.TryPushBack(cell);
        }
    }

    BodyMaterial base;
    base.source = first;
    BodyMaterial other;
    other.friction = CollisionOtherFriction;
    other.source = CollisionMaterialB;
    (void)data.materials.TryPushBack(base);
    (void)data.materials.TryPushBack(other);
    return data;
}

// data에 한 칸 단순 원소(높이 CollisionSimpleLift quad, 재질 C — 번호 2)를 더한다.
void CollisionAddSimple(TerrainCollisionData& data) noexcept {
    data.simpleCollisionSizeQuads = 1;
    for (int32 vertex = 0; vertex < 4; ++vertex) {
        (void)data.simpleHeights.TryPushBack(static_cast<uint16>(
            HeightfieldZeroHeight + CollisionSimpleLift * CollisionUnitsPerQuad));
    }

    (void)data.cellMaterials.TryPushBack(2);
    BodyMaterial simple;
    simple.source = CollisionMaterialC;
    (void)data.materials.TryPushBack(simple);
}

// 지형 proxy(주인 Terrain, 크기 7)를 root에 놓고 bases마다 충돌 component를 맞는 자리에 더한다.
// 데이터는 넣지 않는다.
Result<ObjectHandle> CollisionSpawn(World& world, uint64 guidLow, const Transform& root,
                                    Span<const IntVec2> bases,
                                    Array<ObjectHandle>& components) noexcept {
    auto spawned = world.SpawnActorDeferred<Terrain>();
    if (!spawned) {
        return spawned;
    }

    const ObjectHandle actor = spawned.Value();
    auto rootHandle = world.With<TerrainProxy>(actor, [&](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = CollisionGuid(guidLow);
        proxy.componentSizeQuads = CollisionQuads;
        proxy.subsectionSizeQuads = CollisionQuads;
        proxy.numSubsections = 1;
        return proxy.SceneRootHandle();
    });
    if (!rootHandle) {
        return Result<ObjectHandle>::Failure(rootHandle.Error());
    }

    if (auto placed = world.With<SceneComponent>(
            rootHandle.Value(),
            [&](SceneComponent& scene) noexcept { return scene.SetRelativeTransform(root); });
        !placed) {
        return Result<ObjectHandle>::Failure(placed.Error());
    }

    for (const IntVec2 base : bases) {
        auto added = world.AddComponent<TerrainCollisionComponent>(actor);
        if (!added) {
            return added;
        }

        auto set = world.With<TerrainCollisionComponent>(
            added.Value(), [&](TerrainCollisionComponent& value) noexcept {
                value.sectionBase = base;
                return value.SetRelativeTransform(Transform(
                    Quatd::Identity(),
                    TerrainComponent::ExpectedRelativeLocation(base, IntVec2{0, 0}), Vec3d::One()));
            });
        if (!set) {
            return Result<ObjectHandle>::Failure(set.Error());
        }

        if (!components.TryPushBack(added.Value())) {
            return Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto finished = world.FinishSpawning(actor); !finished) {
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    return Result<ObjectHandle>::Success(actor);
}

// root scale (xSign × 100, 100, 100)인 지형 하나와 충돌 component 하나다.
Result<ObjectHandle> CollisionSpawnOne(World& world, uint64 guidLow, double xSign,
                                       ObjectHandle& component) noexcept {
    Array<ObjectHandle> components(world.Objects().ObjectAllocator());
    const IntVec2 bases[] = {IntVec2{0, 0}};
    auto spawned = CollisionSpawn(
        world, guidLow,
        Transform(Quatd::Identity(), Vec3d::Zero(),
                  Vec3d(xSign * CollisionRootScale, CollisionRootScale, CollisionRootScale)),
        Span<const IntVec2>(bases), components);
    if (spawned && components.Size() == 1) {
        component = components[0];
    }

    return spawned;
}

ErrorCode CollisionSetData(World& world, ObjectHandle component,
                           TerrainCollisionData&& data) noexcept {
    auto set = world.With<TerrainCollisionComponent>(
        component, [&](TerrainCollisionComponent& value) noexcept {
            return value.SetCollisionData(Move(data));
        });
    return set ? ErrorCode::None : set.Error();
}

PhysicsBodyHandle CollisionBody(World& world, ObjectHandle component) noexcept {
    auto body = world.With<TerrainCollisionComponent>(
        component, [](TerrainCollisionComponent& value) noexcept { return value.BodyHandle(); });
    return body ? body.Value() : PhysicsBodyHandle{};
}

// 위에서 아래로 쏜 ray의 결과다.
struct CollisionProbe {
    bool hit = false;
    double z = 0.0;
    AssetId material{};
    ObjectHandle component;
};

CollisionProbe CollisionTraceDown(const World& world, double x, double y,
                                  bool traceComplex = true) noexcept {
    QueryParams params;
    params.traceComplex = traceComplex;
    params.returnPhysicalMaterial = true;
    HitResult hit;
    CollisionProbe probe;
    probe.hit = LineTraceFirst(world, Vec3d(x, y, CollisionTraceTop),
                               Vec3d(x, y, -CollisionTraceTop), CollisionStaticBodies, params, hit);
    probe.z = hit.impactPoint.z;
    probe.material = hit.physicalMaterial;
    probe.component = hit.component;
    return probe;
}

// 칸 (x, y) 가운데의 world x·y다(root scale x 부호 xSign).
double CollisionCellX(int32 x, double xSign = 1.0) noexcept {
    return xSign * (static_cast<double>(x) + 0.5) * CollisionRootScale;
}

double CollisionCellY(int32 y) noexcept {
    return (static_cast<double>(y) + 0.5) * CollisionRootScale;
}

// 경사 데이터의 world 높이다(로컬 x quad + lift).
double CollisionRampZ(double localX, int32 lift = 0) noexcept {
    return (localX + static_cast<double>(lift)) * CollisionRootScale;
}

bool CollisionNear(double value, double expected) noexcept {
    return math::Abs(value - expected) <= CollisionHitTolerance;
}

} // namespace

// 데이터 규칙(4.6절 1)이다: 크기·scale·단순 크기·배열 길이·우세 layer 범위·layer id·칸 재질 범위·
// 재질 값. 같음 비교는 높이·재질·상자를 모두 본다.
TEST(Terrain_CollisionDataRules) {
    SystemAllocator allocator;
    {
        TerrainCollisionData data = CollisionRampData(allocator);
        CHECK(data.Validate());
        CHECK(data.ComplexCellCount() == CollisionComplexCells);
        CHECK(data.SimpleCellCount() == 0);
        CollisionAddSimple(data);
        CHECK(data.Validate());
        CHECK(data.SimpleCellCount() == 1);
    }

    const auto rejects = [&](auto&& change) noexcept {
        TerrainCollisionData data = CollisionRampData(allocator);
        change(data);
        return data.Validate().Error() == ErrorCode::InvalidArgument;
    };
    CHECK(rejects([](TerrainCollisionData& data) noexcept { data.collisionSizeQuads = 0; }));
    CHECK(rejects([](TerrainCollisionData& data) noexcept { data.collisionScale = 0.0f; }));
    CHECK(rejects([](TerrainCollisionData& data) noexcept { data.collisionScale = -1.0f; }));
    CHECK(rejects([](TerrainCollisionData& data) noexcept {
        data.simpleCollisionSizeQuads = CollisionQuads;
    }));
    // 단순 크기는 있는데 평면이 없다.
    CHECK(rejects([](TerrainCollisionData& data) noexcept { data.simpleCollisionSizeQuads = 1; }));
    CHECK(rejects([](TerrainCollisionData& data) noexcept { (void)data.heights.TryPopBack(); }));
    CHECK(rejects(
        [](TerrainCollisionData& data) noexcept { (void)data.cellMaterials.TryPopBack(); }));
    // 단순 크기 없이 단순 높이가 있다.
    CHECK(rejects([](TerrainCollisionData& data) noexcept {
        (void)data.simpleHeights.TryPushBack(static_cast<uint16>(HeightfieldZeroHeight));
    }));
    // 칸 재질이 표 밖이다(표 2칸).
    CHECK(rejects([](TerrainCollisionData& data) noexcept { data.cellMaterials[0] = 2; }));
    CHECK(rejects([](TerrainCollisionData& data) noexcept { data.materials.Clear(); }));
    CHECK(rejects([](TerrainCollisionData& data) noexcept { data.materials[1].friction = -1.0; }));
    // 우세 layer가 표 밖이다(layer 0개).
    CHECK(rejects([](TerrainCollisionData& data) noexcept {
        for (usize index = 0; index < data.heights.Size(); ++index) {
            (void)data.dominantLayers.TryPushBack(0);
        }
    }));
    // layer 표는 있는데 우세 layer가 비었다.
    CHECK(rejects([](TerrainCollisionData& data) noexcept {
        (void)data.componentLayerInfos.TryPushBack(CollisionLayerInfo);
    }));
    // layer id가 null이다.
    CHECK(rejects([](TerrainCollisionData& data) noexcept {
        (void)data.componentLayerInfos.TryPushBack(AssetId{});
        for (usize index = 0; index < data.heights.Size(); ++index) {
            (void)data.dominantLayers.TryPushBack(0);
        }
    }));
    // 상자가 유효하지 않다(NaN·min > max).
    CHECK(rejects([](TerrainCollisionData& data) noexcept {
        data.cachedLocalBox.min.x = platform::PlatformMath::QuietNaN<double>();
    }));
    CHECK(rejects([](TerrainCollisionData& data) noexcept {
        data.cachedLocalBox.min.z = data.cachedLocalBox.max.z + 1.0;
    }));
    // 상한: layer 255개(254까지)·재질 256칸(255까지).
    CHECK(rejects([](TerrainCollisionData& data) noexcept {
        for (usize index = 0; index <= TerrainCollisionMaxLayerInfos; ++index) {
            (void)data.componentLayerInfos.TryPushBack(CollisionLayerInfo);
        }

        for (usize index = 0; index < data.heights.Size(); ++index) {
            (void)data.dominantLayers.TryPushBack(0);
        }
    }));
    CHECK(rejects([](TerrainCollisionData& data) noexcept {
        while (data.materials.Size() <= TerrainCollisionMaxMaterials) {
            (void)data.materials.TryPushBack(BodyMaterial{});
        }
    }));
    {
        TerrainCollisionData data = CollisionRampData(allocator);
        while (data.materials.Size() < TerrainCollisionMaxMaterials) {
            REQUIRE(data.materials.TryPushBack(BodyMaterial{}));
        }

        CHECK(data.Validate());
    }

    // 우세 layer 평면 길이가 높이와 다르다.
    CHECK(rejects([](TerrainCollisionData& data) noexcept {
        (void)data.componentLayerInfos.TryPushBack(CollisionLayerInfo);
        (void)data.dominantLayers.TryPushBack(0);
    }));

    // 우세 layer 값은 표 번호 또는 255다.
    {
        TerrainCollisionData data = CollisionRampData(allocator);
        REQUIRE(data.componentLayerInfos.TryPushBack(CollisionLayerInfo));
        for (usize index = 0; index < data.heights.Size(); ++index) {
            REQUIRE(data.dominantLayers.TryPushBack(
                index % 2 == 0 ? uint8{0} : TerrainCollisionNoDominantLayer));
        }

        CHECK(data.Validate());
        // 단순 형상이 있으면 단순 우세 layer도 같은 길이여야 한다.
        CollisionAddSimple(data);
        CHECK(data.Validate().Error() == ErrorCode::InvalidArgument);
        for (usize index = 0; index < data.simpleHeights.Size(); ++index) {
            REQUIRE(data.simpleDominantLayers.TryPushBack(0));
        }

        CHECK(data.Validate());
    }

    // 같음 비교.
    TerrainCollisionData left = CollisionRampData(allocator);
    TerrainCollisionData right = CollisionRampData(allocator);
    CHECK(left.SameAs(right));
    right.heights[1] = static_cast<uint16>(right.heights[1] + 1);
    CHECK(!left.SameAs(right));
    right = CollisionRampData(allocator);
    right.materials[1].friction = 0.5;
    CHECK(!left.SameAs(right));
    right = CollisionRampData(allocator);
    right.materials[0].source = CollisionMaterialC;
    CHECK(!left.SameAs(right));
    right = CollisionRampData(allocator);
    right.cachedLocalBox.max.z = 9.0;
    CHECK(!left.SameAs(right));
    right = CollisionRampData(allocator);
    right.cellMaterials[0] = 1;
    CHECK(!left.SameAs(right));
}

#if ROCKS_WITH_EDITOR_DATA
// 편집 원천 형식이다(4.6절 1): 왕복(단순 원소·layer 포함), 잘못된 값 쓰기 거부, 손상(잘림·남는
// byte·표지·예약·모르는 표지 bit)은 CorruptData, 새 판은 Unsupported.
TEST(Terrain_CollisionDataFormatRoundTrip) {
    SystemAllocator allocator;
    TerrainCollisionData data = CollisionRampData(allocator);
    CollisionAddSimple(data);
    REQUIRE(data.componentLayerInfos.TryPushBack(CollisionLayerInfo));
    for (usize index = 0; index < data.heights.Size(); ++index) {
        REQUIRE(data.dominantLayers.TryPushBack(index % 2 == 0 ? uint8{0}
                                                               : TerrainCollisionNoDominantLayer));
    }

    for (usize index = 0; index < data.simpleHeights.Size(); ++index) {
        REQUIRE(data.simpleDominantLayers.TryPushBack(0));
    }

    REQUIRE(data.Validate());
    Array<uint8> bytes(allocator);
    REQUIRE(TerrainCollisionDataFormat::TryWrite(data, bytes));
    auto read = TerrainCollisionDataFormat::TryRead(bytes.View(), allocator);
    REQUIRE(read);
    CHECK(read.Value().SameAs(data));

    // 단순 원소·layer 없는 값도 왕복한다.
    TerrainCollisionData plain = CollisionRampData(allocator);
    Array<uint8> plainBytes(allocator);
    REQUIRE(TerrainCollisionDataFormat::TryWrite(plain, plainBytes));
    auto plainRead = TerrainCollisionDataFormat::TryRead(plainBytes.View(), allocator);
    REQUIRE(plainRead);
    CHECK(plainRead.Value().SameAs(plain));

    // 규칙을 어긴 값은 쓰지 않는다(output 그대로).
    TerrainCollisionData broken = CollisionRampData(allocator);
    broken.cellMaterials[0] = 9;
    Array<uint8> kept(allocator);
    REQUIRE(kept.TryPushBack(uint8{7}));
    CHECK(TerrainCollisionDataFormat::TryWrite(broken, kept).Error() == ErrorCode::InvalidArgument);
    CHECK(kept.Size() == 1);

    const auto readError = [&](const Array<uint8>& source) noexcept {
        auto result = TerrainCollisionDataFormat::TryRead(source.View(), allocator);
        return result ? ErrorCode::None : result.Error();
    };
    const auto copyOf = [&](const Array<uint8>& source) noexcept {
        Array<uint8> copy(allocator);
        for (const uint8 value : source) {
            (void)copy.TryPushBack(value);
        }

        return copy;
    };

    Array<uint8> truncated = copyOf(plainBytes);
    (void)truncated.TryPopBack();
    CHECK(readError(truncated) == ErrorCode::CorruptData);
    Array<uint8> trailing = copyOf(plainBytes);
    REQUIRE(trailing.TryPushBack(uint8{0}));
    CHECK(readError(trailing) == ErrorCode::CorruptData);
    Array<uint8> magic = copyOf(plainBytes);
    magic[0] = static_cast<uint8>(magic[0] ^ 0xff);
    CHECK(readError(magic) == ErrorCode::CorruptData);
    Array<uint8> reserved = copyOf(plainBytes);
    reserved[CollisionFormatReservedOffset] = 1;
    CHECK(readError(reserved) == ErrorCode::CorruptData);
    Array<uint8> flags = copyOf(plainBytes);
    REQUIRE(flags[CollisionFormatFlagsOffset] == 0);
    flags[CollisionFormatFlagsOffset] = CollisionFormatUnknownFlag;
    CHECK(readError(flags) == ErrorCode::CorruptData);
    Array<uint8> newer = copyOf(plainBytes);
    newer[CollisionFormatVersionOffset] =
        static_cast<uint8>(TerrainCollisionDataFormat::Version + 1);
    CHECK(readError(newer) == ErrorCode::Unsupported);

    // byte는 맞지만 값이 규칙 밖이다: 칸 재질이 표 밖, 모르는 결합 값, heightfield 상한을 넘는
    // 크기, NaN 상자.
    const usize materialsStart = plainBytes.Size() - CollisionFormatOutputBytes -
                                 plain.materials.Size() * CollisionFormatMaterialBytes;
    const usize cellsStart = materialsStart - CollisionFormatCountBytes - CollisionComplexCells;
    Array<uint8> outOfRange = copyOf(plainBytes);
    REQUIRE(outOfRange[cellsStart] == 0);
    outOfRange[cellsStart] = CollisionOutOfRangeCell;
    CHECK(readError(outOfRange) == ErrorCode::CorruptData);
    Array<uint8> combine = copyOf(plainBytes);
    combine[materialsStart + CollisionFormatCombineOffset] = CollisionFormatUnknownCombine;
    CHECK(readError(combine) == ErrorCode::CorruptData);
    Array<uint8> oversize = copyOf(plainBytes);
    for (usize index = 0; index < sizeof(uint32); ++index) {
        oversize[CollisionFormatSizeOffset + index] =
            static_cast<uint8>(CollisionFormatOversize >> (index * 8));
    }

    CHECK(readError(oversize) == ErrorCode::CorruptData);
    Array<uint8> notANumber = copyOf(plainBytes);
    for (usize index = 0; index < sizeof(CollisionFormatNaN); ++index) {
        notANumber[CollisionFormatBoxOffset + index] = CollisionFormatNaN[index];
    }

    CHECK(readError(notANumber) == ErrorCode::CorruptData);
    CHECK(readError(Array<uint8>(allocator)) == ErrorCode::CorruptData);
}

// 머티리얼 출력의 번호와 충돌 map의 해시다(4.7.4절): 규칙, 같음, 왕복, 손상, 앞 판.
TEST(Terrain_CollisionDataKeepsMaterialOutputs) {
    SystemAllocator allocator;
    const auto fill = [&]() noexcept {
        TerrainCollisionData data = CollisionRampData(allocator);
        CollisionAddSimple(data);
        CHECK(data.outputMaterials.TryPushBack(CollisionMaterialC));
        CHECK(data.outputMaterials.TryPushBack(AssetId{}));
        CHECK(data.outputNumbers.TryResize(data.heights.Size()));
        CHECK(data.simpleOutputNumbers.TryResize(data.simpleHeights.Size()));
        data.outputNumbers[3] = 1;
        data.outputNumbers[4] = 2;
        data.simpleOutputNumbers[2] = 1;
        data.mapHash.bytes[7] = 9;
        return data;
    };
    const TerrainCollisionData data = fill();
    REQUIRE(data.Validate());
    const auto rejects = [&](auto&& change) noexcept {
        TerrainCollisionData changed = fill();
        change(changed);
        return changed.Validate().Error() == ErrorCode::InvalidArgument;
    };
    CHECK(rejects([](TerrainCollisionData& value) noexcept { value.outputNumbers[0] = 3; }));
    CHECK(rejects([](TerrainCollisionData& value) noexcept { value.simpleOutputNumbers[0] = 3; }));
    CHECK(rejects([](TerrainCollisionData& value) noexcept { value.outputNumbers.Clear(); }));
    CHECK(rejects([](TerrainCollisionData& value) noexcept { value.simpleOutputNumbers.Clear(); }));
    CHECK(rejects([](TerrainCollisionData& value) noexcept { value.outputMaterials.Clear(); }));
    CHECK(rejects([](TerrainCollisionData& value) noexcept {
        CHECK(value.outputMaterials.TryResize(TerrainCollisionMaxOutputMaterials + 1));
    }));

    const auto differs = [&](auto&& change) noexcept {
        TerrainCollisionData changed = fill();
        change(changed);
        return !changed.SameAs(data);
    };
    CHECK(!differs([](TerrainCollisionData&) noexcept {}));
    CHECK(differs([](TerrainCollisionData& value) noexcept { value.outputNumbers[0] = 1; }));
    CHECK(differs([](TerrainCollisionData& value) noexcept { value.simpleOutputNumbers[0] = 1; }));
    CHECK(differs([](TerrainCollisionData& value) noexcept {
        value.outputMaterials[1] = CollisionMaterialA;
    }));
    CHECK(differs([](TerrainCollisionData& value) noexcept { value.mapHash.bytes[7] = 8; }));

    Array<uint8> bytes(allocator);
    REQUIRE(TerrainCollisionDataFormat::TryWrite(data, bytes));
    auto read = TerrainCollisionDataFormat::TryRead(bytes.View(), allocator);
    REQUIRE(read);
    CHECK(read.Value().SameAs(data));
    for (usize length = 0; length < bytes.Size(); ++length) {
        auto cut =
            TerrainCollisionDataFormat::TryRead(Span<const uint8>(bytes.Data(), length), allocator);
        REQUIRE(!cut && cut.Error() == ErrorCode::CorruptData);
    }

    // 목록에 없는 번호다: 단순 번호의 끝은 해시 바로 앞이다.
    bytes[bytes.Size() - ContentHash::Bytes - 1] = 3;
    auto outOfRange = TerrainCollisionDataFormat::TryRead(bytes.View(), allocator);
    CHECK(!outOfRange && outOfRange.Error() == ErrorCode::CorruptData);

    // 판 1은 번호와 해시를 적지 않았다.
    TerrainCollisionData plain = CollisionRampData(allocator);
    Array<uint8> older(allocator);
    REQUIRE(TerrainCollisionDataFormat::TryWrite(plain, older));
    REQUIRE(older.TryResize(older.Size() - CollisionFormatOutputBytes));
    older[CollisionFormatVersionOffset] = 1;
    auto olderRead = TerrainCollisionDataFormat::TryRead(older.View(), allocator);
    REQUIRE(olderRead);
    CHECK(olderRead.Value().SameAs(plain));
}
#endif

// 생성 기본이 UE 생성자와 같다(LandscapeCollision.cpp:2496–2503). 렌더 component는 충돌이 없다.
TEST(Terrain_CollisionComponentDefaultsMatchUe) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActorDeferred<Terrain>();
    REQUIRE(terrain);
    auto collision = world.AddComponent<TerrainCollisionComponent>(terrain.Value());
    auto render = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(collision && render);
    CHECK(world.With<TerrainCollisionComponent>(
        collision.Value(), [](TerrainCollisionComponent& value) noexcept {
            CHECK(value.Mobility() == ComponentMobility::Static);
            CHECK(!value.GeneratesOverlapEvents());
            CHECK(!value.CastsShadow());
            CHECK(value.CanEverAffectNavigation());
            CHECK(value.UsesAsOccluder());
            CHECK(!value.AllowsCullDistanceVolume());
            CHECK(value.CollisionProfileName() == StringView("BlockAll"));
            CHECK(value.CollisionData() == nullptr);
        }));
    CHECK(world.With<TerrainComponent>(render.Value(), [](TerrainComponent& value) noexcept {
        CHECK(value.CollisionProfileName() == StringView("NoCollision"));
    }));
    REQUIRE(world.FinishSpawning(terrain.Value()));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// 충돌 칸 표(4.6절 1 — UE XYtoCollisionComponentMap)다: 칸 키로 찾기·역표, 같은 칸 두 번과 배수
// 아닌 sectionBase는 Error와 함께 넣지 않음, 주인이 지형이 아니면 등록 거부, 파괴하면 뺌.
TEST(Terrain_CollisionComponentsJoinTheIndex) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    Array<ObjectHandle> components(fixture.allocator);
    const IntVec2 bases[] = {IntVec2{0, 0}, IntVec2{CollisionQuads, 0}};
    auto terrain =
        CollisionSpawn(world, 1, Transform::Identity(), Span<const IntVec2>(bases), components);
    REQUIRE(terrain);
    REQUIRE(components.Size() == 2);
    const TerrainInfo* info = subsystem->FindInfo(CollisionGuid(1));
    REQUIRE(info != nullptr);
    CHECK(info->CollisionComponentCount() == 2);
    CHECK(info->FindCollisionComponent(IntVec2{0, 0}) == components[0]);
    CHECK(info->FindCollisionComponent(IntVec2{1, 0}) == components[1]);
    CHECK(info->FindCollisionComponent(IntVec2{0, 1}).IsNull());
    const Optional<IntVec2> key = info->CollisionComponentKey(components[1]);
    REQUIRE(key.HasValue());
    CHECK((*key == IntVec2{1, 0}));
    // 렌더 칸 표와 따로다.
    CHECK(info->FindComponent(IntVec2{0, 0}).IsNull());
    CHECK(logs.Errors() == 0);

    // 같은 칸 두 번: 먼저 온 것을 지킨다.
    auto duplicate = world.AddComponent<TerrainCollisionComponent>(terrain.Value());
    REQUIRE(duplicate);
    CHECK(logs.Errors() == 1);
    CHECK(info->FindCollisionComponent(IntVec2{0, 0}) == components[0]);
    CHECK(!info->CollisionComponentKey(duplicate.Value()).HasValue());

    // 배수가 아닌 sectionBase(등록 전에 정한다 — 다른 지형).
    auto deferred = world.SpawnActorDeferred<Terrain>();
    REQUIRE(deferred);
    REQUIRE(world.With<TerrainProxy>(deferred.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = CollisionGuid(2);
        proxy.componentSizeQuads = CollisionQuads;
        proxy.subsectionSizeQuads = CollisionQuads;
        proxy.numSubsections = 1;
    }));
    auto unaligned = world.AddComponent<TerrainCollisionComponent>(deferred.Value());
    REQUIRE(unaligned);
    REQUIRE(world.With<TerrainCollisionComponent>(
        unaligned.Value(), [](TerrainCollisionComponent& value) noexcept {
            value.sectionBase = IntVec2{3, 0};
            return value.SetRelativeTransform(Transform(
                Quatd::Identity(), TerrainComponent::ExpectedRelativeLocation({3, 0}, {0, 0}),
                Vec3d::One()));
        }));
    REQUIRE(world.FinishSpawning(deferred.Value()));
    CHECK(logs.Errors() == 2);
    const TerrainInfo* unalignedInfo = subsystem->FindInfo(CollisionGuid(2));
    REQUIRE(unalignedInfo != nullptr);
    CHECK(!unalignedInfo->CollisionComponentKey(unaligned.Value()).HasValue());
    CHECK(unalignedInfo->CollisionComponentCount() == 0);
    CHECK(info->CollisionComponentCount() == 2);

    // 주인이 지형이 아니다.
    auto plain = world.SpawnActor<Actor>();
    REQUIRE(plain);
    CHECK(world.AddComponent<TerrainCollisionComponent>(plain.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 3);

    // 파괴하면(파괴는 다음 Tick에 끝난다) 뺀다.
    REQUIRE(world.DestroyComponent(components[1]));
    REQUIRE(world.Tick(CollisionTickSeconds));
    CHECK(info->FindCollisionComponent(IntVec2{1, 0}).IsNull());
    CHECK(info->CollisionComponentCount() == 1);

    // 주인을 파괴하면 색인째 없어진다.
    REQUIRE(world.DestroyActor(terrain.Value()));
    REQUIRE(world.Tick(CollisionTickSeconds));
    CHECK(subsystem->FindInfo(CollisionGuid(1)) == nullptr);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// body가 데이터를 따른다(4.6절 2): 데이터가 없으면 body 없음, ray는 높이(경사)에 닿고 칸 재질 id를
// 돌려주며 구멍 칸은 ray·sweep·overlap이 지난다. bounds는 cachedLocalBox를 옮긴 것이다. 비우면
// body가 없어진다.
TEST(Terrain_CollisionBodyFollowsHeightsHolesAndMaterials) {
    TerrainTestLogs logs;
    const WorldSubsystemType physics = PhysicsWorldSubsystem::Type();
    TerrainTestWorld fixture(WorldKind::Editor, true, true, nullptr, &physics);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    ObjectHandle component;
    REQUIRE(CollisionSpawnOne(world, 1, 1.0, component));
    CHECK(CollisionBody(world, component).IsNull());
    CHECK(!CollisionTraceDown(world, CollisionCellX(1), CollisionCellY(2)).hit);

    REQUIRE(CollisionSetData(world, component, CollisionRampData(fixture.allocator)) ==
            ErrorCode::None);
    CHECK(!CollisionBody(world, component).IsNull());
    const CollisionProbe ramp = CollisionTraceDown(world, 150.0, 250.0);
    REQUIRE(ramp.hit);
    CHECK(ramp.component == component);
    CHECK(CollisionNear(ramp.z, CollisionRampZ(1.5)));
    CHECK(ramp.material == CollisionMaterialA);
    const CollisionProbe other =
        CollisionTraceDown(world, CollisionCellX(CollisionOtherX), CollisionCellY(CollisionOtherY));
    REQUIRE(other.hit);
    CHECK(other.material == CollisionMaterialB);
    CHECK(CollisionNear(other.z, CollisionRampZ(CollisionOtherX + 0.5)));

    // 구멍 칸: ray·sweep·overlap이 지난다(옆 칸은 닿는다).
    const double holeX = CollisionCellX(CollisionHoleX);
    const double holeY = CollisionCellY(CollisionHoleY);
    CHECK(!CollisionTraceDown(world, holeX, holeY).hit);
    CHECK(CollisionTraceDown(world, holeX, holeY + CollisionRootScale).hit);
    HitResult sweep;
    CHECK(!ShapeTraceFirst(world, Vec3d(holeX, holeY, CollisionTraceTop),
                           Vec3d(holeX, holeY, -CollisionTraceTop), Quatd::Identity(),
                           CollisionShape::Sphere(CollisionProbeRadius), CollisionStaticBodies, {},
                           sweep));
    CHECK(ShapeTraceFirst(world, Vec3d(150.0, 250.0, CollisionTraceTop),
                          Vec3d(150.0, 250.0, -CollisionTraceTop), Quatd::Identity(),
                          CollisionShape::Sphere(CollisionProbeRadius), CollisionStaticBodies, {},
                          sweep));
    const double holeSurface = CollisionRampZ(CollisionHoleX + 0.5);
    CHECK(!OverlapAny(world, Vec3d(holeX, holeY, holeSurface), Quatd::Identity(),
                      CollisionShape::Sphere(CollisionProbeRadius), CollisionStaticBodies, {}));
    CHECK(OverlapAny(world, Vec3d(150.0, 250.0, CollisionRampZ(1.5)), Quatd::Identity(),
                     CollisionShape::Sphere(CollisionProbeRadius), CollisionStaticBodies, {}));

    // bounds는 cachedLocalBox((0, 0, −1)–(7, 7, 8))를 root scale로 옮긴 것이다.
    CHECK(world.With<TerrainCollisionComponent>(
        component, [](TerrainCollisionComponent& value) noexcept {
            const ComponentBounds& bounds = value.Bounds();
            CHECK(CollisionNear(bounds.origin.x, 350.0));
            CHECK(CollisionNear(bounds.origin.z, 350.0));
            CHECK(CollisionNear(bounds.boxExtent.x, 350.0));
            CHECK(CollisionNear(bounds.boxExtent.z, 450.0));
            CHECK(CollisionNear(bounds.sphereRadius, bounds.boxExtent.Length()));
        }));

    // 비우면 body가 없어진다.
    REQUIRE(world.With<TerrainCollisionComponent>(
        component, [](TerrainCollisionComponent& value) noexcept { value.ResetCollisionData(); }));
    CHECK(CollisionBody(world, component).IsNull());
    CHECK(!CollisionTraceDown(world, 150.0, 250.0).hit);
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// 단순 원소(4.6절 2 — UE :418–450)다: 단순 형상이 없으면 한 원소가 단순·복잡 질의를 모두 받고,
// 있으면 복잡 질의는 복잡 원소만, 단순 질의는 단순 원소만 맞힌다(각자 칸 재질).
TEST(Terrain_CollisionSimpleAndComplexElements) {
    TerrainTestLogs logs;
    const WorldSubsystemType physics = PhysicsWorldSubsystem::Type();
    TerrainTestWorld fixture(WorldKind::Editor, true, true, nullptr, &physics);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    ObjectHandle component;
    REQUIRE(CollisionSpawnOne(world, 1, 1.0, component));
    REQUIRE(CollisionSetData(world, component, CollisionRampData(fixture.allocator)) ==
            ErrorCode::None);
    const CollisionProbe complexOnly = CollisionTraceDown(world, 150.0, 250.0, true);
    const CollisionProbe simpleOnly = CollisionTraceDown(world, 150.0, 250.0, false);
    REQUIRE(complexOnly.hit && simpleOnly.hit);
    CHECK(CollisionNear(complexOnly.z, CollisionRampZ(1.5)));
    CHECK(CollisionNear(simpleOnly.z, CollisionRampZ(1.5)));

    TerrainCollisionData both = CollisionRampData(fixture.allocator);
    CollisionAddSimple(both);
    REQUIRE(CollisionSetData(world, component, Move(both)) == ErrorCode::None);
    const CollisionProbe complexHit = CollisionTraceDown(world, 150.0, 250.0, true);
    REQUIRE(complexHit.hit);
    CHECK(CollisionNear(complexHit.z, CollisionRampZ(1.5)));
    CHECK(complexHit.material == CollisionMaterialA);
    const CollisionProbe simpleHit = CollisionTraceDown(world, 150.0, 250.0, false);
    REQUIRE(simpleHit.hit);
    CHECK(CollisionNear(simpleHit.z, CollisionSimpleLift * CollisionRootScale));
    CHECK(simpleHit.material == CollisionMaterialC);
    // 단순 원소에는 구멍이 없다(복잡 원소만 구멍 칸을 가진다).
    CHECK(CollisionTraceDown(world, CollisionCellX(CollisionHoleX), CollisionCellY(CollisionHoleY),
                             false)
              .hit);
    CHECK(!CollisionTraceDown(world, CollisionCellX(CollisionHoleX), CollisionCellY(CollisionHoleY),
                              true)
               .hit);
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
// 데이터 바꾸기(4.6절 3)다: 원소 구성이 같으면 body를 그대로 두고 형상을 바꾸며(높이·재질 표),
// 구성이 바뀌면 다시 만든다.
TEST(Terrain_CollisionReplacesHeightfieldInPlace) {
    TerrainTestLogs logs;
    const WorldSubsystemType physics = PhysicsWorldSubsystem::Type();
    TerrainTestWorld fixture(WorldKind::Editor, true, true, nullptr, &physics);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    ObjectHandle component;
    REQUIRE(CollisionSpawnOne(world, 1, 1.0, component));
    REQUIRE(CollisionSetData(world, component, CollisionRampData(fixture.allocator)) ==
            ErrorCode::None);
    const PhysicsBodyHandle body = CollisionBody(world, component);
    REQUIRE(!body.IsNull());

    // 높이만 바꾼다(lift 1 quad).
    REQUIRE(CollisionSetData(world, component, CollisionRampData(fixture.allocator, 1)) ==
            ErrorCode::None);
    CHECK(CollisionBody(world, component) == body);
    const CollisionProbe lifted = CollisionTraceDown(world, 150.0, 250.0);
    REQUIRE(lifted.hit);
    CHECK(CollisionNear(lifted.z, CollisionRampZ(1.5, 1)));
    CHECK(lifted.material == CollisionMaterialA);

    // 재질 표만 바꾼다(번호 0의 재질 id).
    REQUIRE(CollisionSetData(world, component,
                             CollisionRampData(fixture.allocator, 1, CollisionMaterialC)) ==
            ErrorCode::None);
    CHECK(CollisionBody(world, component) == body);
    const CollisionProbe recolored = CollisionTraceDown(world, 150.0, 250.0);
    REQUIRE(recolored.hit);
    CHECK(recolored.material == CollisionMaterialC);
    CHECK(
        CollisionTraceDown(world, CollisionCellX(CollisionOtherX), CollisionCellY(CollisionOtherY))
            .material == CollisionMaterialB);

    // 원소 구성이 바뀐다(단순 원소 추가) — 다시 만든다(지운 body 칸은 세대가 올라 handle이
    // 다르다).
    TerrainCollisionData both = CollisionRampData(fixture.allocator);
    CollisionAddSimple(both);
    REQUIRE(CollisionSetData(world, component, Move(both)) == ErrorCode::None);
    const PhysicsBodyHandle recreated = CollisionBody(world, component);
    CHECK(!recreated.IsNull());
    CHECK(!(recreated == body));
    const CollisionProbe simpleHit = CollisionTraceDown(world, 150.0, 250.0, false);
    REQUIRE(simpleHit.hit);
    CHECK(CollisionNear(simpleHit.z, CollisionSimpleLift * CollisionRootScale));
    const CollisionProbe complexHit = CollisionTraceDown(world, 150.0, 250.0, true);
    REQUIRE(complexHit.hit);
    CHECK(CollisionNear(complexHit.z, CollisionRampZ(1.5)));

    // 잘못된 데이터는 거부하고 값·형상을 그대로 둔다.
    TerrainCollisionData broken = CollisionRampData(fixture.allocator, 3);
    broken.cellMaterials[0] = 9;
    CHECK(CollisionSetData(world, component, Move(broken)) == ErrorCode::InvalidArgument);
    CHECK(CollisionNear(CollisionTraceDown(world, 150.0, 250.0, true).z, CollisionRampZ(1.5)));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}
#endif

// 거울 scale(4.6절 2)이다: 높이와 칸 재질을 그대로 넣고 음수 x scale은 물리 형상 scale이 받는다
// (UE는 재질 열만 뒤집는다 — 따르지 않는다).
TEST(Terrain_CollisionMirroredScaleKeepsCells) {
    TerrainTestLogs logs;
    const WorldSubsystemType physics = PhysicsWorldSubsystem::Type();
    TerrainTestWorld fixture(WorldKind::Editor, true, true, nullptr, &physics);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    ObjectHandle component;
    REQUIRE(CollisionSpawnOne(world, 1, -1.0, component));
    REQUIRE(CollisionSetData(world, component, CollisionRampData(fixture.allocator)) ==
            ErrorCode::None);
    const CollisionProbe ramp = CollisionTraceDown(world, -150.0, 250.0);
    REQUIRE(ramp.hit);
    CHECK(CollisionNear(ramp.z, CollisionRampZ(1.5)));
    CHECK(ramp.material == CollisionMaterialA);
    const CollisionProbe other = CollisionTraceDown(world, CollisionCellX(CollisionOtherX, -1.0),
                                                    CollisionCellY(CollisionOtherY));
    REQUIRE(other.hit);
    CHECK(other.material == CollisionMaterialB);
    CHECK(!CollisionTraceDown(world, CollisionCellX(CollisionHoleX, -1.0),
                              CollisionCellY(CollisionHoleY))
               .hit);
    // 양수 쪽에는 지형이 없다.
    CHECK(!CollisionTraceDown(world, 150.0, 250.0).hit);
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// body override 재질(4.6절 2 — UE SetMaterials :425·:447)은 body 재질을 바꾸지만 칸 재질 표는
// 그대로다.
TEST(Terrain_CollisionOverrideKeepsCellMaterials) {
    TerrainTestLogs logs;
    const WorldSubsystemType physics = PhysicsWorldSubsystem::Type();
    TerrainTestWorld fixture(WorldKind::Editor, true, true, nullptr, &physics);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    ObjectHandle component;
    REQUIRE(CollisionSpawnOne(world, 1, 1.0, component));
    REQUIRE(CollisionSetData(world, component, CollisionRampData(fixture.allocator)) ==
            ErrorCode::None);
    BodyMaterial overrideMaterial;
    overrideMaterial.friction = CollisionOtherFriction;
    overrideMaterial.source = CollisionOverrideMaterial;
    REQUIRE(world.With<TerrainCollisionComponent>(
        component, [&](TerrainCollisionComponent& value) noexcept {
            SoftObjectRef<Object> reference(fixture.allocator);
            if (auto assigned = reference.TryAssign(CollisionOverrideMaterial, {}); !assigned) {
                return assigned;
            }

            if (auto set = value.SetPhysMaterialOverride(reference); !set) {
                return set;
            }

            return value.ApplyOverrideBodyMaterial(CollisionOverrideMaterial, &overrideMaterial);
        }));
    CHECK(world.With<TerrainCollisionComponent>(
        component, [&](TerrainCollisionComponent& value) noexcept {
            CHECK(value.HasOverrideBodyMaterial());
            CHECK(value.GetBodyMaterial().source == CollisionOverrideMaterial);
        }));
    CHECK(CollisionTraceDown(world, 150.0, 250.0).material == CollisionMaterialA);
    CHECK(
        CollisionTraceDown(world, CollisionCellX(CollisionOtherX), CollisionCellY(CollisionOtherY))
            .material == CollisionMaterialB);
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
// 편집 원천 hook 짝(4.6절 1)이다: 블록 왕복(데이터 있음·없음 순서를 바꿔), 0 byte는 비움, 손상은
// CorruptData·새 판은 Unsupported이고 데이터를 비운다.
TEST(Terrain_CollisionNativeEditDataHooks) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    Array<ObjectHandle> first(fixture.allocator);
    Array<ObjectHandle> second(fixture.allocator);
    const IntVec2 bases[] = {IntVec2{0, 0}, IntVec2{CollisionQuads, 0}};
    REQUIRE(CollisionSpawn(world, 1, Transform::Identity(), Span<const IntVec2>(bases), first));
    REQUIRE(CollisionSpawn(world, 2, Transform::Identity(), Span<const IntVec2>(bases), second));
    REQUIRE(CollisionSetData(world, first[0], CollisionRampData(fixture.allocator)) ==
            ErrorCode::None);
    REQUIRE(CollisionSetData(world, second[1], CollisionRampData(fixture.allocator, 2)) ==
            ErrorCode::None);

    auto hooked = HasNativeEditData(world.Objects(), world.Access(), first[0]);
    REQUIRE(hooked);
    CHECK(hooked.Value());

    // 첫 지형(있음·없음)을 둘째 지형(없음·있음)에 읽는다.
    const ObjectHandle sources[] = {first[0], first[1]};
    const ObjectHandle targets[] = {second[0], second[1]};
    Array<uint8> block(fixture.allocator);
    REQUIRE(AppendNativeEditData(world.Objects(), world.Access(), Span<const ObjectHandle>(sources),
                                 block));
    REQUIRE(ApplyNativeEditData(world.Objects(), world.Access(), Span<const ObjectHandle>(targets),
                                block.View()));
    const TerrainCollisionData expected = CollisionRampData(fixture.allocator);
    CHECK(world.With<TerrainCollisionComponent>(second[0],
                                                [&](TerrainCollisionComponent& value) noexcept {
                                                    REQUIRE(value.CollisionData() != nullptr);
                                                    CHECK(value.CollisionData()->SameAs(expected));
                                                }));
    CHECK(world.With<TerrainCollisionComponent>(second[1],
                                                [](TerrainCollisionComponent& value) noexcept {
                                                    CHECK(value.CollisionData() == nullptr);
                                                }));

    // hook을 직접 부른다: 형식 byte·손상·새 판·0 byte.
    Array<uint8> bytes(fixture.allocator);
    REQUIRE(TerrainCollisionDataFormat::TryWrite(expected, bytes));
    const auto readInto = [&](ObjectHandle component, Span<const uint8> source) noexcept {
        auto read = world.With<TerrainCollisionComponent>(
            component, [&](TerrainCollisionComponent& value) noexcept {
                NativeEditDataReader reader(source, NativeEditDataPurpose::Undo);
                auto result = value.ReadNativeEditData(reader);
                return result ? ErrorCode::None : result.Error();
            });
        return read ? read.Value() : read.Error();
    };
    const auto hasData = [&](ObjectHandle component) noexcept {
        auto has = world.With<TerrainCollisionComponent>(
            component, [](TerrainCollisionComponent& value) noexcept {
                return value.CollisionData() != nullptr;
            });
        return has.IsOk() && has.Value();
    };
    CHECK(readInto(second[1], bytes.View()) == ErrorCode::None);
    CHECK(hasData(second[1]));
    Array<uint8> corrupt(fixture.allocator);
    for (usize index = 0; index + 1 < bytes.Size(); ++index) {
        REQUIRE(corrupt.TryPushBack(bytes[index]));
    }

    CHECK(readInto(second[1], corrupt.View()) == ErrorCode::CorruptData);
    CHECK(!hasData(second[1]));
    CHECK(readInto(second[1], bytes.View()) == ErrorCode::None);
    bytes[CollisionFormatVersionOffset] =
        static_cast<uint8>(TerrainCollisionDataFormat::Version + 1);
    CHECK(readInto(second[1], bytes.View()) == ErrorCode::Unsupported);
    CHECK(!hasData(second[1]));
    CHECK(readInto(second[0], Span<const uint8>()) == ErrorCode::None);
    CHECK(!hasData(second[0]));

    // 데이터 없는 component는 아무것도 쓰지 않는다.
    Array<uint8> empty(fixture.allocator);
    CHECK(world.With<TerrainCollisionComponent>(
        second[0], [&](TerrainCollisionComponent& value) noexcept {
            NativeEditDataWriter writer(empty, NativeEditDataPurpose::Undo);
            CHECK(value.WriteNativeEditData(writer));
        }));
    CHECK(empty.IsEmpty());
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// 주인 충돌 값(4.6절 1 "주인 값")이 등록 때와 편집 뒤 component에 들어간다: bodyCollision(Custom·
// object type), generateOverlapEvents, 내비 값 둘(4.5절).
TEST(Terrain_CollisionOwnerSettingsReachComponents) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActorDeferred<Terrain>();
    REQUIRE(terrain);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = CollisionGuid(1);
        proxy.componentSizeQuads = CollisionQuads;
        proxy.subsectionSizeQuads = CollisionQuads;
        proxy.numSubsections = 1;
        CHECK(proxy.bodyCollision.profileName.TryAssign("Custom"));
        proxy.bodyCollision.objectType = CollisionChannel::WorldDynamic;
        proxy.generateOverlapEvents = true;
        proxy.fillCollisionUnderTerrainForNavmesh = true;
    }));
    auto component = world.AddComponent<TerrainCollisionComponent>(terrain.Value());
    REQUIRE(component);
    REQUIRE(world.FinishSpawning(terrain.Value()));
    CHECK(world.With<TerrainCollisionComponent>(
        component.Value(), [](TerrainCollisionComponent& value) noexcept {
            CHECK(value.CollisionProfileName() == StringView("Custom"));
            CHECK(value.GetBodySettings().objectType == CollisionChannel::WorldDynamic);
            CHECK(value.GeneratesOverlapEvents());
            CHECK(value.CanEverAffectNavigation());
            CHECK(value.FillsCollisionUnderneathForNavigation());
        }));

    // 편집 뒤(AfterEdit) 넣는다.
    auto terrainType = fixture.types.Acquire(ObjectTypeIdOf<Terrain>());
    REQUIRE(terrainType);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(terrainType.Value(), StringView("generateOverlapEvents"), path));
    const ObjectHandle targets[] = {terrain.Value()};
    const Guid overlapField = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(
        CaptureUndoValue(world.Objects(), world.Access(), terrain.Value(), overlapField, before));
    FieldValue off(fixture.allocator);
    off.kind = ValueKind::Bool;
    off.boolean = false;
    auto edited = EditField(world.Objects(), world.Access(), targets, path.View(), off,
                            EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    CHECK(world.With<TerrainCollisionComponent>(
        component.Value(),
        [](TerrainCollisionComponent& value) noexcept { CHECK(!value.GeneratesOverlapEvents()); }));

    // undo 뒤(AfterUndo) 되쓴 값을 다시 넣는다.
    const Guid fields[] = {overlapField};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {terrain.Value(), Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    CHECK(world.With<TerrainCollisionComponent>(
        component.Value(),
        [](TerrainCollisionComponent& value) noexcept { CHECK(value.GeneratesOverlapEvents()); }));

    // 넣기를 직접 부른다(object type을 되돌린다).
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.bodyCollision.objectType = CollisionChannel::WorldStatic;
        proxy.usedForNavigation = false;
        proxy.fillCollisionUnderTerrainForNavmesh = false;
        return proxy.PushSharedCollisionSettings();
    }));
    CHECK(world.With<TerrainCollisionComponent>(
        component.Value(), [](TerrainCollisionComponent& value) noexcept {
            CHECK(value.GetBodySettings().objectType == CollisionChannel::WorldStatic);
            CHECK(!value.CanEverAffectNavigation());
            CHECK(!value.FillsCollisionUnderneathForNavigation());
        }));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}
#endif

} // namespace rocks::test::terrain_collision_tests_file
