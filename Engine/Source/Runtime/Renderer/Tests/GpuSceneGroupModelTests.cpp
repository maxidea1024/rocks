#include "InstanceGroupBench.h"

#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <TestSupport/Test.h>

// 무작위로 고친 묶음과 낱개 인스턴스를 단순한 모형과 대조한다(Docs/Design/Renderer 55.8절 시험 2).
// 모형은 자리마다의 값을 그대로 적어 두고, 매 프레임 장면의 값과 장치 버퍼 사본의 모든 행을
// 처음부터 다시 비교한다. 부분 갱신, 비우기, 늘리기, 줄이기, 이전 변환, 행을 다시 주는 시점, 버퍼
// 늘리기를 함께 본다.
using namespace rocks;

namespace gpu_scene_group_model_tests_file {

using render::ElementRange;
using render::RenderInstanceGroup;
using render::RenderInstanceMatrix;
using render::RenderInstancePayload;
using renderer_test::GroupBench;
using renderer_test::GroupBenchFrameSlots;
using renderer_test::GroupLocal;
using renderer_test::GroupUpdate;
using renderer_test::SameLocal;

constexpr uint32 MaxCustom = 6;
constexpr uint32 GroupCount = 6;
constexpr uint32 SingleCount = 12;
constexpr uint32 MaxSlots = 300;

struct ModelSlot {
    bool isOccupied = false;
    RenderInstanceMatrix local;
    RenderInstanceMatrix previous;
    float random = 0.0f;
    float custom[MaxCustom] = {};
    uint32 generation = 0;
};

struct ModelGroup {
    explicit ModelGroup(Allocator& allocator) noexcept : slots(allocator) {
    }

    bool isAlive = false;
    uint32 generation = 0;
    uint32 customCount = 0;
    Mat4d primitive = Mat4d::Identity();
    Mat4d previousPrimitive = Mat4d::Identity();
    Array<ModelSlot> slots;
    // 자리 수가 그대로인 채 이어서 기다린 프레임 수와 그 자리 수다.
    uint32 waited = 0;
    uint32 waitedSlots = 0;
};

struct Model {
    Model(Allocator& allocator, uint64 seed) noexcept
        : allocator(allocator), random(seed), groups(allocator), updates(allocator),
          updateViews(allocator), adds(allocator), removes(allocator), transforms(allocator) {
        for (uint32 index = 0; index < GroupCount; ++index) {
            (void)groups.TryEmplaceBack(allocator);
        }
    }

    double Value(double low, double high) noexcept {
        return low + (high - low) * (random.NextUInt32() / 4294967296.0);
    }

    bool Chance(uint32 percent) noexcept {
        return random.NextUInt32() % 100 < percent;
    }

    float Unit() noexcept {
        return static_cast<float>(Value(0.0, 1.0));
    }

    Mat4d Placement(double range) noexcept {
        const Rotator<double> rotation(Value(-90, 90), Value(-180, 180), Value(-180, 180));
        const Vec3d scale(Chance(25) ? -1.5 : Value(0.5, 2.0), Value(0.5, 2.0), Value(0.5, 2.0));
        return Transform(rotation.ToQuaternion(),
                         Vec3d(Value(-range, range), Value(-range, range), Value(-range, range)),
                         scale)
            .ToMatrix();
    }

    // 묶음 하나의 한 프레임이다.
    void StepGroup(const GroupBench& bench, uint32 row) noexcept {
        ModelGroup& group = groups[row];
        group.previousPrimitive = group.primitive;
        for (ModelSlot& slot : group.slots) {
            slot.previous = slot.local;
        }

        if (group.isAlive && Chance(6)) {
            (void)removes.TryPushBack(renderer_test::GroupId(row, group.generation));
            group.isAlive = false;
            group.slots.Clear();
        }

        if (!group.isAlive) {
            if (!Chance(40)) {
                return;
            }

            group.isAlive = true;
            ++group.generation;
            group.primitive = Placement(1e5);
            group.previousPrimitive = group.primitive;
            // custom 수는 모든 자리를 보내는 갱신만 바꾼다.
            group.customCount = 0;
            group.waited = 0;
            group.waitedSlots = 0;
            (void)adds.TryPushBack(render::RenderInstanceAdd{
                renderer_test::GroupId(row, group.generation), bench.Desc(group.primitive)});
        } else if (Chance(25)) {
            const bool teleport = Chance(30);
            group.primitive = Placement(1e5);
            group.previousPrimitive = teleport ? group.primitive : group.previousPrimitive;
            (void)transforms.TryPushBack(render::RenderInstanceTransform{
                renderer_test::GroupId(row, group.generation), group.primitive,
                group.primitive.GetTranslation(), teleport});
        }

        const uint32 choice = random.NextUInt32() % 100;
        if (choice < 45) {
            StepSlots(row);
        } else if (choice < 65) {
            StepAll(row);
        }
    }

