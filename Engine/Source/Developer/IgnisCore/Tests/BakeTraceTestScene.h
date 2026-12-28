#pragma once

#include <Core/Math/Float16.h>
#include <IgnisCore/Scene/BakeSurfaceSize.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Scene/BakeSurfaceChannelInfo.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks::ignis::test {

// 한 값짜리 표면이다. 없는 채널은 무시한다(BakeChannelsOf).
struct BakeTestMaterial {
    BakeBlendMode blendMode = BakeBlendMode::Opaque;
    bool twoSided = false;
    bool castShadowAsMasked = false;
    float opacityClip = 0.5f;
    Vec3 albedo;
    float opacity = 1.0f;
    Vec3 transmission{1.0f, 1.0f, 1.0f};
    Vec3 emissive;
    Vec3 normal{0.0f, 0.0f, 1.0f};
};

// 사각형을 쌓아 광선 시험 장면을 만든다. 사각형 하나가 메시 하나, 인스턴스 하나이고 번호는 넣은
// 순서다.
class BakeTraceTestScene {
public:
    static constexpr uint32 DefaultFlags =
        BakeInstanceFlagBit(BakeInstanceFlags::CastShadow) |
        BakeInstanceFlagBit(BakeInstanceFlags::UseEmissiveForStaticLighting);

    explicit BakeTraceTestScene(Allocator& allocator) noexcept
        : allocator_(&allocator), scene_(allocator) {
    }

    // 표면 번호를 돌려준다. 할당에 실패하면 IsReady가 거짓이 된다(나머지 함수도 같다).
    uint32 AddMaterial(const BakeTestMaterial& material) noexcept {
        const uint32 index = static_cast<uint32>(scene_.materialSurfaces.Size());
        BakeMaterialCombo combo;
        combo.material.value.low = index + 1;
        Check(static_cast<bool>(scene_.materialCombos.TryPushBack(combo)));
        auto added = scene_.materialSurfaces.TryEmplaceBack(*allocator_);
        if (!added) {
            isReady_ = false;
            return index;
        }

        BakeMaterialSurface& surface = *added.Value();
        surface.blendMode = material.blendMode;
        surface.twoSided = material.twoSided;
        surface.castShadowAsMasked = material.castShadowAsMasked;
        surface.opacityClip = material.opacityClip;
        Fill(surface.channels.albedo, material.albedo, 3);
        Fill(surface.channels.opacity, Vec3(material.opacity, 0.0f, 0.0f), 1);
        Fill(surface.channels.transmission, material.transmission, 3);
        Fill(surface.channels.emissive, material.emissive, 3);
        Fill(surface.channels.normal, material.normal, 3);
        return index;
    }

    // 가운데 center, 반변 벡터 halfU·halfV인 사각형이다. 앞면은 Cross(halfU, halfV) 쪽이다.
    uint32 AddQuad(const Vec3& center, const Vec3& halfU, const Vec3& halfV, uint32 material,
                   uint32 flags = DefaultFlags) noexcept {
        const uint32 index = static_cast<uint32>(scene_.instances.Size());
        auto added = scene_.meshes.TryEmplaceBack(*allocator_);
        if (!added) {
            isReady_ = false;
            return index;
        }

        BakeMesh& mesh = *added.Value();
        mesh.asset.value.low = index + 1;
        const Vec3 corners[] = {center - halfU - halfV, center + halfU - halfV,
                                center + halfU + halfV, center - halfU + halfV};
        const Vec2 uvs[] = {Vec2(0.0f, 0.0f), Vec2(1.0f, 0.0f), Vec2(1.0f, 1.0f), Vec2(0.0f, 1.0f)};
        const Vec3 front = Cross(halfU, halfV).NormalizedOr(Vec3::UnitZ());
        const Vec3 tangent = halfU.NormalizedOr(Vec3::UnitX());
        for (uint32 corner = 0; corner < 4; ++corner) {
            Check(static_cast<bool>(mesh.positions.TryPushBack(corners[corner])));
            Check(static_cast<bool>(mesh.normals.TryPushBack(front)));
            Check(static_cast<bool>(
                mesh.tangents.TryPushBack(Vec4(tangent.x, tangent.y, tangent.z, 1.0f))));
            Check(static_cast<bool>(mesh.uv0.TryPushBack(uvs[corner])));
        }

        const uint32 indices[] = {0, 2, 1, 0, 3, 2};
        Check(static_cast<bool>(mesh.indices.TryAppend(Span<const uint32>(indices, 6))));
        Check(static_cast<bool>(mesh.sections.TryPushBack(BakeMeshSection{0, 2})));

        BakeInstance instance;
        instance.key.low = index + 1;
        instance.mesh = index;
        instance.firstMaterial = index;
        instance.flags = flags;
        Check(static_cast<bool>(scene_.instances.TryPushBack(instance)));
        Check(static_cast<bool>(scene_.instanceMaterials.TryPushBack(material)));
        return index;
    }

