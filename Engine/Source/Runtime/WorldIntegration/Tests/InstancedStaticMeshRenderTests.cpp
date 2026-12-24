#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Platform/PlatformMath.h>
#include <Platform/Thread.h>
#include <RenderData/RenderInstanceSlotFlag.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstanceData.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstances.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <math.h>

// 인스턴스 정적 메시가 렌더러에 보내는 값의 시험이다(Docs/Design/EngineRuntime 43.12절 시험 3–5).
// 장치도 렌더러도 쓰지 않는다: SceneCopy가 받은 갱신을 장면처럼 적용하고 컴포넌트와 견준다.
namespace instanced_static_mesh_render_tests_file {

using namespace rocks;

namespace {

constexpr float LcgScale = 1.0f / 8388608.0f;
constexpr Guid FirstActor{0x49534d52ull, 1};
constexpr Guid SecondActor{0x49534d52ull, 2};
constexpr AssetId RenderMesh{Guid{0x49534d52ull, 0x4d}};

Transform RenderAt(double x) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, 0.0, 0.0), Vec3d::One());
}

struct RenderFixture {
    RenderFixture() noexcept
        : types(allocator), modules(types, allocator), gate(allocator), arena(allocator) {
        const bool registered = RegisterWorldIntegrationTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "InstanceRender";
        desc.context = {0x49534d52ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, gate, types, desc);
        if (registered && created) {
            world = Move(created.Value());
        }
    }

    ~RenderFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    ObjectHandle Start(const Guid& entity = FirstActor) noexcept {
        if (!world || !world->Initialize()) {
            return {};
        }

        return Add(entity);
    }

    ObjectHandle Add(const Guid& entity) noexcept {
        SpawnParams params;
        params.entityGuid = entity;
        auto actor = world->SpawnActor<StaticMeshActor>(params);
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<InstancedStaticMeshComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    Result<void> WritePath(ObjectHandle component, const char* text,
                           const FieldValue& value) noexcept {
        auto lease = types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
            return parsed;
        }

        return PathWrite(world->Objects(), world->Access(), component, path.View(), value);
    }

    // setter를 거치지 않고 맨 앞에 인스턴스 하나를 넣는다(저장 데이터를 읽은 것과 같다).
    Result<void> RawPrepend(InstancedStaticMeshComponent& component) noexcept {
        auto lease = types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(lease.Value(), "perInstanceSmData[0]", path); !parsed) {
            return parsed;
        }

        return PathInsertElement(world->Objects(), world->Access(),
                                 PathTarget::Raw(component, lease.Value()), path.View(), nullptr);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    test::NFailAllocator gate;
    FrameArena arena;
    UniquePtr<World> world;
};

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

// UE FRandomStream(seed)의 index번째 GetFraction이다. 하나씩 진행한다.
float RandomByStepping(int32 seed, int32 index) noexcept {
    uint32 state = static_cast<uint32>(seed);
    for (int32 step = 0; step <= index; ++step) {
        state = state * 196314165u + 907633515u;
    }

    return static_cast<float>(state >> 9) * LcgScale;
}

