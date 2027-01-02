#include "ExtractState.h"
#include "SharedSurfaces.h"

#include <Base/NumericLimits.h>

namespace rocks::bake_extract {

namespace SharedSurfaces_cpp {

namespace {

constexpr uint32 NoSurface = NumericLimits<uint32>::Max();

Result<void> Fill(Array<uint32>& values, usize count) noexcept {
    if (auto resized = values.TryResize(count); !resized) {
        return resized;
    }

    for (uint32& value : values) {
        value = NoSurface;
    }

    return Result<void>::Success();
}

} // namespace

} // namespace SharedSurfaces_cpp

SharedSurfaces::SharedSurfaces(ExtractState& state, const BakeScene& scene) noexcept
    : state_(state), scene_(scene), surfaces_(state.allocator), meshSurfaces_(state.allocator),
      componentSurfaces_(state.allocator), isReported_(state.allocator) {
}

Result<void> SharedSurfaces::Start() noexcept {
    using namespace SharedSurfaces_cpp;
    if (auto filled = Fill(meshSurfaces_, scene_.meshes.Size()); !filled) {
        return filled;
    }

    if (auto filled = Fill(componentSurfaces_, state_.meshComponents.Size()); !filled) {
        return filled;
    }

    return isReported_.TryResize(state_.materials.Size());
}

Result<uint32> SharedSurfaces::OwnerOf(uint32 component, const BakeInstance& instance) noexcept {
    using namespace SharedSurfaces_cpp;
    const MeshComponent& owner = state_.meshComponents[component];
    if (!owner.isSaved) {
        return Result<uint32>::Success(BakeOwnSurface);
    }

    // 묶음 하나의 인스턴스는 메시와 머티리얼이 같으므로 한 번만 찾는다.
    uint32& number = componentSurfaces_[component];
    if (number == NoSurface) {
        bool isNew = false;
        auto found = Find(instance, owner.skyOnly, isNew);
        if (!found) {
            return found;
        }

        number = found.Value();
        if (isNew) {
            return Result<uint32>::Success(BakeOwnSurface);
        }
    }

    Surface& surface = surfaces_[number];
    if (!surface.isBorrowed) {
        surface.isBorrowed = true;
        const usize sections = scene_.meshes[instance.mesh].sections.Size();
        if (auto reported = ReportBorrowed(surface, static_cast<uint32>(sections)); !reported) {
            return Result<uint32>::Failure(reported.Error());
        }
    }

    return Result<uint32>::Success(surface.instance);
}

Result<uint32> SharedSurfaces::Find(const BakeInstance& instance, bool isSkyOnly,
                                    bool& isNew) noexcept {
    using namespace SharedSurfaces_cpp;
    uint32& first = meshSurfaces_[instance.mesh];
    for (uint32 number = first; number != NoSurface; number = surfaces_[number].next) {
        const Surface& surface = surfaces_[number];
        if (surface.isSkyOnly == isSkyOnly && HasSameMaterials(surface, instance)) {
            return Result<uint32>::Success(number);
        }
    }

    Surface surface;
    surface.instance = static_cast<uint32>(scene_.instances.Size());
    surface.firstMaterial = instance.firstMaterial;
    surface.isSkyOnly = isSkyOnly;
    surface.next = first;
    if (auto pushed = surfaces_.TryPushBack(surface); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    isNew = true;
    first = static_cast<uint32>(surfaces_.Size() - 1);
    return Result<uint32>::Success(first);
}

bool SharedSurfaces::HasSameMaterials(const Surface& surface,
                                      const BakeInstance& instance) const noexcept {
    const usize sections = scene_.meshes[instance.mesh].sections.Size();
    for (usize section = 0; section < sections; ++section) {
        if (scene_.instanceMaterials[surface.firstMaterial + section] !=
            scene_.instanceMaterials[instance.firstMaterial + section]) {
            return false;
        }
    }

    return true;
}

Result<void> SharedSurfaces::ReportBorrowed(const Surface& surface, uint32 sections) noexcept {
    for (uint32 section = 0; section < sections; ++section) {
        const uint32 combo = scene_.instanceMaterials[surface.firstMaterial + section];
        const MaterialRecord& material = state_.materials[combo];
        if (isReported_[combo] != 0 || material.translation == NoMaterialTranslation) {
            continue;
        }

        const Optional<bake_material::BakeScanSite>& site =
            state_.translations[material.translation]->scan.transform;
        if (!site.HasValue()) {
            continue;
        }

        isReported_[combo] = 1;
        if (auto added = AddMaterialDiagnostic(
                state_, material, IgnisDiagnosticCode::SharedInstanceSurface,
                IgnisDiagnosticSeverity::Info, site.Value().Detail(), site.Value().node);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
