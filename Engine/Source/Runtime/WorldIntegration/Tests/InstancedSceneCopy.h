#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Meta/GeneratedType.h>
#include <RenderData/RenderInstanceGroupUpdate.h>
#include <RenderData/RenderInstanceMatrix.h>
#include <RenderData/RenderInstancePayload.h>
#include <RenderData/RenderInstanceSlotFlag.h>
#include <TestSupport/Test.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstanceData.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

// 인스턴스 묶음의 갱신을 렌더러의 장면처럼 받아 적고 컴포넌트와 견주는 시험
// 도구다(Docs/Design/EngineRuntime 43.12절 시험 3–6).
namespace rocks::test::instanced_scene_copy {

inline constexpr float LcgScale = 1.0f / 8388608.0f;

inline Transform RenderAt(double x) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, 0.0, 0.0), Vec3d::One());
}

// 갱신을 받는 장면이다(렌더러 55.3절의 보관을 배열로 옮긴 것).
class SceneCopy {
public:
    struct Slot {
        bool occupied = false;
        // 이 갱신이 이전 변환을 이었는지, 끊었는지다.
        bool cut = false;
        uint32 generation = 0;
        float random = -1.0f;
        render::RenderInstanceMatrix matrix;
        float custom[4] = {};
    };

    explicit SceneCopy(Allocator& allocator) noexcept : slots(allocator) {
    }

    // 계약을 지킨 갱신이면 적용한다.
    bool Apply(const render::RenderInstanceGroupUpdate& update) noexcept {
        const usize count = update.values.slotCount;
        const usize floats = update.values.customDataCount;
        if (floats > 4 || !slots.TryResize(count)) {
            return false;
        }

        for (Slot& slot : slots) {
            slot.cut = false;
        }

        values = update.values;
        return update.all ? ApplyAll(update, floats) : ApplyLists(update, floats);
    }

    Array<Slot> slots;
    render::RenderInstanceGroupValues values;

private:
    bool ApplyAll(const render::RenderInstanceGroupUpdate& update, usize floats) noexcept {
        const render::RenderInstancePayload& all = *update.all;
        const bool sized =
            all.transforms.Size() == slots.Size() && all.randoms.Size() == slots.Size() &&
            all.customData.Size() == slots.Size() * floats &&
            (all.occupied.IsEmpty() || all.occupied.Size() == (slots.Size() + 63) / 64) &&
            (all.generations.IsEmpty() || all.generations.Size() == slots.Size()) &&
            (all.flags.IsEmpty() || all.flags.Size() == slots.Size());
        const bool lists = update.transformSlots.IsEmpty() && update.randomSlots.IsEmpty() &&
                           update.customSlots.IsEmpty() && update.emptied.IsEmpty();
        if (!sized || !lists) {
            return false;
        }

        for (usize at = 0; at < slots.Size(); ++at) {
            Slot& slot = slots[at];
            const bool present =
                all.occupied.IsEmpty() || ((all.occupied[at / 64] >> (at % 64)) & 1u) != 0;
            const uint8 flags = all.flags.IsEmpty() ? update.allFlags : all.flags[at];
            if (present && !slot.occupied && (flags & render::RenderInstanceSlotReset) == 0) {
                // 전에 없던 인스턴스는 새 자리로 와야 한다.
                return false;
            }

            slot.occupied = present;
            slot.cut = flags != 0;
            slot.matrix = all.transforms[at];
            slot.random = all.randoms[at];
            slot.generation =
                all.generations.IsEmpty() ? update.allGeneration : all.generations[at];
            for (usize value = 0; value < floats; ++value) {
                slot.custom[value] = all.customData[at * floats + value];
            }
        }

        return true;
    }