bool SameMatrix(const render::RenderInstanceMatrix& matrix, const Transform& transform) noexcept {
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

// 장면의 자리가 컴포넌트의 인스턴스와 모두 같은지다.
bool SameAsComponent(const SceneCopy& scene, const InstancedStaticMeshComponent& ism) noexcept {
    usize occupied = 0;
    for (const SceneCopy::Slot& slot : scene.slots) {
        occupied += slot.occupied ? 1u : 0u;
    }

    if (occupied != static_cast<usize>(ism.GetInstanceCount())) {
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
        if (!slot.occupied || slot.generation != id.generation ||
            slot.random != static_cast<float>(state >> 9) * LcgScale ||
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

// packet 하나를 만들고 받아들여진 것으로 한다. 보낼 것이 없으면 거짓이다.
bool Send(RenderFixture& fixture, InstancedStaticMeshComponent& ism, SceneCopy& scene,
          render::RenderInstanceGroupUpdate& update) noexcept {
    update = render::RenderInstanceGroupUpdate{};
    auto built = ism.BuildRenderChanges(fixture.arena, update);
    CHECK(built);
    if (!built || !built.Value()) {
        return false;
    }

    CHECK(scene.Apply(update));
    ism.CommitRenderChanges(true);
    return true;
}

// 인스턴스 count개를 넣고 첫 갱신까지 보낸다.
bool StartWith(RenderFixture& fixture, InstancedStaticMeshComponent& ism, SceneCopy& scene,
               int32 count) noexcept {
    for (int32 index = 0; index < count; ++index) {
        if (!ism.AddInstance(RenderAt(index))) {
            return false;
        }
    }

    ism.StartRenderChanges();
    render::RenderInstanceGroupUpdate update;
    return Send(fixture, ism, scene, update) && update.all &&
           update.allFlags == render::RenderInstanceSlotReset && SameAsComponent(scene, ism);
}

Array<InstancedStaticMeshInstanceData> MakeInstances(Allocator& allocator, usize count) noexcept {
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

struct PrepareJob {
    InstancedStaticMeshInstances* instances = nullptr;
    int32 seed = 0;
    const ComponentBounds* bounds = nullptr;
    bool prepared = false;
};

void RunPrepare(void* argument) noexcept {
    auto& job = *static_cast<PrepareJob*>(argument);
    job.prepared = job.instances->Prepare(job.seed, job.bounds).IsOk();
}

class ResetCounter final : public InstanceIndexListener {
public:
    void OnInstanceIndicesUpdated(const InstancedStaticMeshComponent&,
                                  Span<const InstanceIndexUpdate> updates) noexcept override {
        for (const InstanceIndexUpdate& update : updates) {
            resets += update.type == InstanceIndexUpdateType::Reset ? 1u : 0u;
            others += update.type == InstanceIndexUpdateType::Reset ? 0u : 1u;
        }
    }

    uint32 resets = 0;
    uint32 others = 0;
};

} // namespace

// UE FRandomStream(seed)의 앞 16개다(상태의 위 23 bit — 식을 따로 계산한 수).
TEST(InstancedStaticMesh_RandomMatchesUe) {
    struct Golden {
        int32 seed;
        uint32 bits[16];
    };
    constexpr Golden Goldens[] = {
        {1,
         {2156147, 2681323, 566487, 3625784, 2144680, 4478951, 2905639, 3281839, 2585670, 4712013,
          4864818, 7374166, 126824, 3927937, 4035138, 3323263}},
        {42,
         {1099402, 1768000, 4946927, 4994831, 6263961, 4179556, 8200172, 6606133, 2391524, 3831687,
          1358946, 3574268, 4585982, 8328932, 6824532, 3193550}},
        {-7,
         {7477346, 5723935, 1553169, 5813855, 2977719, 3309768, 1463359, 8157401, 4260353, 4474584,
          7390292, 6274208, 2939548, 5729009, 4104666, 2325572}},
    };
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(fixture.allocator);
            REQUIRE(StartWith(fixture, ism, scene, 16));
            for (const Golden& golden : Goldens) {
                ism.SetInstancingRandomSeed(golden.seed);
                render::RenderInstanceGroupUpdate update;
                REQUIRE(Send(fixture, ism, scene, update));
                // seed만 바꿨다: random만 간다.
                CHECK(!update.all && update.transformSlots.IsEmpty() &&
                      update.randomSlots.Size() == 16);
                for (usize index = 0; index < 16; ++index) {
                    CHECK(scene.slots[index].random ==
                          static_cast<float>(golden.bits[index]) * LcgScale);
                }
            }
        }));
    REQUIRE(fixture.world->Shutdown());
}

// 가운데 하나를 지우면 비운 자리 하나와 뒤 인스턴스의 random만 간다.
TEST(InstancedStaticMesh_RemoveSendsOneSlot) {
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(fixture.allocator);
            REQUIRE(StartWith(fixture, ism, scene, 8));
            REQUIRE(ism.RemoveInstance(3));
            render::RenderInstanceGroupUpdate update;
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(!update.all && update.transformSlots.IsEmpty() && update.customSlots.IsEmpty());
            REQUIRE(update.emptied.Size() == 1 && update.randomSlots.Size() == 4);
            CHECK(update.emptied[0] == 3 && update.values.slotCount == 8);
            for (usize at = 0; at < 4; ++at) {
                CHECK(update.randomSlots[at] == at + 4);
                CHECK(update.randoms[at] ==
                      RandomByStepping(ism.EffectiveRandomSeed(), static_cast<int32>(at + 3)));
            }

            CHECK(SameAsComponent(scene, ism));

            // 끝을 옮기는 지우기는 옮긴 인스턴스의 random 하나다.
            ism.SetSupportRemoveAtSwap(true);
            REQUIRE(ism.RemoveInstance(1));
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.emptied.Size() == 1 && update.emptied[0] == 1);
            REQUIRE(update.randomSlots.Size() == 1);
            CHECK(update.randomSlots[0] == 7 &&
                  update.randoms[0] == RandomByStepping(ism.EffectiveRandomSeed(), 1));
            CHECK(SameAsComponent(scene, ism));
            // 보낼 것이 남지 않았다.
            CHECK(!Send(fixture, ism, scene, update));
        }));
    REQUIRE(fixture.world->Shutdown());
}

// 같은 프레임에 비운 자리를 다시 주면 새 인스턴스 하나로 간다. 같은 자리를 여러 번 바꿔도 한
// 번이다.
TEST(InstancedStaticMesh_SendsFinalState) {
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(fixture.allocator);
            REQUIRE(StartWith(fixture, ism, scene, 6));
            REQUIRE(ism.RemoveInstance(5));
            REQUIRE(ism.AddInstance(RenderAt(100.0)));
            REQUIRE(ism.UpdateInstanceTransform(5, RenderAt(200.0)));
            render::RenderInstanceGroupUpdate update;
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.emptied.IsEmpty());
            REQUIRE(update.transformSlots.Size() == 1);
            CHECK(update.transformSlots[0] == 5 &&
                  update.transformFlags[0] == render::RenderInstanceSlotReset);
            CHECK(SameAsComponent(scene, ism));

            for (int32 step = 0; step < 3; ++step) {
                REQUIRE(ism.UpdateInstanceTransform(2, RenderAt(10.0 + step)));
            }

            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.transformSlots.Size() == 1 && update.transformFlags[0] == 0);
            CHECK(update.randomSlots.IsEmpty() && SameAsComponent(scene, ism));

            // 더했다가 보내기 전에 지운 자리는 비움으로 간다.
            REQUIRE(ism.AddInstance(RenderAt(300.0)));
            REQUIRE(ism.RemoveInstance(6));
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.transformSlots.IsEmpty() && update.emptied.Size() == 1);
            CHECK(SameAsComponent(scene, ism));
        }));
    REQUIRE(fixture.world->Shutdown());
}