    // 바뀐 자리만 보내는 갱신이다. 자리는 줄지 않는다.
    void StepSlots(uint32 row) noexcept {
        ModelGroup& group = groups[row];
        const uint32 old = static_cast<uint32>(group.slots.Size());
        const uint32 grown = Chance(40) ? old + random.NextUInt32() % 90 : old;
        const uint32 slotCount = grown < MaxSlots ? grown : MaxSlots;
        (void)group.slots.TryResize(slotCount);
        GroupUpdate update(allocator, renderer_test::GroupId(row, group.generation),
                           renderer_test::GroupValues(slotCount, group.customCount));
        const uint32 rate = Chance(30) ? 80 : 10;
        for (uint32 index = 0; index < slotCount; ++index) {
            ModelSlot& slot = group.slots[index];
            if (!Chance(rate)) {
                continue;
            }

            const uint32 action = random.NextUInt32() % 5;
            if (!slot.isOccupied && action != 0) {
                Spawn(update, slot, index, group.customCount);
            } else if (action == 0) {
                // 비어 있던 자리를 비우는 것도 된다.
                GroupUpdate::Push(update.emptied, index);
                slot.isOccupied = false;
            } else if (action == 1) {
                // 같은 packet에서 다시 준 자리다.
                Spawn(update, slot, index, group.customCount);
            } else if (action == 2) {
                slot.random = Unit();
                GroupUpdate::Push(update.randomSlots, index);
                GroupUpdate::Push(update.randoms, slot.random);
            } else if (action == 3) {
                SetCustom(update, slot, index, group.customCount);
            } else {
                const bool teleport = Chance(30);
                slot.local = GroupLocal(Placement(2000.0));
                slot.previous = teleport ? slot.local : slot.previous;
                update.Place(index, slot.local,
                             teleport ? uint8{render::RenderInstanceSlotTeleport} : uint8{0},
                             slot.generation);
            }
        }

        (void)updates.TryPushBack(Move(update));
    }

    void Spawn(GroupUpdate& update, ModelSlot& slot, uint32 index, uint32 customCount) noexcept {
        slot.isOccupied = true;
        slot.local = GroupLocal(Placement(2000.0));
        slot.previous = slot.local;
        slot.random = Unit();
        ++slot.generation;
        update.Spawn(index, slot.local, slot.random, slot.generation);
        SetCustom(update, slot, index, customCount);
    }

    void SetCustom(GroupUpdate& update, ModelSlot& slot, uint32 index,
                   uint32 customCount) noexcept {
        for (uint32 value = 0; value < customCount; ++value) {
            slot.custom[value] = Unit();
        }

        update.Custom(index, Span<const float>(slot.custom, customCount));
    }

