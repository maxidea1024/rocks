// grass 종류 에셋 시험(Docs/Design/Terrain 6.8.1절): UE 기본값, 패키지 왕복(에디터·쿠킹)과 재저장
// byte 같음, Validate 경계, 상태 해시가 모든 필드를 따르는지.
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Platform/Memory.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>
#include <Terrain/Grass/TerrainGrassType.h>
#include <Terrain/TerrainModule.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_grass_type_tests_file {

namespace {

constexpr uint64 GrassTypePackageId = 0x7a20;
constexpr uint64 GrassMeshId = 0x7a21;
constexpr uint64 GrassMaterialId = 0x7a22;

float GrassNaN() noexcept {
    return platform::BitCast<float>(0x7fc00000u);
}

float GrassInfinity() noexcept {
    return platform::BitCast<float>(0x7f800000u);
}

// 지형 형식을 등록한 에셋 환경과 그 안의 grass 종류 하나다.
struct GrassTypeRig {
    explicit GrassTypeRig(PackageKind kind = PackageKind::Editor) noexcept {
        if (!env.Ready() || !RegisterTerrainTypes(env.modules)) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(GrassTypePackageId), kind);
        if (!made) {
            return;
        }

        package = Move(made.Value());
        const ObjectHandle handle = asset_test::Make<TerrainGrassType>(
            registry, GeneratedType<TerrainGrassType>::Id(), package.Handle(), "");
        type = asset_test::Pointer<TerrainGrassType>(registry, handle);
    }

    // 기본값인 variety를 더한다.
    bool AddVariety() noexcept {
        return type->varieties.TryPushBack(TerrainGrassVariety(env.allocator)).IsOk();
    }

    asset_test::AssetEnv env;
    RootRef<Package> package;
    TerrainGrassType* type = nullptr;
};

// 값 하나를 기본이 아닌 (그리고 서로 다른) 값으로 바꾸는 함수들이다. 모든 필드가 하나씩 있다.
using GrassEdit = bool (*)(TerrainGrassVariety& value) noexcept;
constexpr GrassEdit GrassEdits[] = {
    [](TerrainGrassVariety& value) noexcept {
        return value.grassMesh.TryAssign(asset_test::FixedId(GrassMeshId), StringView()).IsOk();
    },
    [](TerrainGrassVariety& value) noexcept {
        return value.grassMesh.TryAssign(asset_test::FixedId(GrassMeshId), "Body").IsOk();
    },
    [](TerrainGrassVariety& value) noexcept {
        SoftObjectRef<MaterialBase> material(value.overrideMaterials.GetAllocator());
        return material.TryAssign(asset_test::FixedId(GrassMaterialId), StringView()).IsOk() &&
               value.overrideMaterials.TryPushBack(Move(material)).IsOk();
    },
    [](TerrainGrassVariety& value) noexcept {
        value.grassDensity.defaultValue = 125.0f;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        return value.grassDensity.levels.TryPushBack(TerrainQualityValue{2, 500.0f}).IsOk();
    },
    [](TerrainGrassVariety& value) noexcept {
        value.useGrid = false;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.placementJitter = 0.25f;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.startCullDistance.defaultValue = 6000.0f;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.endCullDistance.defaultValue = 8000.0f;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.minLod = 2;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.allowedDensityRange = Interval<float>(0.25f, 0.75f);
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.scaling = TerrainGrassScaling::Free;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.scaleX = Interval<float>(0.5f, 1.5f);
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.scaleY = Interval<float>(0.75f, 1.25f);
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.scaleZ = Interval<float>(1.0f, 2.0f);
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.weightAttenuatesMaxScale = true;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.worldPositionOffsetDisableDistance = 2500;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.maxScaleWeightAttenuation = 0.125f;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.randomRotation = false;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.alignToSurface = false;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.alignToTriangleNormals = false;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.lightingChannels.channel1 = true;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.receivesDecals = false;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.affectDistanceFieldLighting = true;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.castDynamicShadow = false;
        return true;
    },
    [](TerrainGrassVariety& value) noexcept {
        value.castContactShadow = false;
        return true;
    },
};