// 받아들여지지 않은 packet의 변경은 다음 것과 합쳐진다. 그 사이의 보통 이동이 표시를 지우지 않는다.
TEST(InstancedStaticMesh_RejectedChangesStay) {
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(fixture.allocator);
            REQUIRE(StartWith(fixture, ism, scene, 6));
            REQUIRE(ism.UpdateInstanceTransform(1, RenderAt(50.0), false,
                                                TeleportMode::TeleportPhysics));
            REQUIRE(ism.RemoveInstance(4));
            render::RenderInstanceGroupUpdate update;
            REQUIRE(ism.BuildRenderChanges(fixture.arena, update).Value());
            ism.CommitRenderChanges(false);

            REQUIRE(ism.UpdateInstanceTransform(1, RenderAt(51.0)));
            REQUIRE(ism.UpdateInstanceTransform(2, RenderAt(52.0)));
            REQUIRE(Send(fixture, ism, scene, update));
            REQUIRE(update.transformSlots.Size() == 2 && update.emptied.Size() == 1);
            CHECK(update.transformSlots[0] == 1 &&
                  update.transformFlags[0] == render::RenderInstanceSlotTeleport);
            CHECK(update.transformSlots[1] == 2 && update.transformFlags[1] == 0);
            CHECK(SameAsComponent(scene, ism));

            // 받아들여진 뒤에는 표시가 없다.
            REQUIRE(ism.UpdateInstanceTransform(1, RenderAt(53.0)));
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.transformSlots.Size() == 1 && update.transformFlags[0] == 0);

            // 만든 뒤 답이 오기 전에 바뀌면 그것도 잃지 않는다.
            REQUIRE(ism.UpdateInstanceTransform(0, RenderAt(60.0)));
            REQUIRE(ism.BuildRenderChanges(fixture.arena, update).Value());
            REQUIRE(ism.UpdateInstanceTransform(3, RenderAt(61.0)));
            ism.CommitRenderChanges(true);
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.transformSlots.Size() == 2 && SameAsComponent(scene, ism));
        }));
    REQUIRE(fixture.world->Shutdown());
}

// 컴포넌트가 움직이면 인스턴스는 가지 않는다. 거리만 바꾸면 값만 간다.
TEST(InstancedStaticMesh_ValuesAndMovesSendNoInstances) {
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(fixture.allocator);
            REQUIRE(StartWith(fixture, ism, scene, 4));
            REQUIRE(ism.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0)));
            render::RenderInstanceGroupUpdate update;
            CHECK(!Send(fixture, ism, scene, update));

            ism.SetCullDistances(300, 600);
            ism.SetInstanceMinDrawDistance(20);
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(!update.all && update.transformSlots.IsEmpty() && update.randomSlots.IsEmpty() &&
                  update.emptied.IsEmpty());
            CHECK(update.values.fadeStartDistance == 300.0f &&
                  update.values.fadeEndDistance == 600.0f &&
                  update.values.minDrawDistance == 20.0f && update.values.slotCount == 4);
            // 같은 값은 보내지 않는다.
            ism.SetCullDistances(300, 600);
            ism.SetInstanceMinDrawDistance(20);
            CHECK(!Send(fixture, ism, scene, update));
        }));

    // 편집기의 필드 쓰기도 값만 보낸다.
    FieldValue seven(fixture.allocator);
    seven.kind = ValueKind::Int32;
    seven.signedInteger = 7;
    REQUIRE(fixture.WritePath(handle, "instanceEndCullDistance", seven));
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            render::RenderInstanceGroupUpdate update;
            REQUIRE(ism.BuildRenderChanges(fixture.arena, update).Value());
            CHECK(update.values.fadeEndDistance == 7.0f && !update.all &&
                  update.randomSlots.IsEmpty());
            ism.CommitRenderChanges(true);
        }));
    REQUIRE(fixture.WritePath(handle, "instancingRandomSeed", seven));
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            render::RenderInstanceGroupUpdate update;
            REQUIRE(ism.BuildRenderChanges(fixture.arena, update).Value());
            CHECK(ism.EffectiveRandomSeed() == 7 && update.randomSlots.Size() == 4 &&
                  update.transformSlots.IsEmpty());
        }));
    REQUIRE(fixture.world->Shutdown());
}