    // 모든 자리를 보내는 갱신이다. 자리 수와 custom 수가 바뀔 수 있다.
    void StepAll(uint32 row) noexcept {
        ModelGroup& group = groups[row];
        const uint32 slotCount = random.NextUInt32() % MaxSlots;
        group.customCount = random.NextUInt32() % (MaxCustom + 1);
        auto payload = SharedPtr<RenderInstancePayload>::TryMake(allocator, allocator);
        if (!payload) {
            platform::Fatal("Test payload could not be created");
        }

        RenderInstancePayload& all = *payload.Value();
        (void)all.occupied.TryResize((slotCount + 63) / 64);
        (void)group.slots.TryResize(slotCount);
        for (uint32 index = 0; index < slotCount; ++index) {
            ModelSlot& slot = group.slots[index];
            const bool wasOccupied = slot.isOccupied;
            slot.isOccupied = Chance(85);
            const uint8 flags =
                !wasOccupied || Chance(20)
                    ? uint8{render::RenderInstanceSlotReset}
                    : (Chance(20) ? uint8{render::RenderInstanceSlotTeleport} : uint8{0});
            slot.local = GroupLocal(Placement(2000.0));
            slot.previous = flags != 0 ? slot.local : slot.previous;
            slot.random = Unit();
            ++slot.generation;
            GroupUpdate::Push(all.transforms, slot.local);
            GroupUpdate::Push(all.randoms, slot.random);
            GroupUpdate::Push(all.generations, slot.generation);
            GroupUpdate::Push(all.flags, flags);
            all.occupied[index / 64] |= slot.isOccupied ? uint64{1} << (index % 64) : 0u;
            for (uint32 value = 0; value < group.customCount; ++value) {
                slot.custom[value] = Unit();
                GroupUpdate::Push(all.customData, slot.custom[value]);
            }
        }

        GroupUpdate update(allocator, renderer_test::GroupId(row, group.generation),
                           renderer_test::GroupValues(slotCount, group.customCount));
        update.view.all = Move(payload.Value());
        (void)updates.TryPushBack(Move(update));
    }

    void StepSingle(const GroupBench& bench, uint32 index) noexcept {
        const uint32 row = GroupCount + index;
        const auto id = renderer_test::GroupId(row, singleGeneration[index]);
        if (singleAlive[index] && Chance(15)) {
            (void)removes.TryPushBack(id);
            singleAlive[index] = false;
        }

        if (!singleAlive[index] && Chance(40)) {
            singleAlive[index] = true;
            ++singleGeneration[index];
            (void)adds.TryPushBack(render::RenderInstanceAdd{
                renderer_test::GroupId(row, singleGeneration[index]),
                bench.Desc(Placement(1e5), render::RenderInstanceKind::StaticMesh)});
        }
    }

    render::SceneChangeList Step(const GroupBench& bench) noexcept {
        updates.Clear();
        updateViews.Clear();
        adds.Clear();
        removes.Clear();
        transforms.Clear();
        for (uint32 row = 0; row < GroupCount; ++row) {
            StepGroup(bench, row);
        }

        for (uint32 index = 0; index < SingleCount; ++index) {
            StepSingle(bench, index);
        }

        for (GroupUpdate& update : updates) {
            (void)updateViews.TryPushBack(update.View());
        }

        render::SceneChangeList changes;
        changes.adds = adds.View();
        changes.removes = removes.View();
        changes.transforms = transforms.View();
        changes.instanceGroupUpdates = updateViews.View();
        return changes;
    }

