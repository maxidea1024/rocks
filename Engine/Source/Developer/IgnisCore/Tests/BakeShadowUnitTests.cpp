// 정적 그림자 단위의 시험(Docs/Design/Ignis 14.11.4·14.11.9·14.11.12절): 단위 목록, 단위 파일의
// 왕복·손상·거절.
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeShadowUnitFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Scene/BakeShadowChannels.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

#include "BakeFileTestScene.h"

namespace rocks::ignis::test::bake_shadow_unit_tests_file {

namespace {

constexpr uint32 LightCount = 5;
constexpr uint32 Resolution = 3;

// 채널 0과 2를 쓰는 자료다. 광원 3은 무관하다.
class ShadowUnitFixture {
public:
    explicit ShadowUnitFixture(Allocator& allocator) noexcept : data_(allocator) {
        data_.unit.index = 7;
        data_.unit.allocation = 2;
        data_.unit.rect = BakeTexelRect{0, 0, Resolution, Resolution};
        data_.unit.kind = BakeWorkUnitKind::StaticShadow;
        const BakeShadowLight lights[] = {{0, 0, BakeShadowState::DistanceField},
                                          {1, 2, BakeShadowState::AreaShadow},
                                          {3, 1, BakeShadowState::Irrelevant},
                                          {4, 0, BakeShadowState::Unshadowed}};
        CHECK(static_cast<bool>(data_.lights.TryAppend(Span<const BakeShadowLight>(lights))));
        for (uint32 texel = 0; texel < Resolution * Resolution; ++texel) {
            const float value = static_cast<float>(texel) / (Resolution * Resolution);
            CHECK(static_cast<bool>(
                data_.channels[0].TryPushBack(texel == 0 ? BakeShadowNotCovered : value)));
            CHECK(static_cast<bool>(data_.channels[2].TryPushBack(1.0f - value)));
        }

        header_.sceneRevision.bytes[3] = 9;
        header_.backendVersion = 2;
        header_.unit = data_.unit;
        header_.targetSamples = 32;
    }

    BakeShadowUnitData& Data() noexcept {
        return data_;
    }

    BakeUnitFileHeader& Header() noexcept {
        return header_;
    }