// 큰 묶음의 절반 넘게 움직이면 모든 자리를 담아 보낸다. 이전 변환은 이어지고 teleport만 끊는다.
TEST(InstancedStaticMesh_MostMovedKeepsHistory) {
    constexpr int32 Count = 2048;
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(fixture.allocator);
            REQUIRE(StartWith(fixture, ism, scene, Count));
            REQUIRE(ism.RemoveInstance(70));
            render::RenderInstanceGroupUpdate update;
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(!update.all);

            // 절반까지는 바뀐 자리만이다.
            REQUIRE(ism.BatchUpdateInstancesTransform(0, Count / 2, RenderAt(5.0)));
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(!update.all && update.transformSlots.Size() == Count / 2);
            CHECK(SameAsComponent(scene, ism));

            REQUIRE(ism.BatchUpdateInstancesTransform(0, Count / 2 + 1, RenderAt(6.0)));
            REQUIRE(ism.UpdateInstanceTransform(9, RenderAt(7.0), false,
                                                TeleportMode::TeleportPhysics));
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.all);
            CHECK(SameAsComponent(scene, ism));
            usize cuts = 0;
            for (const SceneCopy::Slot& slot : scene.slots) {
                cuts += slot.cut ? 1u : 0u;
            }

            CHECK(cuts == 1 && scene.slots[9].cut && !scene.slots[70].occupied);
        }));
    REQUIRE(fixture.world->Shutdown());
}

// custom float 수가 바뀌면 모두 다시 가지만 새 인스턴스는 아니다.
TEST(InstancedStaticMesh_LayoutKeepsHistory) {
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(fixture.allocator);
            REQUIRE(StartWith(fixture, ism, scene, 5));
            REQUIRE(ism.SetNumCustomDataFloats(3));
            const float values[] = {1.0f, 2.0f, 3.0f};
            REQUIRE(ism.SetCustomData(2, Span<const float>(values, 3)));
            render::RenderInstanceGroupUpdate update;
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.all && update.allFlags == 0 && update.values.customDataCount == 3);
            CHECK(!scene.slots[2].cut && SameAsComponent(scene, ism));

            REQUIRE(ism.SetCustomDataValue(4, 1, 9.0f));
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(!update.all && update.customSlots.Size() == 1 && update.transformSlots.IsEmpty());
            CHECK(SameAsComponent(scene, ism));
        }));
    REQUIRE(fixture.world->Shutdown());
}

// 마음대로 섞은 변경 하나를 한다.
bool EditAtRandom(RenderFixture& fixture, InstancedStaticMeshComponent& ism,
                  RandomStream& random) noexcept {
    const uint32 count = static_cast<uint32>(ism.GetInstanceCount());
    const uint32 action = count == 0 ? 0u : random.NextUInt32Below(18);
    const int32 at = count == 0 ? 0 : static_cast<int32>(random.NextUInt32Below(count));
    const Transform moved = RenderAt(random.NextFloat01() * 1000.0f);
    const bool rare = random.NextUInt32Below(8) == 0;
    if (action < 4) {
        return ism.AddInstance(moved).IsOk();
    }

    if (action < 7) {
        ism.SetSupportRemoveAtSwap(random.NextUInt32Below(2) == 0);
        return ism.RemoveInstance(at).IsOk();
    }

    if (action < 10) {
        return ism.UpdateInstanceTransform(at, moved).IsOk();
    }

    if (action == 10) {
        return ism.UpdateInstanceTransform(at, moved, false, TeleportMode::TeleportPhysics).IsOk();
    }

    if (action < 13) {
        return ism.SetCustomDataValue(at, 0, random.NextFloat01()).IsOk();
    }

    if (action == 13) {
        // 절반 넘게 움직이면 모든 자리를 담는 길로 간다(큰 묶음일 때).
        return ism.BatchUpdateInstancesTransform(0, static_cast<int32>(count), moved).IsOk();
    }

    if (action == 14) {
        ism.SetInstancingRandomSeed(static_cast<int32>(random.NextUInt32Below(5)));
        return true;
    }

    if (action == 15 && rare) {
        return ism.SetNumCustomDataFloats(1 + static_cast<int32>(random.NextUInt32Below(4))).IsOk();
    }

    if (action == 16 && rare) {
        constexpr usize NextCount = 30;
        InstancedStaticMeshInstances next(fixture.allocator);
        Array<float> custom(fixture.allocator);
        return custom.TryResize(NextCount * 2).IsOk() &&
               next.Assign(MakeInstances(fixture.allocator, NextCount), Move(custom), 2).IsOk() &&
               next.Prepare(ism.EffectiveRandomSeed()).IsOk() &&
               ism.SetInstances(Move(next)).IsOk();
    }

    return action != 17 || !rare || random.NextUInt32Below(4) != 0 || ism.ClearInstances().IsOk();
}