    // 안쪽을 앞면으로 보는 상자다(여섯 사각형).
    void AddRoom(const Vec3& center, float halfSize, uint32 material,
                 uint32 flags = DefaultFlags) noexcept {
        const Vec3 x = Vec3::UnitX() * halfSize;
        const Vec3 y = Vec3::UnitY() * halfSize;
        const Vec3 z = Vec3::UnitZ() * halfSize;
        (void)AddQuad(center - x, y, z, material, flags);
        (void)AddQuad(center + x, z, y, material, flags);
        (void)AddQuad(center - y, z, x, material, flags);
        (void)AddQuad(center + y, x, z, material, flags);
        (void)AddQuad(center - z, x, y, material, flags);
        (void)AddQuad(center + z, y, x, material, flags);
    }

    BakeLight& AddLight(BakeLightType type) noexcept {
        BakeLight light;
        light.key.low = scene_.lights.Size() + 1;
        light.type = type;
        light.brightness = 1.0f;
        Check(static_cast<bool>(scene_.lights.TryPushBack(static_cast<BakeLight&&>(light))));
        // 채널이 필요한 시험은 AssignShadowChannels로 다시 채운다.
        Check(static_cast<bool>(scene_.shadowChannels.TryPushBack(NoShadowMapChannel)));
        return scene_.lights[scene_.lights.Size() - 1];
    }

    // 여섯 면이 모두 radiance인 하늘이다.
    BakeSky& SetUniformSky(const LinearColor& radiance, BakeLightMobility mobility) noexcept {
        BakeSky sky(*allocator_);
        sky.mobility = mobility;
        sky.resolution = 4;
        for (uint32 texel = 0; texel < 6 * 4 * 4; ++texel) {
            Check(static_cast<bool>(sky.faces.TryPushBack(radiance)));
        }

        scene_.sky.Emplace(static_cast<BakeSky&&>(sky));
        return scene_.sky.Value();
    }

    // instance에 라이트맵 할당을 더한다. 인스턴스 번호 순서로 부른다.
    void AddAllocation(uint32 instance, uint32 resolution, bool isTwoSided) noexcept {
        BakeInstance& target = scene_.instances[instance];
        target.allocation = static_cast<uint32>(scene_.allocations.Size());
        target.lightmapResolution = resolution;
        if (isTwoSided) {
            target.flags |= BakeInstanceFlagBit(BakeInstanceFlags::UseTwoSidedLighting);
        }

        BakeMesh& mesh = scene_.meshes[target.mesh];
        Check(static_cast<bool>(mesh.lightmapUvs.TryAppend(mesh.uv0.View())));
        BakeAllocation allocation;
        allocation.instance = instance;
        allocation.resolution = resolution;
        Check(static_cast<bool>(scene_.allocations.TryPushBack(allocation)));
    }

    // 장면을 파일로 쓸 수 있게 한다. 머티리얼을 모두 더한 뒤에 부른다.
    void MakeWritable() noexcept {
        for (BakeMaterialSurface& surface : scene_.materialSurfaces) {
            MakeWritable(surface);
        }
    }

    BakeScene& Scene() noexcept {
        return scene_;
    }

    bool IsReady() const noexcept {
        return isReady_;
    }

private:
    void Check(bool isDone) noexcept {
        isReady_ = isReady_ && isDone;
    }

    // 값 하나짜리 채널을 파일이 받는 가장 작은 크기로 늘리고, 쓰지 않는 채널을 비운다.
    void MakeWritable(BakeMaterialSurface& surface) noexcept {
        const BakeSurfaceChannelUse use =
            BakeChannelsOf(surface.blendMode, surface.castShadowAsMasked);
        for (const BakeSurfaceChannelInfo& info : BakeSurfaceChannelTable) {
            BakeSurfaceImage& image = surface.channels.*info.image;
            if (!(use.*info.use)) {
                image.values.Clear();
                image.size = 0;
                image.components = 0;
                continue;
            }

            image.size = BakeMaterialSurfaceMinSize;
            const usize pixels = static_cast<usize>(image.size) * image.size;
            for (usize pixel = 1; pixel < pixels; ++pixel) {
                for (uint32 component = 0; component < info.components; ++component) {
                    Check(static_cast<bool>(
                        image.values.TryPushBack(uint16{image.values[component]})));
                }
            }
        }
    }

    void Fill(BakeSurfaceImage& image, const Vec3& value, uint8 components) noexcept {
        image.size = 1;
        image.components = components;
        const float values[] = {value.x, value.y, value.z};
        for (uint8 component = 0; component < components; ++component) {
            Check(static_cast<bool>(
                image.values.TryPushBack(Float16::FromFloat(values[component]).bits)));
        }
    }

    Allocator* allocator_;
    BakeScene scene_;
    bool isReady_ = true;
};

} // namespace rocks::ignis::test