    bool Holds(const BakeShadowUnitData& other) const noexcept {
        if (other.unit != data_.unit || other.lights.Size() != data_.lights.Size()) {
            return false;
        }

        for (usize light = 0; light < other.lights.Size(); ++light) {
            if (other.lights[light] != data_.lights[light]) {
                return false;
            }
        }

        for (uint32 channel = 0; channel < StaticShadowChannelCount; ++channel) {
            const Array<float>& left = other.channels[channel];
            const Array<float>& right = data_.channels[channel];
            if (left.Size() != right.Size() ||
                platform::MemoryCompare(left.Data(), right.Data(), left.Size() * sizeof(float)) !=
                    0) {
                return false;
            }
        }

        return true;
    }

private:
    BakeShadowUnitData data_;
    BakeUnitFileHeader header_;
};

} // namespace

// 라이트맵 단위가 앞이고, 채널을 가진 광원이 닿는 할당만 그림자 단위를 가진다. 깊이 맵은 Stationary
// 광원마다 하나이고 채널이 없어도 있다.
TEST(BakeWorkUnits_ShadowUnitsFollowLightmaps) {
    constexpr float Near = 10.0f;
    SystemAllocator allocator;
    BakeTraceTestScene builder(allocator);
    const uint32 material = builder.AddMaterial({});
    const uint32 resolutions[] = {8, BakeTileSize + 1, 8};
    BakeScene& scene = builder.Scene();
    for (uint32 plate = 0; plate < 3; ++plate) {
        const Vec3 center(100.0f * static_cast<float>(plate), 0.0f, 0.0f);
        const uint32 instance =
            builder.AddQuad(center, Vec3::UnitX() * 5.0f, Vec3::UnitY() * 5.0f, material);
        BakeAllocation allocation;
        allocation.instance = instance;
        allocation.resolution = resolutions[plate];
        REQUIRE(scene.allocations.TryPushBack(allocation));
    }

    // 셋째 판 둘레의 광원은 Static이라 채널이 없다.
    const BakeLightMobility mobilities[] = {BakeLightMobility::Stationary,
                                            BakeLightMobility::Static};
    for (uint32 index = 0; index < 2; ++index) {
        BakeLight& light = builder.AddLight(BakeLightType::Point);
        light.mobility = mobilities[index];
        light.position = Vec3(100.0f * static_cast<float>(index + 1), 0.0f, Near);
        light.attenuationRadius = 2.0f * Near;
    }

    REQUIRE(builder.IsReady());
    auto channels = AssignShadowChannels(scene, allocator);
    REQUIRE(channels);
    scene.shadowChannels = static_cast<Array<int32>&&>(channels.Value());
    auto units = ListBakeWorkUnits(scene, 0, allocator);
    REQUIRE(units);
    // 판마다 1·4·1개와 그림자 하나다.
    constexpr uint32 LightmapUnits = 6;
    REQUIRE(units.Value().Size() == LightmapUnits + 2);
    for (uint32 index = 0; index < LightmapUnits; ++index) {
        CHECK(units.Value()[index].index == index);
        CHECK(units.Value()[index].kind == BakeWorkUnitKind::Lightmap);
        CHECK(units.Value()[index].light == BakeNoIndex);
    }

    auto lightmaps = ListBakeLightmapUnits(scene, allocator);
    REQUIRE(lightmaps);
    REQUIRE(lightmaps.Value().Size() == LightmapUnits);
    for (uint32 index = 0; index < LightmapUnits; ++index) {
        CHECK(lightmaps.Value()[index] == units.Value()[index]);
    }

    const BakeWorkUnit& shadow = units.Value()[LightmapUnits];
    CHECK(shadow.index == LightmapUnits);
    CHECK(shadow.kind == BakeWorkUnitKind::StaticShadow);
    CHECK(shadow.allocation == 1);
    CHECK(shadow.light == BakeNoIndex);
    CHECK(shadow.rect == (BakeTexelRect{0, 0, BakeTileSize + 1, BakeTileSize + 1}));

    // 반지름 20 cm × 4 / 10 cm다.
    const BakeWorkUnit& depthMap = units.Value()[LightmapUnits + 1];
    CHECK(depthMap.index == LightmapUnits + 1);
    CHECK(depthMap.kind == BakeWorkUnitKind::ShadowDepthMap);
    CHECK(depthMap.allocation == BakeNoIndex);
    CHECK(depthMap.light == 0);
    CHECK(depthMap.rect == (BakeTexelRect{0, 0, 8, 8}));
    scene.shadowChannels[0] = NoShadowMapChannel;
    auto withoutChannel = ListBakeWorkUnits(scene, 0, allocator);
    REQUIRE(withoutChannel);
    REQUIRE(withoutChannel.Value().Size() == LightmapUnits + 1);
    CHECK(withoutChannel.Value()[LightmapUnits].kind == BakeWorkUnitKind::ShadowDepthMap);
    scene.lights[0].castShadow = false;
    auto withoutShadow = ListBakeWorkUnits(scene, 0, allocator);
    REQUIRE(withoutShadow);
    CHECK(withoutShadow.Value().Size() == LightmapUnits);
}

TEST(BakeShadowUnitFile_RoundTripIsExact) {
    SystemAllocator allocator;
    ShadowUnitFixture fixture(allocator);
    Array<uint8> bytes(allocator);
    auto written = WriteBakeShadowUnitFile(fixture.Header(), fixture.Data(), bytes);
    REQUIRE(written);
    CHECK(bytes.Size() <= MaxBakeUnitFileBytes(fixture.Header(), LightCount));
    auto header = ReadBakeUnitFileHeader(bytes.View());
    REQUIRE(header);
    CHECK(header.Value().FindMismatch(fixture.Header()) == BakeUnitFileField::None);
    // 파일 끝만 읽어도 해시를 얻는다.
    REQUIRE(bytes.Size() >= BakeUnitFileMinBytes);
    auto hash = ReadBakeUnitFileHash(
        bytes.View().Slice(bytes.Size() - BakeUnitFileMinBytes, BakeUnitFileMinBytes));
    REQUIRE(hash);
    CHECK(hash.Value() == written.Value());
    CHECK(ReadBakeUnitFileHash(bytes.View().Slice(0, BakeUnitFileMinBytes - 1)).Error() ==
          ErrorCode::CorruptData);

    auto file = ReadBakeShadowUnitFile(bytes.View(), LightCount, allocator);
    REQUIRE(file);
    CHECK(file.Value().hash == written.Value());
    CHECK(fixture.Holds(file.Value().data));

    // 장면의 광원보다 큰 번호와 다른 종류의 파일은 손상이다.
    CHECK(ReadBakeShadowUnitFile(bytes.View(), LightCount - 1, allocator).Error() ==
          ErrorCode::CorruptData);
    CHECK(ReadBakeUnitFile(bytes.View(), allocator).Error() == ErrorCode::CorruptData);
}

TEST(BakeShadowUnitFile_EveryDamagedByteIsFound) {
    SystemAllocator allocator;
    ShadowUnitFixture fixture(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBakeShadowUnitFile(fixture.Header(), fixture.Data(), bytes));
    for (usize index = 0; index < bytes.Size(); ++index) {
        bytes[index] ^= 0x10;
        auto read = ReadBakeShadowUnitFile(bytes.View(), LightCount, allocator);
        // zstd frame에는 뜻이 없는 bit가 있어 읽힐 수 있다. 그때도 내용은 맞아야 한다.
        CHECK((!read ||
               (fixture.Holds(read.Value().data) &&
                read.Value().header.FindMismatch(fixture.Header()) == BakeUnitFileField::None)));
        bytes[index] ^= 0x10;
    }

    for (usize size = 0; size < bytes.Size(); ++size) {
        CHECK(!ReadBakeShadowUnitFile(bytes.View().Slice(0, size), LightCount, allocator));
    }
}

TEST(BakeShadowUnitFile_WriteRejectsWrongData) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    const auto isRejected = [&](auto change) noexcept {
        ShadowUnitFixture fixture(allocator);
        change(fixture);
        auto written = WriteBakeShadowUnitFile(fixture.Header(), fixture.Data(), bytes);
        return !written && written.Error() == ErrorCode::InvalidArgument && bytes.IsEmpty();
    };
    CHECK(isRejected([](ShadowUnitFixture& fixture) noexcept { ++fixture.Header().unit.index; }));
    CHECK(isRejected([](ShadowUnitFixture& fixture) noexcept {
        fixture.Header().unit.kind = BakeWorkUnitKind::Lightmap;
        fixture.Data().unit.kind = BakeWorkUnitKind::Lightmap;
    }));
    CHECK(isRejected([](ShadowUnitFixture& fixture) noexcept {
        fixture.Header().unit.rect.x = 1;
        fixture.Data().unit.rect.x = 1;
    }));
    CHECK(isRejected(
        [](ShadowUnitFixture& fixture) noexcept { fixture.Data().channels[0][1] = 1.5f; }));
    CHECK(isRejected(
        [](ShadowUnitFixture& fixture) noexcept { fixture.Data().channels[0][1] = -0.5f; }));
    // 무관한 광원만 있는 채널에 값이 있거나, 쓰는 채널이 비었다.
    CHECK(isRejected([](ShadowUnitFixture& fixture) noexcept {
        CHECK(static_cast<bool>(
            fixture.Data().channels[1].TryAppend(fixture.Data().channels[0].View())));
    }));
    CHECK(isRejected(
        [](ShadowUnitFixture& fixture) noexcept { fixture.Data().channels[2].Clear(); }));
    CHECK(isRejected([](ShadowUnitFixture& fixture) noexcept {
        fixture.Data().lights[1].light = fixture.Data().lights[0].light;
    }));
}

} // namespace rocks::ignis::test::bake_shadow_unit_tests_file