// 마음대로 바꾸며 packet을 보낸다: 받아들인 것, 거부한 것, 만드는 데 실패한 것, 만든 뒤 더 바뀐
// 것이 섞인다. 보낸 뒤의 장면은 늘 컴포넌트와 같아야 한다.
void FollowRandomEdits(uint64 seed, int32 startCount, uint32 packets) {
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    SceneCopy scene(fixture.allocator);
    bool same = true;
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            same = StartWith(fixture, ism, scene, startCount) && ism.SetNumCustomDataFloats(2);
        }));
    RandomStream random(seed);
    FieldValue number(fixture.allocator);
    number.kind = ValueKind::Float64;
    bool wholeSent = false;
    for (uint32 packet = 0; packet < packets && same; ++packet) {
        if (random.NextUInt32Below(16) == 0) {
            // 편집기의 필드 쓰기는 전체를 다시 만든다. 인스턴스가 없으면 경로가 없어 거부된다.
            number.float64 = random.NextFloat01() * 1000.0f;
            (void)fixture.WritePath(handle, "perInstanceSmData[0].transform.translation.x", number);
        }

        const bool ran =
            fixture.world
                ->With<InstancedStaticMeshComponent>(
                    handle,
                    [&](InstancedStaticMeshComponent& ism) noexcept {
                        for (uint32 step = random.NextUInt32Below(6); step > 0; --step) {
                            same = same && EditAtRandom(fixture, ism, random);
                        }

                        render::RenderInstanceGroupUpdate update;
                        const uint32 end = random.NextUInt32Below(8);
                        if (end == 0) {
                            same = same && ism.BuildRenderChanges(fixture.arena, update).IsOk();
                            ism.CommitRenderChanges(false);
                        } else if (end == 1) {
                            // 공유 객체를 만들지 못하면 실패한다. 목록만 보내면 실패하지 않는다.
                            fixture.gate.FailFromAttempt(1);
                            auto built = ism.BuildRenderChanges(fixture.arena, update);
                            fixture.gate.DisableFailure();
                            same = same && (built || built.Error() == ErrorCode::OutOfMemory);
                            ism.CommitRenderChanges(!built);
                        } else if (end == 2) {
                            // 장면은 받았지만 그 사이에 더 바뀌었다. 다음 packet이 겹쳐 보낸다.
                            auto built = ism.BuildRenderChanges(fixture.arena, update);
                            same = same && built && (!built.Value() || scene.Apply(update));
                            same = same && EditAtRandom(fixture, ism, random);
                            ism.CommitRenderChanges(true);
                        } else {
                            const bool sent = Send(fixture, ism, scene, update);
                            wholeSent = wholeSent ||
                                        (sent && update.all && !update.all->occupied.IsEmpty() &&
                                         static_cast<usize>(ism.GetInstanceCount()) <
                                             update.all->transforms.Size());
                            same = same && SameAsComponent(scene, ism);
                        }
                    })
                .IsOk();
        same = same && ran;
        REQUIRE(fixture.arena.Reset());
    }

    CHECK(same);
    // 큰 묶음에서는 빈 자리가 있는 채로 모두 담아 보내는 길도 지났어야 한다.
    CHECK(startCount < static_cast<int32>(InstancedRenderChanges::MinPayloadSlots) || wholeSent);
    REQUIRE(fixture.world->Shutdown());
}

TEST(InstancedStaticMesh_SceneFollowsRandomEdits) {
    FollowRandomEdits(20261225, 40, 800);
    FollowRandomEdits(7, 0, 300);
}

TEST(InstancedStaticMesh_LargeSceneFollowsRandomEdits) {
    FollowRandomEdits(11, 1500, 120);
}

// setter를 거치지 않고 인스턴스 수가 바뀌면, id를 먼저 물었더라도 렌더러에는 모두 다시 간다.
TEST(InstancedStaticMesh_RawCountChangeResends) {
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(fixture.allocator);
            REQUIRE(StartWith(fixture, ism, scene, 5));
            REQUIRE(fixture.RawPrepend(ism));
            // id 테이블을 새로 만드는 첫 질의다.
            REQUIRE(ism.GetInstanceId(0));
            render::RenderInstanceGroupUpdate update;
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.all && update.allFlags == render::RenderInstanceSlotReset);
            CHECK(update.values.slotCount == 6 && SameAsComponent(scene, ism));

            // 묻지 않아도 간다.
            REQUIRE(fixture.RawPrepend(ism));
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.values.slotCount == 7 && SameAsComponent(scene, ism));
        }));
    REQUIRE(fixture.world->Shutdown());
}

// custom float이 없는 컴포넌트에 쓰면 보낼 것이 생기지 않는다.
TEST(InstancedStaticMesh_NoCustomFloatsSendNothing) {
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(fixture.allocator);
            REQUIRE(StartWith(fixture, ism, scene, 3));
            const float value = 1.0f;
            CHECK(ism.SetCustomData(1, Span<const float>(&value, 1)));
            render::RenderInstanceGroupUpdate update;
            CHECK(!Send(fixture, ism, scene, update));
        }));
    REQUIRE(fixture.world->Shutdown());
}

// float으로 담지 못하는 위치도 유한한 값으로 간다.
TEST(InstancedStaticMesh_HugeTransformsStayFinite) {
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(ism.AddInstance(RenderAt(1.0e300)));
            REQUIRE(ism.AddInstance(RenderAt(-1.0e300)));
            ism.StartRenderChanges();
            render::RenderInstanceGroupUpdate update;
            REQUIRE(ism.BuildRenderChanges(fixture.arena, update).Value());
            REQUIRE(update.all && update.all->transforms.Size() == 2);
            float largest = 0.0f;
            for (const render::RenderInstanceMatrix& matrix : update.all->transforms) {
                for (int column = 0; column < 3; ++column) {
                    for (int row = 0; row < 4; ++row) {
                        const float value = matrix.columns[column][row];
                        CHECK(math::IsFinite(value));
                        largest = value > largest ? value : largest;
                    }
                }
            }

            CHECK(largest == NumericLimits<float>::Max());
        }));
    REQUIRE(fixture.world->Shutdown());
}