// 왕복 하나: 쓰고, 읽고, 해시와 다시 쓴 byte가 같은지 본다. 참조는 soft라 대상 패키지가 없어도
// 된다.
void CheckGrassRoundTrip(PackageKind kind) noexcept {
    GrassTypeRig rig(kind);
    REQUIRE(rig.type != nullptr && rig.AddVariety() && rig.AddVariety());
    rig.type->enableDensityScaling = false;
    for (const GrassEdit edit : GrassEdits) {
        REQUIRE(edit(rig.type->varieties[1]));
    }

    const PackageWriteOptions options =
        kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
    const Array<uint8> bytes =
        asset_test::Write(rig.env.allocator, *rig.env.source, rig.package.Handle(), options);
    REQUIRE(!bytes.IsEmpty());

    Array<uint8> files[1] = {asset_test::Copy(rig.env.allocator, bytes.View())};
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    ObjectRegistry& target = *rig.env.target;
    REQUIRE(asset_test::LoadAll(rig.env, target, files, kind, nullptr, roots, handles));
    auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const TerrainGrassType* loaded = asset_test::Pointer<TerrainGrassType>(target, found.Value());
    REQUIRE(loaded != nullptr);
    REQUIRE(loaded->varieties.Size() == 2);
    CHECK(!loaded->enableDensityScaling);
    CHECK(loaded->varieties[1].grassMesh.asset == asset_test::FixedId(GrassMeshId));
    CHECK(loaded->varieties[1].allowedDensityRange.min == 0.25f);
    CHECK(loaded->StateHash() == rig.type->StateHash());

    auto contents =
        ReadPackage(rig.env.allocator, bytes.View(), asset_test::LoadOptions(kind).read);
    REQUIRE(contents);
    const Array<uint8> resaved =
        asset_test::ResaveAsRead(rig.env.allocator, target, handles[0], contents.Value());
    CHECK(asset_test::SameBytes(bytes.View(), resaved.View()));
}

} // namespace

// UE FGrassVariety 생성자의 값이다(LandscapeGrass.cpp:1480–1511).
TEST(Terrain_GrassTypeDefaultsMatchUe) {
    GrassTypeRig rig;
    REQUIRE(rig.type != nullptr && rig.type->varieties.IsEmpty());
    CHECK(rig.type->enableDensityScaling);
    REQUIRE(rig.AddVariety());
    const TerrainGrassVariety& value = rig.type->varieties[0];
    CHECK(value.grassMesh.IsNull() && value.overrideMaterials.IsEmpty());
    CHECK(value.grassDensity.defaultValue == 400.0f && value.grassDensity.levels.IsEmpty());
    CHECK(value.startCullDistance.defaultValue == 10000.0f);
    CHECK(value.endCullDistance.defaultValue == 10000.0f);
    CHECK(value.useGrid && value.placementJitter == 1.0f && value.minLod == -1);
    CHECK(value.worldPositionOffsetDisableDistance == 0);
    CHECK(value.allowedDensityRange.min == 0.0f && value.allowedDensityRange.max == 1.0f);
    CHECK(value.scaling == TerrainGrassScaling::Uniform);
    for (const Interval<float>& scale : {value.scaleX, value.scaleY, value.scaleZ}) {
        CHECK(scale.min == 1.0f && scale.max == 1.0f);
    }

    CHECK(!value.weightAttenuatesMaxScale && value.maxScaleWeightAttenuation == 0.5f);
    CHECK(value.randomRotation && value.alignToSurface && value.alignToTriangleNormals);
    CHECK(value.receivesDecals && !value.affectDistanceFieldLighting);
    CHECK(value.castDynamicShadow && value.castContactShadow);
    CHECK(value.lightingChannels == LightingChannels{});
    CHECK(rig.type->Validate());
}

TEST(Terrain_GrassTypeRoundTripEditor) {
    CheckGrassRoundTrip(PackageKind::Editor);
}

TEST(Terrain_GrassTypeRoundTripCooked) {
    CheckGrassRoundTrip(PackageKind::Cooked);
}

// 필드 하나만 바꿔도 해시가 바뀌고, 되돌리면 같다. variety의 순서도 든다.
TEST(Terrain_GrassTypeStateHash) {
    GrassTypeRig rig;
    REQUIRE(rig.type != nullptr && rig.AddVariety());
    TerrainGrassType& type = *rig.type;
    const ContentHash first = type.StateHash();
    CHECK(first == type.StateHash());
    Array<ContentHash> seen(rig.env.allocator);
    REQUIRE(seen.TryPushBack(first));
    const auto isNew = [&](const ContentHash& hash) noexcept {
        for (const ContentHash& other : seen) {
            if (other == hash) {
                return false;
            }
        }

        return seen.TryPushBack(hash).IsOk();
    };

    for (const GrassEdit edit : GrassEdits) {
        TerrainGrassVariety changed(rig.env.allocator);
        REQUIRE(edit(changed));
        type.varieties.Clear();
        REQUIRE(type.varieties.TryPushBack(Move(changed)));
        CHECK(isNew(type.StateHash()));
    }

    type.varieties.Clear();
    CHECK(isNew(type.StateHash()));
    REQUIRE(rig.AddVariety());
    CHECK(type.StateHash() == first);
    // -0은 0과 같은 배치를 만든다.
    type.varieties[0].placementJitter = 0.0f;
    const ContentHash zero = type.StateHash();
    type.varieties[0].placementJitter = -0.0f;
    CHECK(type.StateHash() == zero);

    type.varieties[0].placementJitter = 1.0f;
    type.enableDensityScaling = false;
    CHECK(isNew(type.StateHash()));
    type.enableDensityScaling = true;
    REQUIRE(rig.AddVariety());
    type.varieties[1].minLod = 3;
    const ContentHash ordered = type.StateHash();
    CHECK(isNew(ordered));
    type.varieties[1].minLod = -1;
    type.varieties[0].minLod = 3;
    CHECK(isNew(type.StateHash()));
}

