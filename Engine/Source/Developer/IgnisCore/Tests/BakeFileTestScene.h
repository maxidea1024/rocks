#pragma once

#include <IgnisCore/Scene/BakeShadowChannels.h>

#include "BakeTraceTestScene.h"

namespace rocks::ignis::test {

// 파일로 쓸 수 있는(ValidateBakeScene을 통과하는) 작은 장면이다. 색이 있는 방 안에 작은 판이
// 여럿 있고 판마다 라이트맵 할당이 하나 있다. 판 하나는 양면이고 유리도 하나 있다.
class BakeFileTestScene {
public:
    static constexpr uint32 PlateResolution = 5;
    static constexpr float RoomHalfSize = 100.0f;
    // 장면마다 마지막 단위는 볼륨 단위다.
    static constexpr uint32 VolumeUnits = 1;

    BakeFileTestScene(uint32 plateCount, uint32 samples, Allocator& allocator) noexcept
        : builder_(allocator) {
        BakeTestMaterial wall;
        wall.albedo = Vec3(0.75f, 0.5f, 0.25f);
        wall.emissive = Vec3(0.125f, 0.0f, 0.25f);
        wallMaterial_ = builder_.AddMaterial(wall);
        BakeTestMaterial glass;
        glass.blendMode = BakeBlendMode::Translucent;
        glass.transmission = Vec3(0.5f, 0.75f, 1.0f);
        glassMaterial_ = builder_.AddMaterial(glass);
        builder_.AddRoom(Vec3(), RoomHalfSize, wallMaterial_);
        (void)builder_.AddQuad(Vec3(0.0f, 0.0f, 20.0f), Vec3::UnitX() * 50.0f,
                               Vec3::UnitY() * 50.0f, glassMaterial_);
        for (uint32 plate = 0; plate < plateCount; ++plate) {
            constexpr float Spacing = 7.0f;
            constexpr float HalfSize = 3.0f;
            const float along = -80.0f + Spacing * static_cast<float>(plate);
            AddPlate(Vec3(along, 0.0f, PlateHeight), HalfSize, PlateResolution, plate == 0);
        }

        BakeLight& light = builder_.AddLight(BakeLightType::Point);
        light.position = Vec3(20.0f, 10.0f, 60.0f);
        light.attenuationRadius = 500.0f;
        light.brightness = 1000.0f;
        BakeScene& scene = builder_.Scene();
        // 방 전체가 거친 볼륨 셀 하나에 들어 볼륨 단위는 하나다.
        Check(static_cast<bool>(scene.bakedLevels.TryPushBack(0u)));
        scene.settings.seed = 77;
        scene.settings.maxBounces = 2;
        // 가장 싼 잡음 제거기다. Oidn은 그 시험이 따로 본다.
        scene.settings.denoiser = LightBakeDenoiser::FireflyRemover;
        scene.settings.giSamples = static_cast<int32>(samples);
        builder_.MakeWritable();
    }

    // 바로 아래를 비추는 Static directional 광원을 더한다. 방 안에는 닿지 않는다.
    void AddSun() noexcept {
        BakeLight& light = builder_.AddLight(BakeLightType::Directional);
        light.direction = -Vec3::UnitZ();
        light.brightness = 10.0f;
    }

    // 라이트맵이 있는 판을 더한다. 할당 번호는 더한 순서다.
    void AddPlate(const Vec3& center, float halfSize, uint32 resolution, bool isTwoSided) noexcept {
        const uint32 instance = builder_.AddQuad(center, Vec3::UnitX() * halfSize,
                                                 Vec3::UnitY() * halfSize, wallMaterial_);
        builder_.AddAllocation(instance, resolution, isTwoSided);
    }

    // +X쪽 절반이 막힌 상자 안에 든 판이다. 상자 안의 표본은 뒷면만 만나 무효다. 라이트맵 UV는
    // 할당의 아래쪽(V가 작은) 절반만 쓴다. cover는 판의 반지름에 대한 상자의 반지름이다.
    void AddHalfBuriedPlate(const Vec3& center, float halfSize, uint32 resolution,
                            float cover = 1.05f) noexcept {
        AddPlate(center, halfSize, resolution, false);
        BakeScene& scene = builder_.Scene();
        const BakeInstance& plate = scene.instances[scene.instances.Size() - 1];
        for (Vec2& uv : scene.meshes[plate.mesh].lightmapUvs) {
            uv.y *= 0.5f;
        }

        // 크기가 음수면 면이 바깥을 본다.
        builder_.AddRoom(center + Vec3::UnitX() * halfSize, -halfSize * cover, wallMaterial_);
    }

    // 판들과 광원 사이를 유리 layers겹으로 덮는다. 투과 층 상한(8)을 넘기면 광선마다 넘친 것으로
    // 세므로 worker가 IGN022를 남긴다.
    void AddGlassStack(uint32 layers) noexcept {
        for (uint32 layer = 0; layer < layers; ++layer) {
            const float height = PlateHeight + 5.0f + static_cast<float>(layer);
            (void)builder_.AddQuad(Vec3(-10.0f, 0.0f, height), Vec3::UnitX() * 80.0f,
                                   Vec3::UnitY() * 10.0f, glassMaterial_);
        }
    }

    // 광원을 면적 그림자를 쓰는 Stationary rect로 바꾸고 채널을 배정한다. 판마다 그림자 단위가 하나
    // 생긴다. 표본이 적어 값에 잡음이 많다.
    void UseStationaryPanel(bool hasAreaShadow = true) noexcept {
        BakeScene& scene = builder_.Scene();
        BakeLight& light = scene.lights[0];
        light.type = BakeLightType::Rect;
        light.mobility = BakeLightMobility::Stationary;
        light.direction = -Vec3::UnitZ();
        light.tangent = Vec3::UnitX();
        light.sourceWidth = 60.0f;
        light.sourceHeight = 40.0f;
        light.useAreaShadowsForStationaryLight = hasAreaShadow;
        scene.settings.stationaryLightShadowSamples = 7;
        auto channels = AssignShadowChannels(scene, scene.lights.GetAllocator());
        Check(static_cast<bool>(channels));
        if (channels) {
            scene.shadowChannels = static_cast<Array<int32>&&>(channels.Value());
        }
    }

    // 하늘을 Stationary로 두어 라이트맵에 하늘 가림 층이 생긴다. 방이 막혀 있어 빛은 닿지 않는다.
    void SetStationarySky() noexcept {
        (void)builder_.SetUniformSky(LinearColor(0.5f, 0.75f, 1.0f, 1.0f),
                                     BakeLightMobility::Stationary);
    }

    // 판과 광원 사이를 반쯤 덮는 불투명한 판이다. 유리는 정적 그림자를 만들지 않는다.
    void AddBlocker(float height) noexcept {
        (void)builder_.AddQuad(Vec3(0.0f, 0.0f, height), Vec3::UnitX() * 15.0f,
                               Vec3::UnitY() * 15.0f, wallMaterial_);
    }

    BakeScene& Scene() noexcept {
        return builder_.Scene();
    }

    bool IsReady() const noexcept {
        return isReady_ && builder_.IsReady();
    }

private:
    void Check(bool isDone) noexcept {
        isReady_ = isReady_ && isDone;
    }

    static constexpr float PlateHeight = -40.0f;

    BakeTraceTestScene builder_;
    uint32 wallMaterial_ = 0;
    uint32 glassMaterial_ = 0;
    bool isReady_ = true;
};

} // namespace rocks::ignis::test