// 가운데를 지운 직후의 random은 저장하고 다시 연 컴포넌트의 것과 같다: 번호를 따르기 때문이다.
TEST(InstancedStaticMesh_RandomSurvivesReopen) {
    constexpr usize Kept = 9;
    float before[Kept] = {};
    float after[Kept] = {};
    const auto read = [](const SceneCopy& scene, const InstancedStaticMeshComponent& ism,
                         float (&out)[Kept]) noexcept {
        for (usize index = 0; index < Kept; ++index) {
            const PrimitiveInstanceId id = ism.GetInstanceId(static_cast<int32>(index)).Value();
            out[index] = scene.slots[id.slot].random;
        }
    };

    RenderFixture edited;
    const ObjectHandle editedHandle = edited.Start(FirstActor);
    REQUIRE(!editedHandle.IsNull());
    CHECK(edited.world->With<InstancedStaticMeshComponent>(
        editedHandle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(edited.allocator);
            REQUIRE(StartWith(edited, ism, scene, static_cast<int32>(Kept) + 1));
            REQUIRE(ism.RemoveInstance(4));
            render::RenderInstanceGroupUpdate update;
            REQUIRE(Send(edited, ism, scene, update));
            REQUIRE(!update.all);
            read(scene, ism, before);
        }));
    REQUIRE(edited.world->Shutdown());

    RenderFixture reopened;
    const ObjectHandle reopenedHandle = reopened.Start(FirstActor);
    REQUIRE(!reopenedHandle.IsNull());
    CHECK(reopened.world->With<InstancedStaticMeshComponent>(
        reopenedHandle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(reopened.allocator);
            REQUIRE(StartWith(reopened, ism, scene, static_cast<int32>(Kept)));
            read(scene, ism, after);
        }));
    REQUIRE(reopened.world->Shutdown());
    for (usize index = 0; index < Kept; ++index) {
        CHECK(before[index] == after[index]);
    }
}

// seed 0은 Actor의 영속 id에서 나온다. 필드는 그대로다.
TEST(InstancedStaticMesh_ZeroSeedIsStable) {
    int32 seeds[2] = {};
    for (int32& seed : seeds) {
        RenderFixture fixture;
        const ObjectHandle handle = fixture.Start(FirstActor);
        REQUIRE(!handle.IsNull());
        CHECK(fixture.world->With<InstancedStaticMeshComponent>(
            handle, [&](InstancedStaticMeshComponent& ism) noexcept {
                seed = ism.EffectiveRandomSeed();
                CHECK(ism.InstancingRandomSeed() == 0);
            }));
        const ObjectHandle other = fixture.Add(SecondActor);
        REQUIRE(!other.IsNull());
        CHECK(fixture.world->With<InstancedStaticMeshComponent>(
            other, [&](InstancedStaticMeshComponent& ism) noexcept {
                CHECK(ism.EffectiveRandomSeed() != seed);
                ism.SetInstancingRandomSeed(-3);
                CHECK(ism.EffectiveRandomSeed() == -3);
            }));
        REQUIRE(fixture.world->Shutdown());
    }

    CHECK(seeds[0] == seeds[1] && seeds[0] != 0);
}

// 다른 스레드가 만든 65536개를 그대로 렌더러에 넘긴다.
TEST(InstancedStaticMesh_SetInstancesFromWorker) {
    constexpr usize Count = 65536;
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(fixture.allocator);
            REQUIRE(StartWith(fixture, ism, scene, 3));
            const PrimitiveInstanceId old = ism.GetInstanceId(1).Value();
            ism.SetInstancingRandomSeed(11);

            InstancedStaticMeshInstances grass(fixture.allocator);
            REQUIRE(grass.Assign(MakeInstances(fixture.allocator, Count),
                                 Array<float>(fixture.allocator), 0));
            PrepareJob job{&grass, 11, nullptr, false};
            platform::Thread worker;
            REQUIRE(worker.Start(&RunPrepare, &job) == platform::ThreadStatus::Success);
            REQUIRE(worker.Join() == platform::ThreadStatus::Success);
            REQUIRE(job.prepared && grass.Payload());
            const render::RenderInstancePayload* made = grass.Payload().Get();

            ResetCounter counter;
            auto listener = ism.AddInstanceIndexListener(counter);
            REQUIRE(listener);
            REQUIRE(ism.SetInstances(Move(grass)));
            CHECK(counter.resets == 1 && counter.others == 0);
            CHECK(ism.GetInstanceCount() == static_cast<int32>(Count));
            CHECK(ism.FindInstance(old).Error() == ErrorCode::StaleHandle);

            render::RenderInstanceGroupUpdate update;
            REQUIRE(Send(fixture, ism, scene, update));
            // 복사하지 않는다.
            CHECK(update.all.Get() == made && update.allFlags == render::RenderInstanceSlotReset);
            CHECK(SameAsComponent(scene, ism));
            REQUIRE(ism.RemoveInstanceIndexListener(listener.Value()));
        }));
    REQUIRE(fixture.world->Shutdown());
}