    Allocator& allocator;
    RandomStream random;
    Array<ModelGroup> groups;
    bool singleAlive[SingleCount] = {};
    uint32 singleGeneration[SingleCount] = {};
    Array<GroupUpdate> updates;
    Array<render::RenderInstanceGroupUpdate> updateViews;
    Array<render::RenderInstanceAdd> adds;
    Array<render::RenderInstanceId> removes;
    Array<render::RenderInstanceTransform> transforms;
};

bool SameFloat4(const shader::ShaderFloat4& left, const shader::ShaderFloat4& right) noexcept {
    return left.x == right.x && left.y == right.y && left.z == right.z && left.w == right.w;
}

// 행렬 열 셋이 matrix의 high 상대 값과 같은가다.
bool SameColumns(const shader::ShaderFloat4* columns, const Mat4d& matrix,
                 const shader::ShaderFloat4& high) noexcept {
    const double highs[3] = {static_cast<double>(high.x), static_cast<double>(high.y),
                             static_cast<double>(high.z)};
    bool same = true;
    for (int column = 0; column < 3; ++column) {
        const shader::ShaderFloat4 expected{
            static_cast<float>(matrix.At(0, column)), static_cast<float>(matrix.At(1, column)),
            static_cast<float>(matrix.At(2, column)),
            static_cast<float>(matrix.At(3, column) - highs[column])};
        same = same && SameFloat4(columns[column], expected);
    }

    return same;
}

bool IsHighOf(const shader::ShaderFloat4& high, const Mat4d& matrix) noexcept {
    const Vec3d origin = matrix.GetTranslation();
    return high.x == static_cast<float>(origin.x) && high.y == static_cast<float>(origin.y) &&
           high.z == static_cast<float>(origin.z);
}

// 장면이 가진 값이 모형과 같은가다.
bool SceneMatches(const GroupBench& bench, const ModelGroup& model, uint32 row) noexcept {
    const RenderInstanceGroup* group = bench.scene.InstanceGroup(row);
    if (!model.isAlive) {
        return group == nullptr;
    }

    if (group == nullptr || group->SlotCount() != model.slots.Size()) {
        return false;
    }

    uint32 live = 0;
    bool same = true;
    const BoxSphereBounds<double>& bounds = group->RelativeBounds();
    const Vec3d origin = model.primitive.GetTranslation();
    const render::RenderLocalBounds& meshBounds = bench.mesh.bounds;
    const BoxSphereBounds<double> mesh{meshBounds.center, meshBounds.extent,
                                       meshBounds.sphereRadius};
    for (uint32 slot = 0; slot < model.slots.Size() && same; ++slot) {
        const ModelSlot& expected = model.slots[slot];
        same = group->IsOccupied(slot) == expected.isOccupied;
        if (!expected.isOccupied || !same) {
            continue;
        }

        ++live;
        same = SameLocal(group->Local(slot), expected.local) &&
               SameLocal(group->PreviousLocal(slot), expected.previous) &&
               group->IsMoving(slot) == !SameLocal(expected.previous, expected.local) &&
               (group->MovingMask(slot / 64) >> (slot % 64) & 1u) ==
                   (group->IsMoving(slot) ? 1u : 0u) &&
               group->Random(slot) == expected.random &&
               group->Generation(slot) == expected.generation;
        for (uint32 value = 0; value < model.customCount; ++value) {
            same = same && group->CustomData(slot)[value] == expected.custom[value];
        }

        const uint64 mirrored =
            group->MirroredMask(slot / 64, model.primitive.Determinant() < 0.0) >> (slot % 64) & 1u;
        const Mat4d world = render::InstanceWorldMatrix(expected.local, model.primitive);
        same = same && (mirrored != 0) == (world.Determinant() < 0.0);
        // 인스턴스 상자가 chunk 상자와 묶음 상자 안에 있다.
        const BoxSphereBounds<double> drawn = TransformBoxSphereBounds(mesh, world);
        const render::InstanceChunk& chunk = group->Chunk(slot / 64);
        const Vec3d low = drawn.origin - drawn.boxExtent - origin;
        const Vec3d high = drawn.origin + drawn.boxExtent - origin;
        constexpr double Slack = 1e-4;
        const Vec3d groupLow = bounds.origin - bounds.boxExtent;
        const Vec3d groupHigh = bounds.origin + bounds.boxExtent;
        same = same && low.x >= chunk.relativeMin.x - Slack &&
               low.y >= chunk.relativeMin.y - Slack && low.z >= chunk.relativeMin.z - Slack &&
               high.x <= chunk.relativeMax.x + Slack && high.y <= chunk.relativeMax.y + Slack &&
               high.z <= chunk.relativeMax.z + Slack && low.x >= groupLow.x - Slack &&
               low.y >= groupLow.y - Slack && low.z >= groupLow.z - Slack &&
               high.x <= groupHigh.x + Slack && high.y <= groupHigh.y + Slack &&
               high.z <= groupHigh.z + Slack;
    }

    return same && group->LiveCount() == live;
}

// 장치 버퍼의 행과 테이블이 모형과 같은가다. 구간이 짧으면(더 큰 구간을 기다린다) 있는 자리만 본다.
bool GpuMatches(const GroupBench& bench, const ModelGroup& model, uint32 row) noexcept {
    const ElementRange rows = bench.gpu.GroupRowsOf(row);
    const render::GpuInstanceGroupRows* held = bench.gpu.Groups().Find(row);
    if (!model.isAlive || model.slots.IsEmpty()) {
        return rows.count == 0 && held == nullptr;
    }

    if (held == nullptr) {
        return rows.count == 0;
    }

    const shader::ShaderFloat4* group =
        bench.values.Float4s().Data() + usize{held->number} * render::InstanceGroupFloat4Count;
    bool same = group[render::InstanceGroupRowsFloat4].x == static_cast<float>(rows.first) &&
                group[render::InstanceGroupRowsFloat4].y == static_cast<float>(held->custom.first);
    const usize perSlot = held->elementsPerSlot;
    const bool hasLayout = held->customDataCount == model.customCount;
    for (uint32 index = 0; index < rows.count && same; ++index) {
        const uint32 gpuRow = rows.first + index;
        const shader::ShaderFloat4* entry = bench.Row(gpuRow);
        if (index >= model.slots.Size() || !model.slots[index].isOccupied) {
            same = bench.IsFree(gpuRow);
            continue;
        }

        const ModelSlot& slot = model.slots[index];
        const Mat4d world = render::InstanceWorldMatrix(slot.local, model.primitive);
        const Mat4d previous = render::InstanceWorldMatrix(slot.previous, model.previousPrimitive);
        const shader::ShaderFloat4& high = entry[render::GpuSceneCurrentPositionFloat4];
        const shader::ShaderFloat4& oldHigh = entry[render::GpuScenePreviousPositionFloat4];
        const uint32 flags = static_cast<uint32>(high.w);
        same = IsHighOf(high, model.primitive) && IsHighOf(oldHigh, model.previousPrimitive) &&
               SameColumns(entry + render::GpuSceneCurrentMatrixFloat4, world, high) &&
               SameColumns(entry + render::GpuScenePreviousMatrixFloat4, previous, oldHigh) &&
               ((flags & render::GpuSceneInstanceFlagNegativeDeterminant) != 0) ==
                   (world.Determinant() < 0.0) &&
               entry[render::GpuSceneBoundsCenterFloat4].w == slot.random &&
               entry[render::GpuSceneBoundsExtentFloat4].w == static_cast<float>(held->number + 1);
        for (uint32 value = 0; value < model.customCount && hasLayout; ++value) {
            const shader::ShaderFloat4& element =
                bench.custom.Float4s()[held->custom.first + index * perSlot + value / 4];
            const float floats[4] = {element.x, element.y, element.z, element.w};
            same = same && floats[value % 4] == slot.custom[value];
        }
    }

    return same;
}

// 행을 받은 주인과 마지막 프레임을 적어, 놓은 행을 격리 전에 다시 주는지 본다.
struct RowOwners {
    explicit RowOwners(Allocator& allocator) noexcept : owners(allocator), frames(allocator) {
    }

