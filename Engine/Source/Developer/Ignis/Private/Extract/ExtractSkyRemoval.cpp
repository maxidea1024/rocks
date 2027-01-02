#include "ExtractState.h"

#include <Base/NumericLimits.h>

// 하늘 전용 인스턴스를 장면에서 떼어 내는 단계다(Docs/Design/Ignis 14.12.5절 "한 장면으로 조립하고
// 떼어 낸다", 결정 IGD87). 라이트맵을 굽는 worker는 하늘 전용 기하를 보지 않는다.
namespace rocks::bake_extract {

namespace extract_sky_removal {

namespace {

constexpr uint32 Removed = NumericLimits<uint32>::Max();

// 옛 번호마다 새 번호다. Removed면 뺀다.
class Renumbering {
public:
    explicit Renumbering(Allocator& allocator) noexcept : numbers_(allocator) {
    }

    // 모두 빼는 상태로 시작한다.
    Result<void> Start(usize count) noexcept {
        if (auto resized = numbers_.TryResize(count); !resized) {
            return resized;
        }

        for (uint32& number : numbers_) {
            number = Removed;
        }

        return Result<void>::Success();
    }

    void Keep(uint32 index) noexcept {
        numbers_[index] = 0;
    }

    // Keep을 다 부른 뒤 순서를 지키며 번호를 매긴다.
    void Number() noexcept {
        uint32 next = 0;
        for (uint32& number : numbers_) {
            if (number != Removed) {
                number = next++;
            }
        }
    }

    bool IsKept(usize index) const noexcept {
        return numbers_[index] != Removed;
    }

    uint32 operator[](uint32 index) const noexcept {
        return numbers_[index];
    }

    // 뺀 자리를 메운다. 비어 있는 배열(막힌 장면의 표면·지문)은 그대로 둔다.
    template <typename T>
    void Compact(Array<T>& values) const noexcept {
        usize kept = 0;
        for (usize index = 0; index < values.Size(); ++index) {
            if (!IsKept(index)) {
                continue;
            }

            if (kept != index) {
                values[kept] = Move(values[index]);
            }

            ++kept;
        }

        while (values.Size() > kept) {
            (void)values.TryPopBack();
        }
    }

private:
    Array<uint32> numbers_;
};

// 인스턴스의 머티리얼 칸 수다(section마다 하나).
uint32 SectionCount(const BakeScene& scene, const BakeInstance& instance) noexcept {
    return static_cast<uint32>(scene.meshes[instance.mesh].sections.Size());
}

// 남는 인스턴스가 쓰는 메시·조합·머티리얼 칸을 남긴다.
void KeepUsed(const BakeScene& scene, const Renumbering& instances, Renumbering& meshes,
              Renumbering& combos, Renumbering& slots) noexcept {
    for (usize number = 0; number < scene.instances.Size(); ++number) {
        if (!instances.IsKept(number)) {
            continue;
        }

        const BakeInstance& instance = scene.instances[number];
        meshes.Keep(instance.mesh);
        for (uint32 section = 0; section < SectionCount(scene, instance); ++section) {
            const uint32 slot = instance.firstMaterial + section;
            slots.Keep(slot);
            combos.Keep(scene.instanceMaterials[slot]);
        }
    }
}

void RemoveSurfaces(BakeScene& scene, const Renumbering& instances) noexcept {
    usize kept = 0;
    for (usize index = 0; index < scene.instanceSurfaces.Size(); ++index) {
        BakeInstanceSurface& surface = scene.instanceSurfaces[index];
        if (!instances.IsKept(surface.instance)) {
            continue;
        }

        surface.instance = instances[surface.instance];
        if (kept != index) {
            scene.instanceSurfaces[kept] = Move(surface);
        }

        ++kept;
    }

    while (scene.instanceSurfaces.Size() > kept) {
        (void)scene.instanceSurfaces.TryPopBack();
    }
}

// 하늘 전용이던 모양이 빠져 비는 모양 번호를 메운다. 메시는 에셋, 모양, LOD 순서다.
void NumberVariants(Array<BakeMesh>& meshes) noexcept {
    uint32 before = 0;
    for (usize index = 0; index < meshes.Size(); ++index) {
        BakeMesh& mesh = meshes[index];
        const uint32 original = mesh.variant;
        const bool sameAsset = index > 0 && meshes[index - 1].asset == mesh.asset;
        const uint32 last = sameAsset ? meshes[index - 1].variant : 0;
        if (original != 0) {
            mesh.variant = sameAsset && original == before ? last : last + 1;
        }

        before = original;
    }
}

} // namespace

} // namespace extract_sky_removal

Result<void> RemoveSkyOnly(ExtractState& state, BakeExtractResult& out) noexcept {
    using namespace extract_sky_removal;
    BakeScene& scene = out.scene;
    if (!state.CapturesSky()) {
        return Result<void>::Success();
    }

    constexpr uint32 SkyCaptureBit = BakeInstanceFlagBit(BakeInstanceFlags::SkyCapture);
    for (BakeInstance& instance : scene.instances) {
        instance.flags &= ~SkyCaptureBit;
    }

    Renumbering instances(state.allocator);
    Renumbering meshes(state.allocator);
    Renumbering combos(state.allocator);
    Renumbering slots(state.allocator);
    if (!instances.Start(scene.instances.Size()) || !meshes.Start(scene.meshes.Size()) ||
        !combos.Start(scene.materialCombos.Size()) ||
        !slots.Start(scene.instanceMaterials.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 number = 0; number < state.instanceOrder.Size(); ++number) {
        const InstanceRecord& record = state.instances[state.instanceOrder[number]];
        if (!state.meshComponents[record.component].skyOnly) {
            instances.Keep(number);
        }
    }

    KeepUsed(scene, instances, meshes, combos, slots);
    instances.Number();
    meshes.Number();
    combos.Number();
    uint32 nextSlot = 0;
    for (usize number = 0; number < scene.instances.Size(); ++number) {
        if (!instances.IsKept(number)) {
            continue;
        }

        BakeInstance& instance = scene.instances[number];
        instance.firstMaterial = nextSlot;
        nextSlot += SectionCount(scene, instance);
        instance.mesh = meshes[instance.mesh];
        // 하늘 전용 인스턴스는 표면을 빌려 주지 않으므로 빌려 준 쪽도 남는다.
        if (instance.surfaceInstance != BakeOwnSurface) {
            instance.surfaceInstance = instances[instance.surfaceInstance];
        }
    }

    for (uint32 slot = 0; slot < scene.instanceMaterials.Size(); ++slot) {
        if (slots.IsKept(slot)) {
            scene.instanceMaterials[slot] = combos[scene.instanceMaterials[slot]];
        }
    }

    for (BakeAllocation& allocation : scene.allocations) {
        allocation.instance = instances[allocation.instance];
    }

    RemoveSurfaces(scene, instances);
    instances.Compact(scene.instances);
    instances.Compact(out.instanceLevels);
    instances.Compact(out.instanceOwners);
    instances.Compact(out.instanceFingerprints);
    slots.Compact(scene.instanceMaterials);
    meshes.Compact(scene.meshes);
    NumberVariants(scene.meshes);
    combos.Compact(scene.materialCombos);
    combos.Compact(scene.materialSurfaces);
    return Result<void>::Success();
}

} // namespace rocks::bake_extract