// 미리 만든 배열은 지금 값과 같을 때만 쓴다: seed가 다르거나 그 뒤에 바뀌었으면 다시 만든다.
TEST(InstancedStaticMesh_SetInstancesDropsStalePayload) {
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SceneCopy scene(fixture.allocator);
            ism.SetInstancingRandomSeed(5);
            // 만든 객체의 주소만 견준다(버렸으면 읽지 않는다).
            const render::RenderInstancePayload* made = nullptr;
            const auto set = [&](int32 seed) noexcept {
                InstancedStaticMeshInstances next(fixture.allocator);
                const bool prepared = next.Assign(MakeInstances(fixture.allocator, 20),
                                                  Array<float>(fixture.allocator), 0)
                                          .IsOk() &&
                                      next.Prepare(seed).IsOk();
                made = next.Payload().Get();
                return prepared && ism.SetInstances(Move(next)).IsOk();
            };

            // 렌더 상태가 생기기 전에 넣은 것도 그대로 쓴다.
            REQUIRE(set(5));
            ism.StartRenderChanges();
            render::RenderInstanceGroupUpdate update;
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.all.Get() == made && SameAsComponent(scene, ism));

            REQUIRE(set(6));
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.all.Get() != made && SameAsComponent(scene, ism));

            REQUIRE(set(5));
            REQUIRE(ism.UpdateInstanceTransform(4, RenderAt(-1.0)));
            REQUIRE(ism.RemoveInstance(9));
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(update.allFlags == render::RenderInstanceSlotReset);
            CHECK(!update.all->generations.IsEmpty() && SameAsComponent(scene, ism));

            // 준비하지 않아도 된다.
            InstancedStaticMeshInstances plain(fixture.allocator);
            REQUIRE(plain.Assign(MakeInstances(fixture.allocator, 7),
                                 Array<float>(fixture.allocator), 0));
            REQUIRE(ism.SetInstances(Move(plain)));
            CHECK(plain.Count() == 0);
            REQUIRE(Send(fixture, ism, scene, update));
            CHECK(ism.GetInstanceCount() == 7 && SameAsComponent(scene, ism));
        }));
    REQUIRE(fixture.world->Shutdown());
}

TEST(InstancedStaticMesh_InstancesRefuseBadValues) {
    SystemAllocator allocator;
    InstancedStaticMeshInstances instances(allocator);
    const auto refused = [&](Array<InstancedStaticMeshInstanceData>&& data, usize floats,
                             int32 perInstance, float value) noexcept {
        Array<float> custom(allocator);
        if (!custom.TryResize(floats)) {
            return false;
        }

        for (float& one : custom) {
            one = value;
        }

        auto assigned = instances.Assign(Move(data), Move(custom), perInstance);
        return !assigned && assigned.Error() == ErrorCode::InvalidArgument;
    };

    CHECK(refused(MakeInstances(allocator, 3), 5, 2, 0.0f));
    CHECK(refused(MakeInstances(allocator, 3), 0, -1, 0.0f));
    CHECK(refused(MakeInstances(allocator, 3), 6, 2, platform::PlatformMath::QuietNaN<float>()));
    Array<InstancedStaticMeshInstanceData> bad = MakeInstances(allocator, 3);
    bad[2].transform.translation.x = platform::PlatformMath::QuietNaN<double>();
    CHECK(refused(Move(bad), 0, 0, 0.0f));
    CHECK(instances.Count() == 0);

    // 거부는 담은 것을 바꾸지 않는다.
    REQUIRE(instances.Assign(MakeInstances(allocator, 4), Array<float>(allocator), 0));
    REQUIRE(instances.Prepare(1));
    CHECK(refused(MakeInstances(allocator, 3), 5, 2, 0.0f));
    CHECK(instances.Count() == 4 && instances.Payload());
    // 새로 담으면 준비한 것을 버린다.
    REQUIRE(instances.Assign(MakeInstances(allocator, 2), Array<float>(allocator), 0));
    CHECK(!instances.Payload());
}

// 워커가 합친 상자를 옮긴 bounds는 인스턴스마다 옮긴 것과 같다(컴포넌트가 돌지 않았을 때).
TEST(InstancedStaticMesh_PreparedBoundsMatch) {
    RenderFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    CHECK(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            SoftObjectRef<StaticMesh> mesh(fixture.allocator);
            REQUIRE(mesh.TryAssign(RenderMesh, {}));
            REQUIRE(ism.SetStaticMesh(mesh));
            StaticMeshLoadInfo info(fixture.allocator);
            info.bounds.origin = Vec3d(0.0, 0.0, 5.0);
            info.bounds.boxExtent = Vec3d(3.0, 4.0, 5.0);
            info.bounds.sphereRadius = 7.0;
            REQUIRE(ism.ApplyLoadedMeshInfo(RenderMesh, info));
            const Transform place(Quatd::Identity(), Vec3d(10.0, 20.0, 30.0), Vec3d(2.0, 2.0, 2.0));
            const auto set = [&](const ComponentBounds* bounds) noexcept {
                InstancedStaticMeshInstances next(fixture.allocator);
                return next.Assign(MakeInstances(fixture.allocator, 500),
                                   Array<float>(fixture.allocator), 0)
                           .IsOk() &&
                       next.Prepare(1, bounds).IsOk() && ism.SetInstances(Move(next)).IsOk();
            };

            REQUIRE(set(nullptr));
            const ComponentBounds slow = ism.CalcBounds(place);
            REQUIRE(set(&info.bounds));
            const ComponentBounds fast = ism.CalcBounds(place);
            CHECK((fast.origin - slow.origin).Length() < 1.0e-6);
            CHECK((fast.boxExtent - slow.boxExtent).Length() < 1.0e-6);

            // 다른 메시로 합친 상자는 쓰지 않는다.
            ComponentBounds other = info.bounds;
            other.boxExtent = Vec3d(300.0, 300.0, 300.0);
            REQUIRE(set(&other));
            CHECK((ism.CalcBounds(place).boxExtent - slow.boxExtent).Length() < 1.0e-6);

            // 인스턴스가 바뀌면 버린다.
            REQUIRE(set(&info.bounds));
            REQUIRE(ism.UpdateInstanceTransform(0, RenderAt(100000.0)));
            CHECK(ism.CalcBounds(place).boxExtent.x > 90000.0);
        }));
    REQUIRE(fixture.world->Shutdown());
}

