#include <IgnisCore/Scene/BakeSceneFile.h>
#include <StaticLightingTypes/LightBakeWorldSettings.h>

// BakeScene 내용 검사(Docs/Design/Ignis 14.8.3절): 정렬·중복, 번호 범위, 상호 참조, 길이, 값 범위.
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

Result<void> ValidateLight(const BakeLight& light) noexcept {
    if (static_cast<uint8>(light.type) > static_cast<uint8>(BakeLightType::Rect) ||
        static_cast<uint8>(light.mobility) > static_cast<uint8>(BakeLightMobility::Stationary) ||
        static_cast<uint8>(light.intensityUnits) > static_cast<uint8>(BakeLightUnits::Nits)) {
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

        // 인스턴스가 가리키는 할당은 그 인스턴스를 가리킨다.
        if (instance.allocation != BakeNoAllocation &&
            (instance.allocation >= allocationCount ||
             scene.allocations[instance.allocation].instance != index)) {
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