    bool Own(uint32 gpuRow, uint64 owner, uint64 frame) noexcept {
        while (owners.Size() <= gpuRow) {
            (void)owners.TryPushBack(uint64{0});
            (void)frames.TryPushBack(uint64{0});
        }

        const bool isFresh = owners[gpuRow] == 0 || owners[gpuRow] == owner ||
                             frames[gpuRow] + GroupBenchFrameSlots < frame;
        const bool isShared = owners[gpuRow] != owner && frames[gpuRow] == frame;
        owners[gpuRow] = owner;
        frames[gpuRow] = frame;
        return isFresh && !isShared;
    }

    Array<uint64> owners;
    Array<uint64> frames;
};

uint64 OwnerOf(uint32 sceneRow, uint32 generation, uint32 firstRow) noexcept {
    return (uint64{sceneRow + 1} << 48) | (uint64{generation} << 32) | firstRow;
}

struct RunResult {
    bool sceneSame = true;
    bool gpuSame = true;
    bool tablesSame = true;
    bool rowsExclusive = true;
    bool applied = true;
    uint32 longestWait = 0;
    uint64 violations = 0;
};

RunResult Run(GroupBench& bench, uint64 seed, uint32 frames) noexcept {
    RunResult result;
    Model model(bench.allocator, seed);
    RowOwners owners(bench.allocator);
    for (uint32 step = 0; step < frames; ++step) {
        const render::SceneChangeList changes = model.Step(bench);
        result.applied = result.applied && bench.Apply(changes);
        for (uint32 row = 0; row < GroupCount; ++row) {
            ModelGroup& group = model.groups[row];
            result.sceneSame = result.sceneSame && SceneMatches(bench, group, row);
            result.gpuSame = result.gpuSame && GpuMatches(bench, group, row);
            const ElementRange rows = bench.gpu.GroupRowsOf(row);
            const bool isShort = group.isAlive && rows.count < group.slots.Size();
            const uint32 slotCount = static_cast<uint32>(group.slots.Size());
            const uint32 before = group.waitedSlots == slotCount ? group.waited : 0;
            group.waited = isShort ? before + 1 : 0;
            group.waitedSlots = slotCount;
            result.longestWait =
                group.waited > result.longestWait ? group.waited : result.longestWait;
            // 같은 묶음이 자리를 옮겨도 다른 주인이다.
            const uint64 owner = OwnerOf(row, group.generation, rows.first);
            for (uint32 index = 0; index < rows.count; ++index) {
                result.rowsExclusive =
                    owners.Own(rows.first + index, owner, bench.frame) && result.rowsExclusive;
            }
        }

        for (uint32 index = 0; index < SingleCount; ++index) {
            const uint32 row = GroupCount + index;
            const uint32 gpuRow = bench.gpu.GpuRowOf(row);
            if (!model.singleAlive[index] || gpuRow == render::NoGpuSceneRow) {
                result.gpuSame =
                    result.gpuSame && (model.singleAlive[index] || gpuRow == render::NoGpuSceneRow);
                continue;
            }

            shader::ShaderFloat4 expected[render::GpuSceneInstanceFloat4Count];
            render::PackGpuSceneEntry(bench.scene, row, bench.meshes, expected);
            for (uint32 float4 = 0; float4 < render::GpuSceneInstanceFloat4Count; ++float4) {
                result.gpuSame =
                    result.gpuSame && SameFloat4(expected[float4], bench.Row(gpuRow)[float4]);
            }

            const uint64 owner = OwnerOf(row, model.singleGeneration[index], gpuRow);
            result.rowsExclusive = owners.Own(gpuRow, owner, bench.frame) && result.rowsExclusive;
        }

        result.tablesSame = result.tablesSame &&
                            bench.values.Matches(bench.gpu.Groups().Values().bytes) &&
                            bench.custom.Matches(bench.gpu.Groups().Custom().bytes);
    }

    result.violations = bench.scene.ContractViolations();
    return result;
}

TEST(GpuScene_GroupsMatchModel) {
    for (uint64 seed = 1; seed <= 6; ++seed) {
        GroupBench bench(32768, 32768);
        REQUIRE(bench.ready);
        const RunResult result = Run(bench, seed, 120);
        CHECK(result.applied && result.violations == 0);
        CHECK(result.sceneSame);
        CHECK(result.gpuSame);
        CHECK(result.tablesSame);
        CHECK(result.rowsExclusive);
        CHECK(result.longestWait == 0);
    }
}

// 작은 단위로 늘면 버퍼를 여러 번 바꾼다. 바꾼 버퍼에는 모든 행이 다시 있고, 기다림은 몇 프레임을
// 넘지 않는다(먼저 온 묶음이 늘어난 행을 쓰면 한 번 더 늘기를 기다린다).
TEST(GpuScene_GroupsMatchModelWhileTheBufferGrows) {
    for (uint64 seed = 11; seed <= 16; ++seed) {
        GroupBench bench(1u << 20, 32);
        REQUIRE(bench.ready);
        const RunResult result = Run(bench, seed, 120);
        CHECK(result.applied && result.violations == 0);
        CHECK(result.sceneSame);
        CHECK(result.gpuSame);
        CHECK(result.tablesSame);
        CHECK(result.rowsExclusive);
        CHECK(result.longestWait >= 1 && result.longestWait <= 4);
        CHECK(bench.bufferRows > 32);
    }
}

} // namespace gpu_scene_group_model_tests_file