// 적을 자리를 잡지 못한 더하기는 아무것도 바꾸지 않는다. 다시 만든 뒤 잡지 못하면 모두 다시 보낸다.
TEST(InstancedStaticMesh_RenderChangesSurviveAllocationFailure) {
    SystemAllocator system;
    test::NFailAllocator gate(system);
    InstancedRenderChanges changes(gate);
    changes.Start(4);
    FrameArena arena(system);
    InstanceIdTable ids(system);
    constexpr int32 Count = 100;
    ids.Reset(Count);
    Array<InstancedStaticMeshInstanceData> data = MakeInstances(system, Count);
    const InstancedRenderSource source{data.View(), Span<const float>(), ids, 1,
                                       render::RenderInstanceGroupValues{}};
    SceneCopy scene(system);
    render::RenderInstanceGroupUpdate update;
    // 자리 100개의 배열은 잡지 못했지만 보내기는 된다.
    gate.FailOnAttempt(1);
    REQUIRE(changes.Build(arena, source, update).Value());
    gate.DisableFailure();
    REQUIRE(scene.Apply(update));
    changes.Commit(true);

    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        gate.FailOnAttempt(attempt);
        CHECK(changes.TryReserve(5000).Error() == ErrorCode::OutOfMemory);
        gate.DisableFailure();
        CHECK(!changes.HasChanges());
    }

    // 배열이 4칸뿐인 채 끝 번호가 움직였다: 자리의 표시를 둘 곳이 없다.
    changes.NoteTransform(Count - 1, false);
    REQUIRE(changes.Build(arena, source, update).Value());
    CHECK(update.all && update.allFlags == render::RenderInstanceSlotReset);
    CHECK(scene.Apply(update));

    // 모든 자리를 담는 객체를 만들지 못하면 적은 것이 남는다.
    changes.Commit(false);
    gate.FailOnAttempt(1);
    CHECK(changes.Build(arena, source, update).Error() == ErrorCode::OutOfMemory);
    gate.DisableFailure();
    changes.Commit(true);
    CHECK(changes.HasChanges());
    REQUIRE(changes.Build(arena, source, update).Value());
    changes.Commit(true);
    CHECK(!changes.HasChanges());

    // Build가 배열을 다시 잡았으므로 이제는 바뀐 자리만 간다.
    changes.NoteTransform(Count - 1, false);
    REQUIRE(changes.Build(arena, source, update).Value());
    CHECK(!update.all && update.transformSlots.Size() == 1 && update.transformFlags[0] == 0);
    CHECK(scene.Apply(update));
}

// 다른 allocator의 배열은 복사한다. 렌더 lane까지 가는 배열이 작업의 임시 allocator를 쓰지 않게
// 한다.
TEST(InstancedStaticMesh_InstancesKeepTheirAllocator) {
    SystemAllocator system;
    test::NFailAllocator gate(system);
    InstancedStaticMeshInstances instances(gate);
    {
        SystemAllocator temporary;
        Array<float> custom(temporary);
        REQUIRE(custom.TryResize(6));
        custom[5] = 4.0f;
        gate.FailOnAttempt(1);
        auto refused = instances.Assign(MakeInstances(temporary, 3), Array<float>(temporary), 0);
        CHECK(!refused && refused.Error() == ErrorCode::OutOfMemory && instances.Count() == 0);
        gate.DisableFailure();
        REQUIRE(instances.Assign(MakeInstances(temporary, 3), Move(custom), 2));
        CHECK(gate.Attempts() >= 2);
    }

    CHECK(instances.Count() == 3 && instances.CustomData()[5] == 4.0f);
    // 자기 allocator의 배열은 옮겨 담는다.
    Array<InstancedStaticMeshInstanceData> own = MakeInstances(gate, 8);
    const InstancedStaticMeshInstanceData* data = own.View().Data();
    REQUIRE(instances.Assign(Move(own), Array<float>(gate), 0));
    CHECK(instances.Instances().Data() == data);
}

// 추적하지 않으면 아무것도 적지 않는다.
TEST(InstancedStaticMesh_UntrackedChangesCostNothing) {
    SystemAllocator system;
    test::NFailAllocator gate(system);
    InstancedRenderChanges changes(gate);
    const uint64 before = gate.Attempts();
    CHECK(changes.TryReserve(100000));
    changes.NoteAdded(3, 3);
    changes.NoteRemoved(3, 3);
    changes.NoteValues();
    changes.NoteRebuilt(100000);
    CHECK(!changes.HasChanges() && gate.Attempts() == before);
}

} // namespace instanced_static_mesh_render_tests_file
