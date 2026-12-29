#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeStaticShadow.h>
#include <IgnisCore/Scene/BakeShadowChannels.h>
#include <TestSupport/Test.h>

#include "BakeBruteForceBackend.h"
#include "BakeSerialSplitter.h"
#include "BakeTraceTestScene.h"

namespace rocks::ignis::test {

// 원점 둘레의 정사각형 바닥(z = 0, 위가 앞면) 하나가 라이트맵을 받는 장면이다. 라이트맵 UV의 u는
// +X, v는 +Y다. 해상도가 3 이상이면 둘레 한 texel은 비어 있다.
//
// 예:
//   BakeShadowTestScene scene(64, 62.0f);
//   scene.AddOccluder(-200.0f, 0.0f, -200.0f, 200.0f);
//   scene.AddSun();
//   REQUIRE(scene.Bake());
//   scene.Value(0, x, y) ...
class BakeShadowTestScene {
public:
    static constexpr float OccluderHeight = 50.0f;

    BakeShadowTestScene(uint32 resolution, float halfSize) noexcept
        : builder_(allocator_), data_(allocator_), resolution_(resolution), halfSize_(halfSize) {
        BakeTestMaterial floor;
        BakeTestMaterial blocker;
        blocker.twoSided = true;
        blockerMaterial_ = builder_.AddMaterial(blocker);
        const uint32 instance =
            builder_.AddQuad(Vec3(), Vec3::UnitX() * halfSize, Vec3::UnitY() * halfSize,
                             builder_.AddMaterial(floor));
        BakeScene& scene = builder_.Scene();
        scene.settings.quality = LightBakeQuality::Preview;
        scene.instances[instance].allocation = 0;
        scene.instances[instance].lightmapResolution = resolution;
        BakeMesh& mesh = scene.meshes[scene.instances[instance].mesh];
        CHECK(static_cast<bool>(mesh.lightmapUvs.TryAppend(mesh.uv0.View())));
        BakeAllocation allocation;
        allocation.instance = instance;
        allocation.resolution = resolution;
        CHECK(static_cast<bool>(scene.allocations.TryPushBack(allocation)));
    }

    // x·y 범위를 덮는 수평 판이다.
    void AddOccluder(float minX, float maxX, float minY, float maxY) noexcept {
        AddOccluder(minX, maxX, minY, maxY, OccluderHeight, blockerMaterial_);
    }

    void AddOccluder(float minX, float maxX, float minY, float maxY, float height,
                     uint32 material) noexcept {
        (void)builder_.AddQuad(Vec3(0.5f * (minX + maxX), 0.5f * (minY + maxY), height),
                               Vec3::UnitX() * (0.5f * (maxX - minX)),
                               Vec3::UnitY() * (0.5f * (maxY - minY)), material);
    }

    uint32 AddMaterial(const BakeTestMaterial& material) noexcept {
        return builder_.AddMaterial(material);
    }

    BakeLight& AddStationary(BakeLightType type, const Vec3& position, float radius) noexcept {
        BakeLight& light = builder_.AddLight(type);
        light.mobility = BakeLightMobility::Stationary;
        light.position = position;
        light.direction = -Vec3::UnitZ();
        light.tangent = Vec3::UnitX();
        light.attenuationRadius = radius;
        return light;
    }

    // 바로 위에서 비추는 directional이다.
    BakeLight& AddSun() noexcept {
        return AddStationary(BakeLightType::Directional, Vec3(), 0.0f);
    }

    BakeScene& Scene() noexcept {
        return builder_.Scene();
    }

    // 채널을 배정하고 그림자 단위를 굽는다. 진행량의 합도 확인한다.
    bool Bake(bool isReversed = false) noexcept {
        BakeScene& scene = builder_.Scene();
        auto channels = AssignShadowChannels(scene, allocator_);
        if (!builder_.IsReady() || !channels) {
            return false;
        }

        scene.shadowChannels = static_cast<Array<int32>&&>(channels.Value());
        BakeBruteForceBackend backend(allocator_);
        auto tiles = BakeTileTriangles::TryMake(scene, 0, allocator_);
        if (!tiles || !backend.Prepare(scene, {})) {
            return false;
        }

        const BakeWorkUnit unit = Unit();
        BakeSerialSplitter splitter(isReversed);
        auto data = BakeStaticShadow(scene, unit, tiles.Value(), backend, splitter, {}, allocator_);
        if (!data) {
            return false;
        }

        CHECK(splitter.Work() == MeasureBakeShadowWork(scene, unit));
        occluderRays_ = backend.OccluderRays();
        data_ = static_cast<BakeShadowUnitData&&>(data.Value());
        return true;
    }

    BakeWorkUnit Unit() const noexcept {
        BakeWorkUnit unit;
        unit.index = 1;
        unit.rect = BakeTexelRect{0, 0, resolution_, resolution_};
        unit.kind = BakeWorkUnitKind::StaticShadow;
        return unit;
    }

    const BakeShadowUnitData& Data() const noexcept {
        return data_;
    }

    uint64 OccluderRays() const noexcept {
        return occluderRays_;
    }

    float Value(uint32 channel, uint32 x, uint32 y) const noexcept {
        return data_.channels[channel][static_cast<usize>(y) * resolution_ + x];
    }

    bool HasMargin(uint32 texel) const noexcept {
        return Margin() != 0 && (texel == 0 || texel == resolution_ - 1);
    }

    // texel 가운데의 장면 좌표(x나 y)다.
    float CenterOf(uint32 texel) const noexcept {
        return (static_cast<float>(texel) - static_cast<float>(Margin()) + 0.5f) * TexelSize() -
               halfSize_;
    }

    float TexelSize() const noexcept {
        return 2.0f * halfSize_ / static_cast<float>(resolution_ - 2 * Margin());
    }

    Allocator& Memory() noexcept {
        return allocator_;
    }

private:
    uint32 Margin() const noexcept {
        constexpr uint32 PaddedResolution = 3;
        return resolution_ >= PaddedResolution ? 1 : 0;
    }

    SystemAllocator allocator_;
    BakeTraceTestScene builder_;
    BakeShadowUnitData data_;
    uint32 resolution_;
    float halfSize_;
    uint32 blockerMaterial_ = 0;
    uint64 occluderRays_ = 0;
};

} // namespace rocks::ignis::test
