#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <IgnisCore/Scene/BakeShadowChannels.h>
#include <IgnisCore/Scene/BakeSurfaceChannelInfo.h>
#include <IgnisCore/Scene/BakeSurfaceSize.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <StaticLightingTypes/LightBakeWorldSettings.h>
#include "BakeSurfaceCheck.h"

// BakeScene 내용 검사(Docs/Design/Ignis 14.8.3절): 정렬·중복, 번호 범위, 상호 참조, 길이, 값 범위,
// 표면(14.9.6절), 그림자 채널(14.11.2절).
namespace rocks {

namespace {

namespace bake_scene_validate {

Result<void> Invalid() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// (key, subIndex, lod) 순서에서 left가 right보다 앞인지다.
bool InstanceLess(const BakeInstance& left, const BakeInstance& right) noexcept {
    if (left.key != right.key) {
        return LightBakeKeyLess(left.key, right.key);
    }

    if (left.subIndex != right.subIndex) {
        return left.subIndex < right.subIndex;
    }

    return left.lod < right.lod;
}

bool MeshLess(const BakeMesh& left, const BakeMesh& right) noexcept {
    if (left.asset != right.asset) {
        return GuidLess(left.asset.value, right.asset.value);
    }

    if (left.variant != right.variant) {
        return left.variant < right.variant;
    }

    return left.lod < right.lod;
}

// values가 key 순으로 엄격히 늘어나는지다(같은 키 둘은 거부).
template <class T>
bool KeysStrictlyIncrease(const Array<T>& values) noexcept {
    for (usize index = 1; index < values.Size(); ++index) {
        if (!LightBakeKeyLess(values[index - 1].key, values[index].key)) {
            return false;
        }
    }

    return true;
}

bool LengthMatches(usize length, usize vertices, bool mayBeEmpty) noexcept {
    return length == vertices || (mayBeEmpty && length == 0);
}

Result<void> ValidateMesh(const BakeMesh& mesh) noexcept {
    const usize vertices = mesh.positions.Size();
    if (!LengthMatches(mesh.normals.Size(), vertices, false) ||
        !LengthMatches(mesh.tangents.Size(), vertices, false) ||
        !LengthMatches(mesh.uv0.Size(), vertices, false) ||
        !LengthMatches(mesh.lightmapUvs.Size(), vertices, true) ||
        !LengthMatches(mesh.colors.Size(), vertices, true) || mesh.indices.Size() % 3 != 0) {
        return Invalid();
    }

    for (const uint32 index : mesh.indices) {
        if (index >= vertices) {
            return Invalid();
        }
    }

    const uint64 triangles = mesh.indices.Size() / 3;
    for (const BakeMeshSection& section : mesh.sections) {
        if (section.firstIndex % 3 != 0) {
            return Invalid();
        }

        const uint64 first = section.firstIndex / 3;
        if (first > triangles || section.triangleCount > triangles - first) {
            return Invalid();
        }
    }

    return Result<void>::Success();
}

// 위치·방향과 닿는 범위가 유한한 수이고 원뿔이 반구보다 좁은지다. 깊이 맵의 투영과 경계 구가 이
// 값을 나눗수로 쓴다.
bool HasValidReach(const BakeLight& light) noexcept {
    constexpr float RightAngle = 90.0f;
    return light.position.IsFinite() && light.positionRemainder.IsFinite() &&
           light.direction.IsFinite() && light.tangent.IsFinite() &&
           math::IsFinite(light.attenuationRadius) && light.attenuationRadius >= 0.0f &&
           light.outerConeAngle >= 0.0f && light.outerConeAngle < RightAngle;
}

Result<void> ValidateLight(const BakeLight& light) noexcept {
    if (static_cast<uint8>(light.type) > static_cast<uint8>(BakeLightType::Rect) ||
        static_cast<uint8>(light.mobility) > static_cast<uint8>(BakeLightMobility::Stationary) ||
        !(light.brightness >= 0.0f && light.brightness <= NumericLimits<float>::Max()) ||
        !(light.uniformPenumbraSize > 0.0f && light.uniformPenumbraSize <= 1.0f) ||
        !HasValidReach(light)) {
        return Invalid();
    }

    if (light.iesProfile.HasValue()) {
        const BakeIesProfile& profile = light.iesProfile.Value();
        if (profile.width == 0 || profile.height == 0 ||
            profile.values.Size() !=
                static_cast<uint64>(profile.width) * static_cast<uint64>(profile.height)) {
            return Invalid();
        }
    }

    if (light.sourceTexture.HasValue()) {
        const BakeLightImage& image = light.sourceTexture.Value();
        if (light.type != BakeLightType::Rect || image.width == 0 || image.height == 0 ||
            image.texels.Size() !=
                static_cast<uint64>(image.width) * static_cast<uint64>(image.height)) {
            return Invalid();
        }
    }

    return Result<void>::Success();
}

// 길이·범위, 후보가 아닌 광원은 채널 없음, 겹치는 두 광원은 다른 채널이다.
Result<void> ValidateShadowChannels(const BakeScene& scene) noexcept {
    const Array<int32>& channels = scene.shadowChannels;
    if (channels.Size() != scene.lights.Size()) {
        return Invalid();
    }

    for (usize index = 0; index < channels.Size(); ++index) {
        const int32 channel = channels[index];
        if (channel == NoShadowMapChannel) {
            continue;
        }

        if (channel < 0 || channel >= static_cast<int32>(StaticShadowChannelCount) ||
            !IsShadowChannelCandidate(scene.lights[index])) {
            return Invalid();
        }

        for (usize other = 0; other < index; ++other) {
            if (channels[other] == channel &&
                DoBakeLightsOverlap(scene.lights[other], scene.lights[index])) {
                return Invalid();
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateSky(const BakeSky& sky) noexcept {
    constexpr uint64 Faces = 6;
    if (static_cast<uint8>(sky.mobility) > static_cast<uint8>(BakeLightMobility::Stationary) ||
        sky.resolution == 0 ||
        sky.faces.Size() != Faces * sky.resolution * static_cast<uint64>(sky.resolution)) {
        return Invalid();
    }

    return Result<void>::Success();
}

// 재질 공간 표면 한 변의 규칙이다([16, 2048]의 2의 거듭제곱).
bool MaterialSizeValid(uint32 size) noexcept {
    return size >= BakeMaterialSurfaceMinSize && size <= BakeMaterialSurfaceMaxSize &&
           (size & (size - 1)) == 0;
}

Result<void> ValidateMaterialSurface(const BakeMaterialSurface& surface,
                                     const BakeSurfaceChannelUse& instanceChannels) noexcept {
    if (static_cast<uint8>(surface.blendMode) >
        static_cast<uint8>(BakeBlendMode::TranslucentColoredTransmittance)) {
        return Invalid();
    }

    // 유한하지 않은 기준은 표본 비교의 뜻이 없다. 배율은 휘도에 곱하므로 음수도 안 된다.
    const auto isBoost = [](float value) noexcept {
        return value >= 0.0f && value <= NumericLimits<float>::Max();
    };
    if (!math::IsFinite(surface.opacityClip) || !isBoost(surface.diffuseBoost) ||
        !isBoost(surface.emissiveBoost)) {
        return Invalid();
    }

    const BakeSurfaceChannelUse all = BakeChannelsOf(surface.blendMode, surface.castShadowAsMasked);
    if (instanceChannels.Without(all).HasAny()) {
        return Invalid();
    }

    // 인스턴스 공간 채널의 값은 instanceSurfaces에만 있다.
    const BakeSurfaceChannelUse use = all.Without(instanceChannels);
    for (const BakeSurfaceChannelInfo& info : BakeSurfaceChannelTable) {
        const BakeSurfaceImage& image = surface.channels.*info.image;
        const bool present = use.*info.use;
        if ((present && !MaterialSizeValid(image.size)) ||
            !bake_surface_check::ImageValid(image, present, info.components,
                                            BakeSurfaceSampling::Grid)) {
            return Invalid();
        }
    }

    return Result<void>::Success();
}

// scene의 instance·section(인스턴스 공간 채널이 있는 조합 combo를 쓴다)의 표면이 규칙에 맞는지
// 본다.
Result<void> ValidateInstanceSurface(const BakeScene& scene, const BakeInstanceSurface& surface,
                                     usize instance, usize section, uint32 combo) noexcept {
    if (surface.instance != instance || surface.section != section) {
        return Invalid();
    }

    const BakeInstance& owner = scene.instances[instance];
    const bool grid = owner.allocation != BakeNoAllocation;
    const BakeSurfaceSampling sampling =
        grid ? BakeSurfaceSampling::Grid : BakeSurfaceSampling::Vertex;
    const usize size = grid ? BakeInstanceGridSize(scene.allocations[owner.allocation].resolution)
                            : scene.meshes[owner.mesh].positions.Size();
    if (surface.sampling != sampling) {
        return Invalid();
    }

    const BakeSurfaceChannelUse& use = scene.materialCombos[combo].instanceChannels;
    for (const BakeSurfaceChannelInfo& info : BakeSurfaceChannelTable) {
        const BakeSurfaceImage& image = surface.channels.*info.image;
        const bool present = use.*info.use;
        if ((present && image.size != size) ||
            !bake_surface_check::ImageValid(image, present, info.components, sampling)) {
            return Invalid();
        }
    }

    return Result<void>::Success();
}

// 표면을 빌리는 인스턴스가 빌려 준 쪽과 같은 표면을 쓸 수 있는지 본다.
bool CanBorrowSurface(const BakeScene& scene, const BakeInstance& borrower) noexcept {
    if (borrower.surfaceInstance >= scene.instances.Size()) {
        return false;
    }

    const BakeInstance& lender = scene.instances[borrower.surfaceInstance];
    if (lender.surfaceInstance != BakeOwnSurface || lender.allocation != BakeNoAllocation ||
        borrower.allocation != BakeNoAllocation || lender.mesh != borrower.mesh ||
        lender.lod != borrower.lod) {
        return false;
    }

    const usize sections = scene.meshes[borrower.mesh].sections.Size();
    for (usize section = 0; section < sections; ++section) {
        if (scene.instanceMaterials[lender.firstMaterial + section] !=
            scene.instanceMaterials[borrower.firstMaterial + section]) {
            return false;
        }
    }

    return true;
}

// 표면 배열 둘을 검사한다. 조합·메시·인스턴스·할당 검사를 통과한 뒤에 부른다(번호를 믿는다).
Result<void> ValidateSurfaces(const BakeScene& scene) noexcept {
    if (scene.materialSurfaces.Size() != scene.materialCombos.Size()) {
        return Invalid();
    }

    for (usize combo = 0; combo < scene.materialCombos.Size(); ++combo) {
        if (auto valid = ValidateMaterialSurface(scene.materialSurfaces[combo],
                                                 scene.materialCombos[combo].instanceChannels);
            !valid) {
            return valid;
        }
    }

    usize next = 0;
    for (usize instance = 0; instance < scene.instances.Size(); ++instance) {
        const BakeInstance& owner = scene.instances[instance];
        if (owner.surfaceInstance != BakeOwnSurface) {
            if (!CanBorrowSurface(scene, owner)) {
                return Invalid();
            }

            continue;
        }

        const usize sections = scene.meshes[owner.mesh].sections.Size();
        for (usize section = 0; section < sections; ++section) {
            const uint32 combo = scene.instanceMaterials[owner.firstMaterial + section];
            if (!scene.materialCombos[combo].instanceChannels.HasAny()) {
                continue;
            }

            if (next >= scene.instanceSurfaces.Size()) {
                return Invalid();
            }

            if (auto valid = ValidateInstanceSurface(scene, scene.instanceSurfaces[next], instance,
                                                     section, combo);
                !valid) {
                return valid;
            }

            ++next;
        }
    }

    return next == scene.instanceSurfaces.Size() ? Result<void>::Success() : Invalid();
}

bool ShapeKindValid(const VolumeShape& shape) noexcept {
    return static_cast<uint8>(shape.kind) <= static_cast<uint8>(VolumeShapeKind::Capsule);
}

} // namespace bake_scene_validate

} // namespace

Result<void> ValidateBakeScene(const BakeScene& scene) noexcept {
    if (ValidateLightBakeWorldSettings(LightBakeWorldSettingsFrom(scene.settings)) !=
        LightBakeWorldSettingsField::None) {
        return bake_scene_validate::Invalid();
    }

    for (usize index = 1; index < scene.materialCombos.Size(); ++index) {
        if (!GuidLess(scene.materialCombos[index - 1].material.value,
                      scene.materialCombos[index].material.value)) {
            return bake_scene_validate::Invalid();
        }
    }

    for (usize index = 0; index < scene.meshes.Size(); ++index) {
        if (index > 0 &&
            !bake_scene_validate::MeshLess(scene.meshes[index - 1], scene.meshes[index])) {
            return bake_scene_validate::Invalid();
        }

        if (auto mesh = bake_scene_validate::ValidateMesh(scene.meshes[index]); !mesh) {
            return mesh;
        }
    }

    const usize instanceCount = scene.instances.Size();
    const usize allocationCount = scene.allocations.Size();
    // 인스턴스 section 머티리얼은 인스턴스 순서대로 빈틈없이 잇는다.
    uint64 nextMaterial = 0;
    for (usize index = 0; index < instanceCount; ++index) {
        const BakeInstance& instance = scene.instances[index];
        if (index > 0 && !bake_scene_validate::InstanceLess(scene.instances[index - 1], instance)) {
            return bake_scene_validate::Invalid();
        }

        if (instance.mesh >= scene.meshes.Size() ||
            (instance.flags & ~BakeInstanceKnownFlags) != 0 ||
            instance.firstMaterial != nextMaterial) {
            return bake_scene_validate::Invalid();
        }

        nextMaterial += scene.meshes[instance.mesh].sections.Size();

        // 인스턴스가 가리키는 할당은 그 인스턴스를 가리키고 해상도가 같다.
        if (instance.allocation != BakeNoAllocation &&
            (instance.allocation >= allocationCount ||
             scene.allocations[instance.allocation].instance != index ||
             scene.allocations[instance.allocation].resolution != instance.lightmapResolution)) {
            return bake_scene_validate::Invalid();
        }
    }

    for (usize index = 1; index < scene.bakedLevels.Size(); ++index) {
        if (scene.bakedLevels[index - 1] >= scene.bakedLevels[index]) {
            return bake_scene_validate::Invalid();
        }
    }

    if (nextMaterial != scene.instanceMaterials.Size()) {
        return bake_scene_validate::Invalid();
    }

    for (const uint32 combo : scene.instanceMaterials) {
        if (combo >= scene.materialCombos.Size()) {
            return bake_scene_validate::Invalid();
        }
    }

    for (usize index = 0; index < allocationCount; ++index) {
        const BakeAllocation& allocation = scene.allocations[index];
        if (index > 0 && scene.allocations[index - 1].instance >= allocation.instance) {
            return bake_scene_validate::Invalid();
        }

        // 할당이 가리키는 인스턴스는 이 할당을 가리킨다.
        if (allocation.instance >= instanceCount ||
            scene.instances[allocation.instance].allocation != index) {
            return bake_scene_validate::Invalid();
        }
    }

    if (auto surfaces = bake_scene_validate::ValidateSurfaces(scene); !surfaces) {
        return surfaces;
    }

    if (!bake_scene_validate::KeysStrictlyIncrease(scene.lights) ||
        !bake_scene_validate::KeysStrictlyIncrease(scene.importanceVolumes) ||
        !bake_scene_validate::KeysStrictlyIncrease(scene.densityVolumes) ||
        !bake_scene_validate::KeysStrictlyIncrease(scene.portals)) {
        return bake_scene_validate::Invalid();
    }

    for (const BakeLight& light : scene.lights) {
        if (auto valid = bake_scene_validate::ValidateLight(light); !valid) {
            return valid;
        }
    }

    if (auto valid = bake_scene_validate::ValidateShadowChannels(scene); !valid) {
        return valid;
    }

    if (scene.sky.HasValue()) {
        if (auto valid = bake_scene_validate::ValidateSky(scene.sky.Value()); !valid) {
            return valid;
        }
    }

    for (const BakeImportanceVolume& volume : scene.importanceVolumes) {
        if (!bake_scene_validate::ShapeKindValid(volume.shape)) {
            return bake_scene_validate::Invalid();
        }
    }

    for (const BakeDensityVolume& volume : scene.densityVolumes) {
        if (!bake_scene_validate::ShapeKindValid(volume.shape) ||
            volume.allowedMipLevelMin > volume.allowedMipLevelMax ||
            volume.allowedMipLevelMax > BakeDensityVolumeMaxMipLevel) {
            return bake_scene_validate::Invalid();
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