    bool ApplyLists(const render::RenderInstanceGroupUpdate& update, usize floats) noexcept {
        const usize moved = update.transformSlots.Size();
        if (update.transforms.Size() != moved || update.transformFlags.Size() != moved ||
            update.generations.Size() != moved ||
            update.randoms.Size() != update.randomSlots.Size() ||
            update.customData.Size() != update.customSlots.Size() * floats) {
            return false;
        }

        for (const uint32 at : update.emptied) {
            if (at >= slots.Size()) {
                return false;
            }

            slots[at].occupied = false;
        }

        for (usize index = 0; index < moved; ++index) {
            const uint32 at = update.transformSlots[index];
            for (const uint32 gone : update.emptied) {
                if (gone == at) {
                    return false;
                }
            }

            const uint8 flags = update.transformFlags[index];
            if (at >= slots.Size() ||
                (!slots[at].occupied && (flags & render::RenderInstanceSlotReset) == 0)) {
                return false;
            }

            slots[at].occupied = true;
            slots[at].cut = flags != 0;
            slots[at].matrix = update.transforms[index];
            slots[at].generation = update.generations[index];
        }

        for (usize index = 0; index < update.randomSlots.Size(); ++index) {
            const uint32 at = update.randomSlots[index];
            if (at >= slots.Size() || !slots[at].occupied) {
                return false;
            }

            slots[at].random = update.randoms[index];
        }

        for (usize index = 0; index < update.customSlots.Size(); ++index) {
            const uint32 at = update.customSlots[index];
            if (at >= slots.Size() || !slots[at].occupied) {
                return false;
            }

            for (usize value = 0; value < floats; ++value) {
                slots[at].custom[value] = update.customData[index * floats + value];
            }
        }

        return true;
    }
};

inline bool SameMatrix(const render::RenderInstanceMatrix& matrix,
                       const Transform& transform) noexcept {
    const Mat4d expected = transform.ToMatrix();
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 4; ++row) {
            if (matrix.columns[column][row] != static_cast<float>(expected.At(row, column))) {
                return false;
            }
        }
    }

    return true;
}

// 장면의 자리가 컴포넌트의 인스턴스와 모두 같은지다. random은 준 값이 있으면 그것과, 없으면 seed와
// 번호로 구한 것과 견준다.
inline bool SameAsComponent(const SceneCopy& scene,
                            const InstancedStaticMeshComponent& ism) noexcept {
    usize occupied = 0;
    for (const SceneCopy::Slot& slot : scene.slots) {
        occupied += slot.occupied ? 1u : 0u;
    }

    if (occupied != static_cast<usize>(ism.GetInstanceCount())) {
        return false;
    }

    const Span<const float> given = ism.PerInstanceRandoms();
    if (!given.IsEmpty() && given.Size() != occupied) {
        return false;
    }

    const int32 seed = ism.EffectiveRandomSeed();
    uint32 state = static_cast<uint32>(seed);
    for (int32 index = 0; index < ism.GetInstanceCount(); ++index) {
        const PrimitiveInstanceId id = ism.GetInstanceId(index).Value();
        if (id.slot >= scene.slots.Size()) {
            return false;
        }

        state = state * 196314165u + 907633515u;
        const SceneCopy::Slot& slot = scene.slots[id.slot];
        const Transform local = ism.GetInstanceTransform(index).Value();
        const float expected = given.IsEmpty() ? static_cast<float>(state >> 9) * LcgScale
                                               : given[static_cast<usize>(index)];
        if (!slot.occupied || slot.generation != id.generation || slot.random != expected ||
            !SameMatrix(slot.matrix, local)) {
            return false;
        }

        const Span<const float> custom = ism.CustomData(index).Value();
        for (usize value = 0; value < custom.Size(); ++value) {
            if (slot.custom[value] != custom[value]) {
                return false;
            }
        }
    }

    return true;
}

inline Array<InstancedStaticMeshInstanceData> MakeInstances(Allocator& allocator,
                                                            usize count) noexcept {
    Array<InstancedStaticMeshInstanceData> made(allocator);
    CHECK(made.TryResize(count));
    for (usize index = 0; index < made.Size(); ++index) {
        made[index].transform = Transform(
            Rotator<double>(0.0, static_cast<double>(index % 360), 0.0).ToQuaternion(),
            Vec3d(static_cast<double>(index % 256) * 50.0, static_cast<double>(index / 256) * 50.0,
                  static_cast<double>(index % 7)),
            Vec3d(1.0 + static_cast<double>(index % 3), 1.0, 1.0));
    }

    return made;
}

} // namespace rocks::test::instanced_scene_copy