// 경계 값은 받고, 경계 밖·NaN·무한은 거부한다. 쓰지 않는 축의 배율은 보지 않는다.
TEST(Terrain_GrassTypeValidateBounds) {
    GrassTypeRig rig;
    REQUIRE(rig.type != nullptr && rig.AddVariety() && rig.AddVariety());
    TerrainGrassVariety& value = rig.type->varieties[1];
    const auto rejected = [&]() noexcept {
        auto valid = rig.type->Validate();
        return !valid && valid.Error() == ErrorCode::InvalidArgument;
    };
    const auto checkFloat = [&](float& field, Span<const float> inside,
                                Span<const float> outside) noexcept {
        const float before = field;
        for (const float one : inside) {
            field = one;
            CHECK(rig.type->Validate());
        }

        for (const float one : outside) {
            field = one;
            CHECK(rejected());
        }

        field = before;
    };

    const float unitInside[] = {0.0f, 0.5f, 1.0f};
    const float unitOutside[] = {-0.0001f, 1.0001f, GrassNaN(), GrassInfinity()};
    checkFloat(value.placementJitter, unitInside, unitOutside);
    checkFloat(value.maxScaleWeightAttenuation, unitInside, unitOutside);
    const float densityInside[] = {0.0f, 1000.0f};
    const float densityOutside[] = {-1.0f, 1000.5f, GrassNaN(), GrassInfinity()};
    checkFloat(value.grassDensity.defaultValue, densityInside, densityOutside);
    const float distanceInside[] = {0.0f, 1.0e6f};
    const float distanceOutside[] = {-1.0f, 1.0e6f + 1.0f, GrassNaN(), GrassInfinity()};
    checkFloat(value.startCullDistance.defaultValue, distanceInside, distanceOutside);
    checkFloat(value.endCullDistance.defaultValue, distanceInside, distanceOutside);
    REQUIRE(value.endCullDistance.levels.TryPushBack(TerrainQualityValue{1, 0.0f}));
    checkFloat(value.endCullDistance.levels[0].value, distanceInside, distanceOutside);

    for (const int32 distance : {0, 1, NumericLimits<int32>::Max()}) {
        value.worldPositionOffsetDisableDistance = distance;
        CHECK(rig.type->Validate());
    }

    value.worldPositionOffsetDisableDistance = -1;
    CHECK(rejected());
    value.worldPositionOffsetDisableDistance = 0;

    for (const int32 lod : {-1, 0, 8}) {
        value.minLod = lod;
        CHECK(rig.type->Validate());
    }

    for (const int32 lod : {-2, 9}) {
        value.minLod = lod;
        CHECK(rejected());
    }

    value.minLod = -1;
    value.allowedDensityRange = Interval<float>(0.75f, 0.25f);
    CHECK(rejected());
    for (const Interval<float>& bad :
         {Interval<float>(0.0f, GrassInfinity()), Interval<float>(-0.5f, 1.0f),
          Interval<float>(0.0f, 1.5f), Interval<float>(GrassNaN(), 1.0f)}) {
        value.allowedDensityRange = bad;
        CHECK(rejected());
    }

    value.allowedDensityRange = Interval<float>(0.0f, 1.0f);

    const Interval<float> badScales[] = {{0.0f, GrassInfinity()}, {2.0f, 1.0f}, {GrassNaN(), 1.0f}};
    for (const Interval<float>& bad : badScales) {
        value.scaleY = bad;
        value.scaling = TerrainGrassScaling::Free;
        CHECK(rejected());
        value.scaling = TerrainGrassScaling::LockXY;
        CHECK(rig.type->Validate());
        value.scaleY = Interval<float>(1.0f, 1.0f);
        value.scaleZ = bad;
        CHECK(rejected());
        value.scaling = TerrainGrassScaling::Uniform;
        CHECK(rig.type->Validate());
        value.scaleZ = Interval<float>(1.0f, 1.0f);
        value.scaleX = bad;
        CHECK(rejected());
        value.scaleX = Interval<float>(1.0f, 1.0f);
    }

    // UE처럼 0과 음수 배율도 정상이다.
    for (const Interval<float>& unusual :
         {Interval<float>(0.0f, 1.0f), Interval<float>(-1.0f, 1.0f), Interval<float>(0.0f, 0.0f)}) {
        value.scaleX = unusual;
        CHECK(rig.type->Validate());
    }

    value.scaleX = Interval<float>(1.0f, 1.0f);
    value.scaling = static_cast<TerrainGrassScaling>(3);
    CHECK(rejected());
}

} // namespace rocks::test::terrain_grass_type_tests_file
