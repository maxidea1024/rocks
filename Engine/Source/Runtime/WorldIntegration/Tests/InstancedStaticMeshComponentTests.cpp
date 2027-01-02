#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/DetachedPath.h>
#include <Object/EditObjects.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Process.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Physics/MoveOptions.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldTypes.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// 시험 실행기의 자식 프로세스 probe 등록이다(PlatformBase/Tests/ProcessProbe.cpp가 정의한다).
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

// 인스턴스 정적 메시 CM6a1 시험이다(Docs/Design/EngineRuntime 43장 43.9절 시험 2–10): 기본값·
// 리플렉션·저장 왕복과 등록 맞추기, 필드 setter 맞추기, 더하기·지우기·변환·custom data, bounds
// 손계산(UE CalcBoundsImpl), 번호 알림, 겹침 질의, 렌더 상태의 조건, 할당 실패 무변경.
using namespace rocks;
namespace instanced_static_mesh_component_tests_file {

namespace {

constexpr double Tolerance = 1.0e-4;
constexpr AssetId CubeAsset{Guid{0x4355424500000000ull, 1}};
constexpr usize MaxRecorded = 64;
// 메시 렌더 bounds 상자 반 길이(cm)다(±10 정육면체).
constexpr double MeshHalf = 10.0;

Result<void> ApplyMesh(StaticMeshComponent& component, AssetId requested,
                       const StaticMesh& mesh) noexcept {
    SystemAllocator allocator;
    StaticMeshLoadInfo info(allocator);
    if (auto read = ReadStaticMeshLoadInfo(mesh, nullptr, info); !read) {
        return read;
    }

    return component.ApplyLoadedMeshInfo(requested, info);
}

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    const bool same = fabs(value - expected) <= tolerance;
    if (!same) {
        printf("  value %.9g, expected %.9g\n", value, expected);
    }

    return same;
}

bool NearVector(const Vec3d& value, double x, double y, double z) noexcept {
    return Near(value.x, x) && Near(value.y, y) && Near(value.z, z);
}

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

template <class T>
T* Get(Borrow<T>& borrow) noexcept {
    auto pointer = borrow.Get();
    return pointer ? pointer.Value() : nullptr;
}

Transform At(double x, double y, double z) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

Transform Turned(double yaw, const Vec3d& location, const Vec3d& scale) noexcept {
    return Transform(Rotator<double>(0.0, yaw, 0.0).ToQuaternion(), location, scale);
}

bool SameIndices(const Array<int32>& values, std::initializer_list<int32> expected) noexcept {
    if (values.Size() != expected.size()) {
        printf("  %zu indices, expected %zu\n", static_cast<size_t>(values.Size()),
               expected.size());
        return false;
    }

    usize at = 0;
    for (const int32 value : expected) {
        if (values[at] != value) {
            printf("  index %zu is %d, expected %d\n", static_cast<size_t>(at), values[at], value);
            return false;
        }

        ++at;
    }

    return true;
}

bool SameFloats(const Array<float>& values, std::initializer_list<float> expected) noexcept {
    if (values.Size() != expected.size()) {
        printf("  %zu floats, expected %zu\n", static_cast<size_t>(values.Size()), expected.size());
        return false;
    }

    usize at = 0;
    for (const float value : expected) {
        if (values[at] != value) {
            printf("  float %zu is %g, expected %g\n", static_cast<size_t>(at), values[at], value);
            return false;
        }

        ++at;
    }

    return true;
}

// 진단 이름이 든 Warning 수를 센다(Manual 모드 LogSystem에 붙여 Pump로 받는다).
class WarningCounter final : public RuntimeLogSink {
public:
    explicit WarningCounter(const char* needle) noexcept : needle_(needle) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const usize needleBytes = strlen(needle_);
        const StringView text = event.message;
        for (usize start = 0; start + needleBytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle_, needleBytes) == 0) {
                if (event.level == LogLevel::Warning) {
                    ++warnings;
                } else if (event.level == LogLevel::Error) {
                    ++errors;
                }

                break;
            }
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
    uint32 errors = 0;

private:
    const char* needle_;
};

// 알림을 받은 그대로 적는다(호출마다 그때의 인스턴스 수도 — 콜백 안 중간 상태).
class Recorder final : public InstanceIndexListener {
public:
    struct Entry {
        InstanceIndexUpdate update;
        uint32 call = 0;
        int32 countAtCall = 0;
    };

    void OnInstanceIndicesUpdated(const InstancedStaticMeshComponent& component,
                                  Span<const InstanceIndexUpdate> updates) noexcept override {
        ++calls;
        for (const InstanceIndexUpdate& update : updates) {
            if (size < MaxRecorded) {
                entries[size] = Entry{update, calls, component.GetInstanceCount()};
                ++size;
            }
        }
    }

    void Clear() noexcept {
        size = 0;
        calls = 0;
    }

    // at번 항목이 기대와 같은지다.
    bool Is(usize at, InstanceIndexUpdateType type, int32 index, int32 oldIndex = -1,
            TeleportMode teleport = TeleportMode::None) const noexcept {
        if (at >= size) {
            printf("  entry %zu missing (%zu recorded)\n", static_cast<size_t>(at),
                   static_cast<size_t>(size));
            return false;
        }

        const InstanceIndexUpdate& update = entries[at].update;
        const bool same = update.type == type && update.index == index &&
                          update.oldIndex == oldIndex && update.teleport == teleport;
        if (!same) {
            printf("  entry %zu: type %d index %d old %d teleport %d\n", static_cast<size_t>(at),
                   static_cast<int>(update.type), update.index, update.oldIndex,
                   static_cast<int>(update.teleport));
        }

        return same;
    }

    Entry entries[MaxRecorded];
    usize size = 0;
    uint32 calls = 0;
};

struct Fixture {
    explicit Fixture(WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator), gate(allocator) {
        registered = RegisterWorldIntegrationTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "Instances";
        desc.context = {0x49534d00ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        // World 객체 할당은 gate를 거친다(할당 실패 주입 — 컴포넌트 배열이 이 할당기를 쓴다).
        auto created = UniquePtr<World>::TryMake(allocator, gate, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // StaticMeshActor(root StaticMeshComponent)를 놓고 root 밑에 ISM을 붙인다.
    ObjectHandle AddInstanced(ObjectHandle& actor, const SpawnParams& params = {}) noexcept {
        if (actor.IsNull()) {
            auto spawned = world->SpawnActor<StaticMeshActor>(params);
            if (!spawned) {
                return {};
            }

            actor = spawned.Value();
        }

        auto added = world->AddComponent<InstancedStaticMeshComponent>(actor);
        if (!added) {
            return {};
        }

        const ObjectHandle root = RootOf(actor);
        auto attached = world->With<InstancedStaticMeshComponent>(
            added.Value(),
            [&](InstancedStaticMeshComponent& ism) noexcept { return ism.AttachTo(root); });
        return attached ? added.Value() : ObjectHandle{};
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    test::NFailAllocator gate;
    bool registered = false;
    UniquePtr<World> world;
};

// 에셋 Registry의 ±10 정육면체 StaticMesh다(로드 정보 원본 — 30.3절).
struct CubeMesh {
    explicit CubeMesh(Fixture& fixture) noexcept
        : registry(fixture.allocator, fixture.types, {0x43554245ull, 1}) {
        auto made = registry.NewObject<StaticMesh>(registry.OwnerAccess(), TypeIdOf<StaticMesh>());
        if (made) {
            handle = made.Value().Handle();
            root = Move(made.Value());
        }

        auto borrowed = registry.ResolveForWrite<StaticMesh>(registry.OwnerAccess(), handle);
        if (borrowed) {
            borrow = Move(borrowed.Value());
            mesh = Get(borrow);
        }

        if (mesh != nullptr) {
            mesh->renderData.box.min = Vec3d(-MeshHalf, -MeshHalf, -MeshHalf);
            mesh->renderData.box.max = Vec3d(MeshHalf, MeshHalf, MeshHalf);
            mesh->renderData.sphereRadius = MeshHalf;
        }
    }

    ~CubeMesh() noexcept {
        borrow = {};
        root.Reset();
        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    // 메시를 정하고 로드 정보를 넣는다.
    Result<void> Apply(InstancedStaticMeshComponent& component, Allocator& allocator) noexcept {
        SoftObjectRef<StaticMesh> reference(allocator);
        if (auto assigned = reference.TryAssign(CubeAsset, {}); !assigned) {
            return assigned;
        }

        if (auto set = component.SetStaticMesh(reference); !set) {
            return set;
        }

        return ApplyMesh(component, CubeAsset, *mesh);
    }

    ObjectRegistry registry;
    ObjectHandle handle{};
    RootRef<StaticMesh> root;
    Borrow<StaticMesh> borrow;
    StaticMesh* mesh = nullptr;
};

// 컴포넌트의 경로 쓰기·원소 지우기(setter 경유 — 43.2절)다.
Result<void> WritePath(Fixture& fixture, ObjectHandle component, const char* text,
                       const FieldValue& value) noexcept {
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
        return parsed;
    }

    return PathWrite(fixture.world->Objects(), fixture.world->Access(), component, path.View(),
                     value);
}

Result<void> RemovePath(Fixture& fixture, ObjectHandle component, const char* text) noexcept {
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
        return parsed;
    }

    return PathRemoveElement(fixture.world->Objects(), fixture.world->Access(), component,
                             path.View());
}

Result<void> InsertPath(Fixture& fixture, ObjectHandle component, const char* text) noexcept {
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
        return parsed;
    }

    return PathInsertElement(fixture.world->Objects(), fixture.world->Access(), component,
                             path.View(), nullptr);
}

// setter를 거치지 않는 쓰기다(저장 데이터처럼 불변식이 어긋난 값을 만든다 — Raw 경로는 staged
// 생성 쓰기와 같은 규칙: ReadOnly·setter·통지 없음).
Result<void> RawRemove(Fixture& fixture, InstancedStaticMeshComponent& component,
                       const char* text) noexcept {
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
        return parsed;
    }

    return PathRemoveElement(fixture.world->Objects(), fixture.world->Access(),
                             PathTarget::Raw(component, lease.Value()), path.View());
}

Result<void> RawInsert(Fixture& fixture, InstancedStaticMeshComponent& component, const char* text,
                       const FieldValue& value) noexcept {
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
        return parsed;
    }

    return PathInsertElement(fixture.world->Objects(), fixture.world->Access(),
                             PathTarget::Raw(component, lease.Value()), path.View(), &value);
}

Result<void> RawWrite(Fixture& fixture, InstancedStaticMeshComponent& component, const char* text,
                      const FieldValue& value) noexcept {
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
        return parsed;
    }

    return PathWrite(fixture.world->Objects(), fixture.world->Access(),
                     PathTarget::Raw(component, lease.Value()), path.View(), value);
}

FieldValue IntValue(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

FieldValue FloatValue(Allocator& allocator, float number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Float32;
    value.float32 = number;
    return value;
}

FieldValue DoubleValue(Allocator& allocator, double number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Float64;
    value.float64 = number;
    return value;
}

// ISM 스키마 필드 ID다(경로 이름 — toolName, 없으면 빈 Guid).
Guid IsmFieldId(const char* name) noexcept {
    for (const FieldSchema& field : GeneratedType<InstancedStaticMeshComponent>::Schema().fields) {
        if (StringView(field.toolName.Data(), field.toolName.Size()) == StringView(name)) {
            return field.id;
        }
    }

    return Guid{};
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> DuplicatePath(Fixture& fixture, ObjectHandle component, const char* text) noexcept {
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
        return parsed;
    }

    return PathDuplicateElement(fixture.world->Objects(), fixture.world->Access(), component,
                                path.View());
}

// 편집기 원소 편집 하나다(EditorBackend 컨테이너 명령과 같은 모양 — 항목 경로는 컨테이너
// perInstanceSmData, 원소 번호는 elementIndex, 쓰기는 원소 경로).
struct ElementEdit {
    Fixture& fixture;
    EditChangeKind kind;
    const char* element;
};

EditWrite WriteElementEdit(void* user, ObjectHandle object, uint32) noexcept {
    auto& edit = *static_cast<ElementEdit*>(user);
    Result<void> written = Result<void>::Failure(ErrorCode::InvalidArgument);
    if (edit.kind == EditChangeKind::ElementRemoved) {
        written = RemovePath(edit.fixture, object, edit.element);
    } else if (edit.kind == EditChangeKind::ElementDuplicated) {
        written = DuplicatePath(edit.fixture, object, edit.element);
    } else {
        written = InsertPath(edit.fixture, object, edit.element);
    }

    return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                   : EditWrite{EditWriteState::NotWritten, false, written.Error()};
}

Result<EditOutcome> EditElement(Fixture& fixture, ObjectHandle component, EditChangeKind kind,
                                uint32 elementIndex, const char* element) noexcept {
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
    if (!lease) {
        return Result<EditOutcome>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), "perInstanceSmData", path); !parsed) {
        return Result<EditOutcome>::Failure(parsed.Error());
    }

    const EditItem items[] = {{path.View(), kind, elementIndex}};
    const ObjectHandle objects[] = {component};
    ElementEdit edit{fixture, kind, element};
    return EditObjects(fixture.world->Objects(), fixture.world->Access(),
                       {objects, items, EditOrigin::User}, &WriteElementEdit, &edit);
}

// 편집 전 batch의 동반 필드를 적는다.
class CompanionWatcher final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        ++batches;
        companions = batch.companions.Size();
        first = companions > 0 ? batch.companions[0].field : Guid{};
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    uint32 batches = 0;
    usize companions = 0;
    Guid first{};
};
#endif

} // namespace

// 43.1–43.2절 표: 기본값(UE 생성자 — Movable·multiBodyOverlap, 메시 계열 profile), 리플렉션 형태.
TEST(InstancedStaticMesh_DefaultsAndReflection) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
    REQUIRE(lease);
    const TypeSchema& schema = lease.Value().Schema();
    CHECK(HasFlag(schema.flags, TypeFlags::WorldOnly));
    CHECK(!HasFlag(schema.flags, TypeFlags::Abstract));
    CHECK(schema.baseType == ObjectTypeIdOf<StaticMeshComponent>());
    // StaticMeshComponent 114(StaticMeshComponentTests) + ISM 10 + Primitive 굽기 필드
    // (lightmapType, 에디터 데이터 빌드의 lightBakeSettings — Ignis 14.8.1절).
    // 에디터 데이터 빌드의 HLOD 값 둘(includeInHlod·hlodBatching — Hlod 2.3절)도 여기서 센다.
    constexpr usize PrimitiveBakeFields = 1 + (ROCKS_WITH_EDITOR_DATA ? 3 : 0);
    // Component의 편집 전용 이름(componentLabel — Docs/Design/RocksStrata 47장 CT3)이다.
    constexpr usize ComponentEditorFields = ROCKS_WITH_EDITOR_DATA ? 1 : 0;
    CHECK(schema.fields.Size() == 132 + PrimitiveBakeFields + ComponentEditorFields);

    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.GetInstanceCount() == 0 && ism.PerInstanceSmCustomData().IsEmpty());
            CHECK(ism.NumCustomDataFloats() == 0 && ism.InstancingRandomSeed() == 0);
            CHECK(ism.InstanceLodDistanceScale() == 1.0f);
            CHECK(ism.InstanceMinDrawDistance() == 0 && ism.InstanceStartCullDistance() == 0 &&
                  ism.InstanceEndCullDistance() == 0);
            CHECK(ism.UsesGpuLodSelection() && !ism.DisablesCollision());
            CHECK(!ism.SupportsRemoveAtSwap());
            CHECK(ism.Mobility() == ComponentMobility::Movable);
            CHECK(ism.MultiBodyOverlap());
            CHECK(ism.CollisionProfileName() == StringView("BlockAllDynamic"));
            CHECK(!ism.IsValidInstance(0) && !ism.IsValidInstance(-1));
            // 설정 setter.
            ism.SetInstancingRandomSeed(7);
            CHECK(ism.SetLodDistanceScale(2.5f) && ism.InstanceLodDistanceScale() == 2.5f);
            CHECK(ErrorOf(ism.SetLodDistanceScale(NAN)) == ErrorCode::InvalidArgument);
            CHECK(ism.InstanceLodDistanceScale() == 2.5f);
            ism.SetCullDistances(100, 200);
            ism.SetInstanceMinDrawDistance(50);
            ism.SetUseGpuLodSelection(false);
            CHECK(ism.SetDisableCollision(true));
            CHECK(ism.InstancingRandomSeed() == 7 && ism.InstanceStartCullDistance() == 100 &&
                  ism.InstanceEndCullDistance() == 200 && ism.InstanceMinDrawDistance() == 50);
            CHECK(!ism.UsesGpuLodSelection() && ism.DisablesCollision());
        }));
    REQUIRE(world.Shutdown());
}

// 43.12절: 렌더 상태는 인스턴스가 하나 이상일 때만 있다. 이 World는 물리 장면이 없어 물리 상태는
// 없다(물리 상태는 InstancedStaticMeshPhysicsTests.cpp — 43.10절).
TEST(InstancedStaticMesh_RenderStateNeedsInstances) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    CubeMesh cube(fixture);
    REQUIRE(cube.mesh != nullptr);
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    REQUIRE(world.BeginPlay());
    Allocator& allocator = fixture.allocator;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.IsRegistered());
            REQUIRE(cube.Apply(ism, allocator));
            CHECK(!ism.HasSystemState(SystemStateKind::Render));
            REQUIRE(ism.AddInstance(At(0.0, 0.0, 0.0)));
            CHECK(ism.HasSystemState(SystemStateKind::Render));
            REQUIRE(ism.RemoveInstance(0));
            CHECK(!ism.HasSystemState(SystemStateKind::Render));
            REQUIRE(ism.AddInstance(At(5.0, 0.0, 0.0)));
            REQUIRE(ism.AddInstance(At(9.0, 0.0, 0.0)));
            CHECK(ism.HasSystemState(SystemStateKind::Render));
            CHECK(!ism.HasSystemState(SystemStateKind::Physics));
        }));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.HasSystemState(SystemStateKind::Render));
            CHECK(!ism.HasSystemState(SystemStateKind::Physics));
            REQUIRE(ism.ClearInstances());
            CHECK(!ism.HasSystemState(SystemStateKind::Render));
        }));
    REQUIRE(world.Shutdown());
}

// 43.9절 시험 4: 더하기(local·world — 회전·비균일 scale 부모), 여럿 더하기 번호, ReserveInstances,
// 꺼내기·바꾸기·batch(범위 밖 무변경), 비유한 변환 거부.
TEST(InstancedStaticMesh_AddGetUpdate) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    Allocator& allocator = fixture.allocator;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            // 부모 frame: 위치 (1000, 0, 0), Yaw 90°, scale (2, 1, 1).
            REQUIRE(ism.SetRelativeLocation(Vec3d(1000.0, 0.0, 0.0)));
            REQUIRE(ism.SetRelativeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
            REQUIRE(ism.SetRelativeScale(Vec3d(2.0, 1.0, 1.0)));
            REQUIRE(ism.ReserveInstances(8));
            CHECK(ErrorOf(ism.ReserveInstances(-1)) == ErrorCode::InvalidArgument);
            CHECK(ism.GetInstanceCount() == 0);

            auto first = ism.AddInstance(At(100.0, 0.0, 0.0));
            REQUIRE(first && first.Value() == 0);
            // local (100, 0, 0) → scale x2 (200, 0, 0) → Yaw 90 (0, 200, 0) → + (1000, 0, 0).
            auto world0 = ism.GetInstanceTransform(0, true);
            REQUIRE(world0);
            CHECK(NearVector(world0.Value().translation, 1000.0, 200.0, 0.0));
            CHECK(NearVector(world0.Value().scale, 2.0, 1.0, 1.0));

            // world로 넣은 값은 world로 꺼내면 그대로다(shear 없는 경우).
            const Transform placed = At(1000.0, 50.0, 30.0);
            auto second = ism.AddInstance(placed, true);
            REQUIRE(second && second.Value() == 1);
            auto local1 = ism.GetInstanceTransform(1);
            REQUIRE(local1);
            CHECK(NearVector(local1.Value().translation, 25.0, 0.0, 30.0));
            CHECK(NearVector(local1.Value().scale, 0.5, 1.0, 1.0));
            auto world1 = ism.GetInstanceTransform(1, true);
            REQUIRE(world1);
            CHECK(NearVector(world1.Value().translation, 1000.0, 50.0, 30.0));
            CHECK(NearVector(world1.Value().scale, 1.0, 1.0, 1.0));
            CHECK(Near(fabs(world1.Value().rotation.w), 1.0));

            // 여럿 더하기: 번호를 뒤에 붙인다(기존 원소 유지).
            Array<int32> indices(allocator);
            CHECK(indices.TryPushBack(99));
            const Transform several[] = {At(0.0, 0.0, 1.0), At(0.0, 0.0, 2.0)};
            REQUIRE(ism.AddInstances(Span<const Transform>(several, 2), false, &indices));
            CHECK(SameIndices(indices, {99, 2, 3}));
            CHECK(ism.GetInstanceCount() == 4);
            // world 여럿 더하기.
            const Transform worldSeveral[] = {At(1000.0, 0.0, 5.0)};
            REQUIRE(ism.AddInstances(Span<const Transform>(worldSeveral, 1), true));
            auto local4 = ism.GetInstanceTransform(4);
            REQUIRE(local4);
            CHECK(NearVector(local4.Value().translation, 0.0, 0.0, 5.0));

            // 비유한·정규화 안 된 회전 거부(무변경). 하나라도 무효면 여럿 더하기 전체 거부.
            const Transform broken(Quatd::Identity(), Vec3d(NAN, 0.0, 0.0), Vec3d::One());
            const Transform unnormalized(Quatd(0.0, 0.0, 0.0, 2.0), Vec3d::Zero(), Vec3d::One());
            CHECK(!ism.AddInstance(broken) && !ism.AddInstance(unnormalized));
            const Transform mixed[] = {At(1.0, 1.0, 1.0), broken};
            CHECK(ErrorOf(ism.AddInstances(Span<const Transform>(mixed, 2))) ==
                  ErrorCode::InvalidArgument);
            CHECK(ism.GetInstanceCount() == 5);

            // 꺼내기 범위 밖.
            CHECK(!ism.GetInstanceTransform(5) && !ism.GetInstanceTransform(-1));

            // 바꾸기: local·world, 범위 밖·무효 무변경.
            REQUIRE(ism.UpdateInstanceTransform(2, At(7.0, 8.0, 9.0)));
            CHECK(NearVector(ism.GetInstanceTransform(2).Value().translation, 7.0, 8.0, 9.0));
            REQUIRE(ism.UpdateInstanceTransform(2, At(1000.0, 0.0, 0.0), true));
            CHECK(NearVector(ism.GetInstanceTransform(2).Value().translation, 0.0, 0.0, 0.0));
            CHECK(ErrorOf(ism.UpdateInstanceTransform(5, At(0.0, 0.0, 0.0))) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.UpdateInstanceTransform(2, broken)) == ErrorCode::InvalidArgument);
            CHECK(NearVector(ism.GetInstanceTransform(2).Value().translation, 0.0, 0.0, 0.0));

            // batch: 범위가 모두 안이어야 한다(빈 입력·넘침 거부, 무변경).
            const Transform pair[] = {At(1.0, 0.0, 0.0), At(2.0, 0.0, 0.0)};
            REQUIRE(ism.BatchUpdateInstancesTransforms(3, Span<const Transform>(pair, 2)));
            CHECK(NearVector(ism.GetInstanceTransform(3).Value().translation, 1.0, 0.0, 0.0));
            CHECK(NearVector(ism.GetInstanceTransform(4).Value().translation, 2.0, 0.0, 0.0));
            CHECK(ErrorOf(ism.BatchUpdateInstancesTransforms(4, Span<const Transform>(pair, 2))) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.BatchUpdateInstancesTransforms(0, Span<const Transform>())) ==
                  ErrorCode::InvalidArgument);
            CHECK(NearVector(ism.GetInstanceTransform(4).Value().translation, 2.0, 0.0, 0.0));
            REQUIRE(ism.BatchUpdateInstancesTransform(0, 2, At(3.0, 3.0, 3.0)));
            CHECK(NearVector(ism.GetInstanceTransform(0).Value().translation, 3.0, 3.0, 3.0));
            CHECK(NearVector(ism.GetInstanceTransform(1).Value().translation, 3.0, 3.0, 3.0));
            CHECK(ErrorOf(ism.BatchUpdateInstancesTransform(4, 2, At(0.0, 0.0, 0.0))) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.BatchUpdateInstancesTransform(0, 0, At(0.0, 0.0, 0.0))) ==
                  ErrorCode::InvalidArgument);
            CHECK(NearVector(ism.GetInstanceTransform(4).Value().translation, 2.0, 0.0, 0.0));
        }));
    REQUIRE(world.Shutdown());
}

// 43.9절 시험 5: RemoveAt·RemoveAtSwap의 인스턴스·custom data 순서(custom 0개 포함), 여럿 지우기
// (정렬 안 된 입력·중복·범위 밖 무변경), Clear.
TEST(InstancedStaticMesh_Remove) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            // 인스턴스 i는 위치 x = i, custom (10i, 10i + 1).
            const auto fill = [&](int32 count) noexcept {
                REQUIRE(ism.ClearInstances());
                for (int32 at = 0; at < count; ++at) {
                    REQUIRE(ism.AddInstance(At(static_cast<double>(at), 0.0, 0.0)));
                    const float values[] = {10.0f * static_cast<float>(at),
                                            10.0f * static_cast<float>(at) + 1.0f};
                    REQUIRE(ism.SetCustomData(at, Span<const float>(values, 2)));
                }
            };
            const auto xOf = [&](int32 index) noexcept {
                auto value = ism.GetInstanceTransform(index);
                return value ? value.Value().translation.x : -1.0;
            };

            REQUIRE(ism.SetNumCustomDataFloats(2));
            // RemoveAt: 뒤를 당긴다.
            fill(4);
            REQUIRE(ism.RemoveInstance(1));
            CHECK(ism.GetInstanceCount() == 3);
            CHECK(Near(xOf(0), 0.0) && Near(xOf(1), 2.0) && Near(xOf(2), 3.0));
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {0, 1, 20, 21, 30, 31}));
            CHECK(ErrorOf(ism.RemoveInstance(3)) == ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.RemoveInstance(-1)) == ErrorCode::InvalidArgument);
            CHECK(ism.GetInstanceCount() == 3);

            // RemoveAtSwap: 끝 인스턴스를 빈 자리로 옮긴다.
            ism.SetSupportRemoveAtSwap(true);
            fill(4);
            REQUIRE(ism.RemoveInstance(0));
            CHECK(Near(xOf(0), 3.0) && Near(xOf(1), 1.0) && Near(xOf(2), 2.0));
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {30, 31, 10, 11, 20, 21}));
            // 끝 지우기.
            REQUIRE(ism.RemoveInstance(2));
            CHECK(ism.GetInstanceCount() == 2 && Near(xOf(1), 1.0));
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {30, 31, 10, 11}));

            // 여럿 지우기(swap 끔): 큰 번호부터 — 정렬 안 된 입력.
            ism.SetSupportRemoveAtSwap(false);
            fill(5);
            const int32 unsorted[] = {1, 3};
            REQUIRE(ism.RemoveInstances(Span<const int32>(unsorted, 2)));
            CHECK(ism.GetInstanceCount() == 3);
            CHECK(Near(xOf(0), 0.0) && Near(xOf(1), 2.0) && Near(xOf(2), 4.0));
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {0, 1, 20, 21, 40, 41}));
            // 중복·범위 밖·빈 목록은 아무것도 지우지 않는다(ERD157).
            const int32 duplicate[] = {0, 0};
            const int32 outside[] = {0, 3};
            CHECK(ErrorOf(ism.RemoveInstances(Span<const int32>(duplicate, 2))) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.RemoveInstances(Span<const int32>(outside, 2))) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.RemoveInstances(Span<const int32>())) == ErrorCode::InvalidArgument);
            CHECK(ism.GetInstanceCount() == 3);

            // custom data 0개에서도 지우기가 맞다.
            REQUIRE(ism.SetNumCustomDataFloats(0));
            REQUIRE(ism.RemoveInstance(0));
            CHECK(ism.GetInstanceCount() == 2 && ism.PerInstanceSmCustomData().IsEmpty());
            CHECK(Near(xOf(0), 2.0) && Near(xOf(1), 4.0));
            ism.SetSupportRemoveAtSwap(true);
            REQUIRE(ism.AddInstance(At(6.0, 0.0, 0.0)));
            REQUIRE(ism.RemoveInstance(0));
            CHECK(ism.GetInstanceCount() == 2 && ism.PerInstanceSmCustomData().IsEmpty());
            CHECK(Near(xOf(0), 6.0) && Near(xOf(1), 4.0));
            ism.SetSupportRemoveAtSwap(false);

            // Clear.
            REQUIRE(ism.ClearInstances());
            CHECK(ism.GetInstanceCount() == 0 && ism.PerInstanceSmCustomData().IsEmpty());
            REQUIRE(ism.ClearInstances());
        }));
    REQUIRE(world.Shutdown());
}

// 43.9절 시험 6: custom data — 같은 개수 유지, 개수 바꾸기 = 0으로 다시 만듦, 값·묶음·범위 쓰기,
// 범위 밖·비유한 거부.
#if ROCKS_WITH_EDITOR_DATA

// 수나 변환이 바뀌면 판이 커지고 해시가 달라지며, 되돌리면 해시도 되돌아온다. custom data는 들지
// 않는다.
TEST(InstancedStaticMesh_InstancesHash) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            const ContentHash none = ism.InstancesHash();
            uint64 revision = ism.InstancesRevision();
            CHECK(revision != 0);
            const auto isChanged = [&]() noexcept {
                const bool grew = ism.InstancesRevision() > revision;
                revision = ism.InstancesRevision();
                return grew;
            };
            REQUIRE(ism.AddInstance(At(0.0, 0.0, 0.0)) && ism.AddInstance(At(1.0, 0.0, 0.0)));
            CHECK(isChanged());
            const ContentHash two = ism.InstancesHash();
            CHECK(two != none && ism.InstancesHash() == two && !isChanged());

            REQUIRE(ism.UpdateInstanceTransform(1, At(2.0, 0.0, 0.0)));
            CHECK(isChanged() && ism.InstancesHash() != two);
            REQUIRE(ism.UpdateInstanceTransform(1, At(1.0, 0.0, 0.0)));
            CHECK(isChanged() && ism.InstancesHash() == two);

            REQUIRE(ism.SetNumCustomDataFloats(1) && ism.SetCustomDataValue(0, 0, 3.0f));
            CHECK(ism.InstancesHash() == two);
            REQUIRE(ism.RemoveInstance(0));
            CHECK(isChanged() && ism.InstancesHash() != two);
            REQUIRE(ism.ClearInstances());
            CHECK(isChanged() && ism.InstancesHash() == none);
        }));
    REQUIRE(world.Shutdown());
}

#endif

TEST(InstancedStaticMesh_CustomData) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(ism.AddInstance(At(0.0, 0.0, 0.0)));
            REQUIRE(ism.AddInstance(At(1.0, 0.0, 0.0)));
            REQUIRE(ism.SetNumCustomDataFloats(3));
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {0, 0, 0, 0, 0, 0}));
            CHECK(ErrorOf(ism.SetNumCustomDataFloats(-1)) == ErrorCode::InvalidArgument);
            CHECK(ism.NumCustomDataFloats() == 3);

            REQUIRE(ism.SetCustomDataValue(1, 2, 5.0f));
            CHECK(ism.CustomDataValue(1, 2).Value() == 5.0f);
            CHECK(ErrorOf(ism.SetCustomDataValue(2, 0, 1.0f)) == ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.SetCustomDataValue(0, 3, 1.0f)) == ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.SetCustomDataValue(0, -1, 1.0f)) == ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.SetCustomDataValue(0, 0, INFINITY)) == ErrorCode::InvalidArgument);
            CHECK(!ism.CustomDataValue(0, 3) && !ism.CustomDataValue(2, 0));

            // 짧은 입력은 앞만, 긴 입력은 앞 NumCustomDataFloats개만 쓴다.
            const float shortValues[] = {1.0f};
            REQUIRE(ism.SetCustomData(0, Span<const float>(shortValues, 1)));
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {1, 0, 0, 0, 0, 5}));
            const float longValues[] = {7.0f, 8.0f, 9.0f, NAN};
            REQUIRE(ism.SetCustomData(0, Span<const float>(longValues, 4)));
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {7, 8, 9, 0, 0, 5}));
            const float nanValues[] = {NAN};
            CHECK(ErrorOf(ism.SetCustomData(0, Span<const float>(nanValues, 1))) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.SetCustomData(0, Span<const float>())) == ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.SetCustomData(2, Span<const float>(shortValues, 1))) ==
                  ErrorCode::InvalidArgument);
            auto view = ism.CustomData(1);
            REQUIRE(view && view.Value().Size() == 3 && view.Value()[2] == 5.0f);
            CHECK(!ism.CustomData(2));

            // 범위 쓰기: 길이 = 인스턴스 수 × 개수.
            const float range[] = {1, 2, 3, 4, 5, 6};
            REQUIRE(ism.SetCustomDataRange(0, 1, Span<const float>(range, 6)));
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {1, 2, 3, 4, 5, 6}));
            CHECK(ErrorOf(ism.SetCustomDataRange(0, 1, Span<const float>(range, 5))) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.SetCustomDataRange(1, 0, Span<const float>(range, 3))) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.SetCustomDataRange(1, 2, Span<const float>(range, 6))) ==
                  ErrorCode::InvalidArgument);
            const float badRange[] = {1, 2, NAN};
            CHECK(ErrorOf(ism.SetCustomDataRange(1, 1, Span<const float>(badRange, 3))) ==
                  ErrorCode::InvalidArgument);
            // 빈 입력은 거부한다(UE :3951–3954).
            CHECK(ErrorOf(ism.SetCustomDataRange(0, 1, Span<const float>())) ==
                  ErrorCode::InvalidArgument);
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {1, 2, 3, 4, 5, 6}));

            // 같은 개수는 데이터를 그대로 둔다. 다른 개수는 0으로 다시 만든다.
            REQUIRE(ism.SetNumCustomDataFloats(3));
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {1, 2, 3, 4, 5, 6}));
            REQUIRE(ism.SetNumCustomDataFloats(1));
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {0, 0}));
            // 새 인스턴스는 0으로 붙는다.
            REQUIRE(ism.SetCustomDataValue(1, 0, 4.0f));
            REQUIRE(ism.AddInstance(At(2.0, 0.0, 0.0)));
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {0, 4, 0}));
            // custom float이 없으면 범위 쓰기는 늘 거부다(UE와 같다 — 길이 0이 맞아도).
            REQUIRE(ism.SetNumCustomDataFloats(0));
            CHECK(ErrorOf(ism.SetCustomDataRange(0, 0, Span<const float>())) ==
                  ErrorCode::InvalidArgument);
        }));
    REQUIRE(world.Shutdown());
}

// 43.9절 시험 7: bounds — 정보 없음·인스턴스 없음 = 점, 인스턴스 둘(회전·scale)의 상자 합과 구
// 규칙, 회전 인스턴스 + 비균일 부모(행렬 곱 shear 유지), boundsScale, 이동, 변경 뒤 캐시 무효화.
TEST(InstancedStaticMesh_Bounds) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    CubeMesh cube(fixture);
    REQUIRE(cube.mesh != nullptr);
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    Allocator& allocator = fixture.allocator;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(ism.SetRelativeLocation(Vec3d(5.0, 6.0, 7.0)));
            // 인스턴스가 있어도 정보가 없으면 위치의 점이다.
            REQUIRE(ism.AddInstance(At(100.0, 0.0, 0.0)));
            ComponentBounds bounds = ism.Bounds();
            CHECK(NearVector(bounds.origin, 5.0, 6.0, 7.0) && bounds.sphereRadius == 0.0);
            // 정보가 있어도 인스턴스가 없으면 점이다.
            REQUIRE(ism.ClearInstances());
            REQUIRE(cube.Apply(ism, allocator));
            bounds = ism.Bounds();
            CHECK(NearVector(bounds.origin, 5.0, 6.0, 7.0));
            CHECK(NearVector(bounds.boxExtent, 0.0, 0.0, 0.0) && bounds.sphereRadius == 0.0);

            REQUIRE(ism.SetRelativeLocation(Vec3d::Zero()));
            // A: (100, 0, 0) → 상자 (90..110, −10..10, −10..10).
            REQUIRE(ism.AddInstance(At(100.0, 0.0, 0.0)));
            bounds = ism.Bounds();
            CHECK(NearVector(bounds.origin, 100.0, 0.0, 0.0));
            CHECK(NearVector(bounds.boxExtent, 10.0, 10.0, 10.0));
            CHECK(Near(bounds.sphereRadius, sqrt(300.0)));
            // B: (0, 200, 0), Yaw 90, scale (2, 1, 1) → 지역 extent (20, 10, 10)이 월드 (10, 20,
            // 10). 합: x −10..110, y −10..220 → 중심 (50, 105, 0), extent (60, 115, 10). 구는
            // min(|extent|, 각 구 끝까지 거리 최댓값) = |extent|.
            REQUIRE(ism.AddInstance(Turned(90.0, Vec3d(0.0, 200.0, 0.0), Vec3d(2.0, 1.0, 1.0))));
            bounds = ism.Bounds();
            CHECK(NearVector(bounds.origin, 50.0, 105.0, 0.0));
            CHECK(NearVector(bounds.boxExtent, 60.0, 115.0, 10.0));
            CHECK(Near(bounds.sphereRadius, sqrt(16925.0)));
            // boundsScale 2: 합친 중심 기준 extent·반지름 × 2.
            REQUIRE(ism.SetBoundsScale(2.0f));
            bounds = ism.Bounds();
            CHECK(NearVector(bounds.origin, 50.0, 105.0, 0.0));
            CHECK(NearVector(bounds.boxExtent, 120.0, 230.0, 20.0));
            CHECK(Near(bounds.sphereRadius, 2.0 * sqrt(16925.0)));
            REQUIRE(ism.SetBoundsScale(1.0f));
            // 컴포넌트 이동은 그대로 옮긴다.
            REQUIRE(ism.SetRelativeLocation(Vec3d(0.0, 0.0, 50.0)));
            CHECK(NearVector(ism.Bounds().origin, 50.0, 105.0, 50.0));
            // 인스턴스 변경은 캐시를 버린다(지우기 → A만).
            REQUIRE(ism.RemoveInstance(1));
            bounds = ism.Bounds();
            CHECK(NearVector(bounds.origin, 100.0, 0.0, 50.0));
            CHECK(NearVector(bounds.boxExtent, 10.0, 10.0, 10.0));
            REQUIRE(ism.UpdateInstanceTransform(0, At(0.0, 0.0, 0.0)));
            CHECK(NearVector(ism.Bounds().origin, 0.0, 0.0, 50.0));

            // 회전 인스턴스(Yaw 45) + 비균일 부모 scale (1, 3, 1): 행렬 곱(R45 × S)은 shear를
            // 남겨 extent (10√2, 30√2, 10)이다(성분 합성 — shear를 버림 — 이면 (20√2, 20√2, 10)).
            REQUIRE(ism.SetRelativeLocation(Vec3d::Zero()));
            REQUIRE(ism.SetRelativeScale(Vec3d(1.0, 3.0, 1.0)));
            REQUIRE(ism.UpdateInstanceTransform(0, Turned(45.0, Vec3d::Zero(), Vec3d::One())));
            bounds = ism.Bounds();
            CHECK(NearVector(bounds.origin, 0.0, 0.0, 0.0));
            CHECK(NearVector(bounds.boxExtent, 10.0 * sqrt(2.0), 30.0 * sqrt(2.0), 10.0));
            CHECK(Near(bounds.sphereRadius, sqrt(2100.0)));
            // CalcBounds(Transform)는 그 Transform을 쓴다.
            const ComponentBounds other = ism.CalcBounds(At(0.0, 0.0, 9.0));
            CHECK(NearVector(other.origin, 0.0, 0.0, 9.0));
            CHECK(NearVector(other.boxExtent, 10.0 * sqrt(2.0), 10.0 * sqrt(2.0), 10.0));
        }));
    REQUIRE(world.Shutdown());
}

// 43.9절 시험 8(통지 종류·순서·중간 상태·teleport).
TEST(InstancedStaticMesh_IndexNotifications) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    const ObjectHandle root = fixture.RootOf(actor);
    REQUIRE(!root.IsNull());
    Recorder recorder;
    using Type = InstanceIndexUpdateType;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(ism.AddInstanceIndexListener(recorder));
            REQUIRE(ism.AddInstance(At(0.0, 0.0, 0.0)));
            CHECK(recorder.size == 1 && recorder.Is(0, Type::Added, 0));
            CHECK(recorder.entries[0].countAtCall == 1);
            // 여럿 더하기는 인스턴스마다 통지(그때까지 적용한 상태).
            recorder.Clear();
            const Transform several[] = {At(1.0, 0.0, 0.0), At(2.0, 0.0, 0.0), At(3.0, 0.0, 0.0)};
            REQUIRE(ism.AddInstances(Span<const Transform>(several, 3)));
            CHECK(recorder.calls == 3 && recorder.size == 3);
            CHECK(recorder.Is(0, Type::Added, 1) && recorder.Is(1, Type::Added, 2) &&
                  recorder.Is(2, Type::Added, 3));
            CHECK(recorder.entries[0].countAtCall == 2 && recorder.entries[2].countAtCall == 4);

            // RemoveAt: Removed + 당긴 인스턴스마다 Relocated(오름차순) 한 묶음.
            recorder.Clear();
            REQUIRE(ism.RemoveInstance(1));
            CHECK(recorder.calls == 1 && recorder.size == 3);
            CHECK(recorder.Is(0, Type::Removed, 1) && recorder.Is(1, Type::Relocated, 1, 2) &&
                  recorder.Is(2, Type::Relocated, 2, 3));
            CHECK(recorder.entries[0].countAtCall == 3);
            // 끝 인스턴스 지우기는 Relocated가 없다.
            recorder.Clear();
            REQUIRE(ism.RemoveInstance(2));
            CHECK(recorder.size == 1 && recorder.Is(0, Type::Removed, 2));

            // RemoveAtSwap: Removed + Relocated 하나.
            REQUIRE(ism.AddInstance(At(4.0, 0.0, 0.0)));
            REQUIRE(ism.AddInstance(At(5.0, 0.0, 0.0)));
            ism.SetSupportRemoveAtSwap(true);
            recorder.Clear();
            REQUIRE(ism.RemoveInstance(0));
            CHECK(recorder.calls == 1 && recorder.size == 2);
            CHECK(recorder.Is(0, Type::Removed, 0) && recorder.Is(1, Type::Relocated, 0, 3));
            recorder.Clear();
            REQUIRE(ism.RemoveInstance(2));
            CHECK(recorder.size == 1 && recorder.Is(0, Type::Removed, 2));
            ism.SetSupportRemoveAtSwap(false);

            // 여럿 지우기: 지우기마다 묶음, 큰 번호부터, 콜백의 중간 상태.
            REQUIRE(ism.AddInstance(At(6.0, 0.0, 0.0)));
            REQUIRE(ism.AddInstance(At(7.0, 0.0, 0.0)));
            CHECK(ism.GetInstanceCount() == 4);
            recorder.Clear();
            const int32 pair[] = {0, 2};
            REQUIRE(ism.RemoveInstances(Span<const int32>(pair, 2)));
            CHECK(recorder.calls == 2 && recorder.size == 5);
            CHECK(recorder.Is(0, Type::Removed, 2) && recorder.Is(1, Type::Relocated, 2, 3));
            CHECK(recorder.entries[0].call == 1 && recorder.entries[0].countAtCall == 3);
            CHECK(recorder.Is(2, Type::Removed, 0) && recorder.Is(3, Type::Relocated, 0, 1) &&
                  recorder.entries[2].call == 2 && recorder.entries[2].countAtCall == 2);
            CHECK(recorder.Is(4, Type::Relocated, 1, 2));

            // TransformChanged·batch의 teleport.
            recorder.Clear();
            REQUIRE(ism.UpdateInstanceTransform(1, At(9.0, 0.0, 0.0), false,
                                                TeleportMode::TeleportPhysics));
            CHECK(recorder.size == 1 &&
                  recorder.Is(0, Type::TransformChanged, 1, -1, TeleportMode::TeleportPhysics));
            recorder.Clear();
            const Transform both[] = {At(0.0, 1.0, 0.0), At(0.0, 2.0, 0.0)};
            REQUIRE(ism.BatchUpdateInstancesTransforms(0, Span<const Transform>(both, 2), false,
                                                       TeleportMode::ResetPhysics));
            CHECK(recorder.calls == 1 && recorder.size == 2);
            CHECK(recorder.Is(0, Type::TransformChanged, 0, -1, TeleportMode::ResetPhysics) &&
                  recorder.Is(1, Type::TransformChanged, 1, -1, TeleportMode::ResetPhysics));
            recorder.Clear();
            REQUIRE(ism.BatchUpdateInstancesTransform(0, 2, At(0.0, 0.0, 0.0)));
            CHECK(recorder.calls == 1 && recorder.size == 2 &&
                  recorder.Is(1, Type::TransformChanged, 1));

            // 실패한 변경은 통지가 없다.
            recorder.Clear();
            CHECK(!ism.RemoveInstance(5) && !ism.UpdateInstanceTransform(5, At(0.0, 0.0, 0.0)));
            CHECK(recorder.size == 0 && recorder.calls == 0);

            // 자기 이동: AllTransformsChanged(teleport 없음).
            recorder.Clear();
            REQUIRE(ism.SetRelativeLocation(Vec3d(0.0, 0.0, 10.0)));
            CHECK(recorder.size >= 1 && recorder.Is(0, Type::AllTransformsChanged, -1));
        }));

    // 부모 이동 전파: teleport 이동이면 그 방식이 온다.
    recorder.Clear();
    CHECK(world.With<StaticMeshComponent>(root, [](StaticMeshComponent& parent) noexcept {
        // StaticMeshActor root는 Static이다(옮기려면 Movable로).
        parent.SetMobility(ComponentMobility::Movable);
        MoveOptions options;
        options.teleport = TeleportMode::TeleportPhysics;
        auto moved = parent.MoveComponent(Vec3d(0.0, 0.0, 5.0), parent.WorldQuaternion(), false,
                                          nullptr, options);
        CHECK(moved && moved.Value());
    }));
    CHECK(recorder.size == 1 &&
          recorder.Is(0, Type::AllTransformsChanged, -1, -1, TeleportMode::TeleportPhysics));

    // Clear는 지우기 전 수 − 1, 빈 상태는 −1. 인스턴스가 없으면 이동 통지가 없다.
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            recorder.Clear();
            REQUIRE(ism.ClearInstances());
            CHECK(recorder.size == 1 && recorder.Is(0, Type::Cleared, 1));
            recorder.Clear();
            REQUIRE(ism.ClearInstances());
            CHECK(recorder.size == 1 && recorder.Is(0, Type::Cleared, -1));
            recorder.Clear();
            REQUIRE(ism.SetRelativeLocation(Vec3d(0.0, 0.0, 20.0)));
            CHECK(recorder.size == 0);
            REQUIRE(ism.AddInstance(At(0.0, 0.0, 0.0)));
            REQUIRE(ism.AddInstance(At(0.0, 0.0, 0.0)));
        }));

    // 파괴: Destroyed(마지막 번호) 뒤 구독을 비운다.
    recorder.Clear();
    REQUIRE(world.DestroyComponent(handle));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(recorder.size == 1 && recorder.Is(0, Type::Destroyed, 1));
    REQUIRE(world.Shutdown());
    CHECK(recorder.size == 1);
}

namespace {

// 통지 중 다른 구독을 떼거나 새 구독을 붙인다.
class Meddler final : public InstanceIndexListener {
public:
    void OnInstanceIndicesUpdated(const InstancedStaticMeshComponent&,
                                  Span<const InstanceIndexUpdate>) noexcept override {
        ++calls;
        if (target != nullptr && !victim.IsNull()) {
            CHECK(target->RemoveInstanceIndexListener(victim));
            victim = {};
        }

        if (target != nullptr && late != nullptr) {
            CHECK(target->AddInstanceIndexListener(*late));
            late = nullptr;
        }

        if (target != nullptr && removeSelf) {
            CHECK(target->RemoveInstanceIndexListener(self));
            removeSelf = false;
        }
    }

    InstancedStaticMeshComponent* target = nullptr;
    InstanceIndexListenerHandle victim{};
    InstanceIndexListenerHandle self{};
    InstanceIndexListener* late = nullptr;
    bool removeSelf = false;
    uint32 calls = 0;
};

// 첫 통지 안에서 컴포넌트를 옮긴다(인스턴스 변경이 아니다 — 중첩 알림).
class Mover final : public InstanceIndexListener {
public:
    void OnInstanceIndicesUpdated(const InstancedStaticMeshComponent&,
                                  Span<const InstanceIndexUpdate>) noexcept override {
        if (target != nullptr) {
            InstancedStaticMeshComponent* moving = target;
            target = nullptr;
            CHECK(moving->SetRelativeLocation(Vec3d(0.0, 0.0, 50.0)));
        }
    }

    InstancedStaticMeshComponent* target = nullptr;
};

} // namespace

// 43.9절 시험 8: 콜백 안 컴포넌트 이동은 중첩 AllTransformsChanged로 가고(43.5절), 0개 파괴는
// Destroyed(−1)이다.
TEST(InstancedStaticMesh_NestedMoveAndEmptyDestroy) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    Recorder recorder;
    Mover mover;
    using Type = InstanceIndexUpdateType;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(ism.AddInstanceIndexListener(recorder));
            REQUIRE(ism.AddInstanceIndexListener(mover));
            mover.target = &ism;
            REQUIRE(ism.AddInstance(At(0.0, 0.0, 0.0)));
            // recorder가 Added를 먼저 받고, mover의 이동이 중첩 통지로 온다.
            CHECK(recorder.calls == 2 && recorder.size == 2);
            CHECK(recorder.Is(0, Type::Added, 0) && recorder.Is(1, Type::AllTransformsChanged, -1));
            CHECK(recorder.entries[1].call == 2);
            CHECK(NearVector(ism.RelativeLocation(), 0.0, 0.0, 50.0));
            // 다음 통지도 두 구독자에게 간다(목록 정리는 바깥 알림 뒤).
            recorder.Clear();
            REQUIRE(ism.ClearInstances());
            CHECK(recorder.calls == 1 && recorder.Is(0, Type::Cleared, 0));
        }));

    recorder.Clear();
    REQUIRE(world.DestroyComponent(handle));
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(recorder.size == 1 && recorder.Is(0, Type::Destroyed, -1));
    REQUIRE(world.Shutdown());
}

// 43.9절 시험 8(구독): 통지 중 해지된 구독자는 같은 통지에서 불리지 않고, 통지 중 추가는 다음
// 통지부터, 자기 해지, 없는 handle 거부.
TEST(InstancedStaticMesh_ListenerChangesDuringNotification) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            Meddler meddler;
            Recorder victim;
            Recorder late;
            meddler.target = &ism;
            auto meddlerHandle = ism.AddInstanceIndexListener(meddler);
            auto victimHandle = ism.AddInstanceIndexListener(victim);
            REQUIRE(meddlerHandle && victimHandle);
            CHECK(!(meddlerHandle.Value() == victimHandle.Value()));
            meddler.victim = victimHandle.Value();
            meddler.late = &late;
            REQUIRE(ism.AddInstance(At(0.0, 0.0, 0.0)));
            CHECK(meddler.calls == 1 && victim.calls == 0 && late.calls == 0);
            REQUIRE(ism.AddInstance(At(1.0, 0.0, 0.0)));
            CHECK(meddler.calls == 2 && victim.calls == 0 && late.calls == 1);
            CHECK(late.Is(0, InstanceIndexUpdateType::Added, 1));
            // 이미 뗀 handle·null handle은 거부한다.
            CHECK(ErrorOf(ism.RemoveInstanceIndexListener(victimHandle.Value())) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.RemoveInstanceIndexListener(InstanceIndexListenerHandle{})) ==
                  ErrorCode::InvalidArgument);
            // 자기 해지: 이번 통지까지 받고 다음부터 받지 않는다.
            meddler.self = meddlerHandle.Value();
            meddler.removeSelf = true;
            REQUIRE(ism.AddInstance(At(2.0, 0.0, 0.0)));
            CHECK(meddler.calls == 3 && late.calls == 2);
            REQUIRE(ism.AddInstance(At(3.0, 0.0, 0.0)));
            CHECK(meddler.calls == 3 && late.calls == 3);
            // 나머지를 떼어 지역 구독자가 컴포넌트보다 먼저 사라져도 안전하게 한다.
            auto lateRemoved = false;
            for (uint32 id = 1; id < 8 && !lateRemoved; ++id) {
                lateRemoved =
                    ism.RemoveInstanceIndexListener(InstanceIndexListenerHandle{id}).IsOk();
            }

            CHECK(lateRemoved);
            REQUIRE(ism.AddInstance(At(4.0, 0.0, 0.0)));
            CHECK(late.calls == 3);
        }));
    REQUIRE(world.Shutdown());
}

namespace {

// 통지 안에서 같은 컴포넌트 인스턴스나 지우기 방식을 바꾼다(Fatal 기대).
class Reentrant final : public InstanceIndexListener {
public:
    void OnInstanceIndicesUpdated(const InstancedStaticMeshComponent&,
                                  Span<const InstanceIndexUpdate>) noexcept override {
        if (target != nullptr) {
            InstancedStaticMeshComponent* changing = target;
            target = nullptr;
            if (changeSwap) {
                changing->SetSupportRemoveAtSwap(true);
            } else {
                static_cast<void>(changing->AddInstance(At(1.0, 0.0, 0.0)));
            }
        }
    }

    InstancedStaticMeshComponent* target = nullptr;
    bool changeSwap = false;
};

// 사망 시험 자식이다. 살아남으면 0이다.
int RunReentrantChange(bool changeSwap) noexcept {
    rocks::test::PrepareFatalTestProcess();
    Fixture fixture;
    if (!fixture.registered || !fixture.world || !fixture.world->Initialize()) {
        return 21;
    }

    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    if (handle.IsNull()) {
        return 22;
    }

    Reentrant reentrant;
    reentrant.changeSwap = changeSwap;
    static_cast<void>(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            reentrant.target = &ism;
            static_cast<void>(ism.AddInstanceIndexListener(reentrant));
            static_cast<void>(ism.AddInstance(At(0.0, 0.0, 0.0)));
        }));
    return 0;
}

int ReentrantChangeProbe(int, const char* const*) noexcept {
    return RunReentrantChange(false);
}

int ReentrantSwapProbe(int, const char* const*) noexcept {
    return RunReentrantChange(true);
}

const bool ReentrantChangeProbeRegistered =
    rocks::test::RegisterProcessProbe("ism-reentrant-change", &ReentrantChangeProbe);
const bool ReentrantSwapProbeRegistered =
    rocks::test::RegisterProcessProbe("ism-reentrant-swap", &ReentrantSwapProbe);

bool Contains(const char* text, const char* needle) noexcept {
    return strstr(text, needle) != nullptr;
}

} // namespace

// 43.9절 시험 8: 통지 중 인스턴스 변경·지우기 방식 변경은 Fatal이다(ERD153).
TEST(InstancedStaticMesh_ChangeDuringNotificationIsFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    CHECK(ReentrantChangeProbeRegistered && ReentrantSwapProbeRegistered);
    const char* const probes[] = {"ism-reentrant-change", "ism-reentrant-swap"};
    for (const char* probe : probes) {
        char executable[4096];
        usize executableBytes = 0;
        REQUIRE(platform::GetExecutablePath(executable, sizeof(executable), executableBytes));
        const platform::ProcessArgument arguments[] = {{"--process-probe", 15},
                                                       {probe, strlen(probe)}};
        platform::ProcessStartInfo info;
        info.executable = executable;
        info.executableBytes = executableBytes;
        info.arguments = arguments;
        info.argumentCount = 2;
        info.output = platform::ProcessStreamMode::Null;
        info.error = platform::ProcessStreamMode::Pipe;
        char error[4096] = {};
        platform::ProcessRunOptions options;
        options.error = error;
        options.errorCapacity = sizeof(error) - 1;
        const platform::ProcessRunResult run = platform::RunProcess(info, options);
        REQUIRE(run.status);
        REQUIRE(!run.timedOut);
        error[run.errorBytes < sizeof(error) ? run.errorBytes : sizeof(error) - 1] = '\0';
        CHECK(run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0);
        CHECK(Contains(error,
                       "InstancedStaticMeshComponent instances changed during an index update "
                       "notification"));
    }
}

// 43.9절 시험 9: 겹침 질의 — 구·상자 world/local, 회전 + 비균일 scale 컴포넌트, 구 경계 허용
// 오차(1e-4), 상자 경계 포함, 정보 없음 = 빈 결과, 잘못된 입력 거부.
TEST(InstancedStaticMesh_OverlapQueries) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    CubeMesh cube(fixture);
    REQUIRE(cube.mesh != nullptr);
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    Allocator& allocator = fixture.allocator;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            Array<int32> out(allocator);
            REQUIRE(ism.AddInstance(At(100.0, 0.0, 0.0)));
            REQUIRE(ism.AddInstance(Turned(90.0, Vec3d(0.0, 200.0, 0.0), Vec3d(2.0, 1.0, 1.0))));
            // 정보 없음: 빈 결과(out은 비운다).
            CHECK(out.TryPushBack(42));
            REQUIRE(ism.GetInstancesOverlappingSphere(Vec3d::Zero(), 1000.0, out));
            CHECK(out.IsEmpty());
            REQUIRE(ism.GetInstancesOverlappingBox(
                Box<double>{Vec3d(-1000.0, -1000.0, -1000.0), Vec3d(1000.0, 1000.0, 1000.0)}, out));
            CHECK(out.IsEmpty());

            REQUIRE(cube.Apply(ism, allocator));
            const ComponentBounds& mesh = ism.LoadedMeshInfo().bounds;
            const double meshRadius = mesh.sphereRadius;
            CHECK(meshRadius > 0.0 && NearVector(mesh.origin, 0.0, 0.0, 0.0));
            REQUIRE(ism.GetInstancesOverlappingSphere(Vec3d::Zero(), 1000.0, out));
            CHECK(SameIndices(out, {0, 1}));

            // 구 경계: A 구(중심 (100, 0, 0), 반지름 R)와 거리 R + 5에서 반지름 5 = 접함.
            const Vec3d probe(100.0 + meshRadius + 5.0, 0.0, 0.0);
            REQUIRE(ism.GetInstancesOverlappingSphere(probe, 5.0, out));
            CHECK(SameIndices(out, {0}));
            REQUIRE(ism.GetInstancesOverlappingSphere(probe, 5.0 - 1.0e-5, out));
            CHECK(SameIndices(out, {0}));
            REQUIRE(ism.GetInstancesOverlappingSphere(probe, 5.0 - 1.0e-3, out));
            CHECK(out.IsEmpty());
            // B 구 반지름은 R × 최대 축 길이 2다.
            const Vec3d nearB(0.0, 200.0 + 2.0 * meshRadius + 1.0, 0.0);
            REQUIRE(ism.GetInstancesOverlappingSphere(nearB, 1.0, out));
            CHECK(SameIndices(out, {1}));
            REQUIRE(ism.GetInstancesOverlappingSphere(nearB, 0.99, out));
            CHECK(out.IsEmpty());

            // 상자: 경계 포함.
            Box<double> touching{Vec3d(110.0, -1.0, -1.0), Vec3d(120.0, 1.0, 1.0)};
            REQUIRE(ism.GetInstancesOverlappingBox(touching, out));
            CHECK(SameIndices(out, {0}));
            Box<double> apart{Vec3d(110.001, -1.0, -1.0), Vec3d(120.0, 1.0, 1.0)};
            REQUIRE(ism.GetInstancesOverlappingBox(apart, out));
            CHECK(out.IsEmpty());
            // B 상자는 월드 (−10..10, 180..220).
            Box<double> besideB{Vec3d(-1.0, 220.0, -1.0), Vec3d(1.0, 230.0, 1.0)};
            REQUIRE(ism.GetInstancesOverlappingBox(besideB, out));
            CHECK(SameIndices(out, {1}));

            // 컴포넌트 frame: 위치 (1000, 0, 0), Yaw 90, scale (2, 1, 1). A 월드 중심은 (1000, 200,
            // 0)이지만 질의는 UE Inverse 근사(ERD161 — 역 이동 뒤 역 scale, 역 회전 순)로 옮긴다:
            // 월드 p → InvRot(InvScale·(p − T)). (1000, 100, 0) → local (100, 0, 0) = A 중심,
            // (1000, 200, 0) → local (200, 0, 0)이라 A와 떨어진다.
            REQUIRE(ism.SetRelativeLocation(Vec3d(1000.0, 0.0, 0.0)));
            REQUIRE(ism.SetRelativeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
            REQUIRE(ism.SetRelativeScale(Vec3d(2.0, 1.0, 1.0)));
            REQUIRE(ism.GetInstancesOverlappingSphere(Vec3d(1000.0, 100.0, 0.0), 1.0, out));
            CHECK(SameIndices(out, {0}));
            REQUIRE(ism.GetInstancesOverlappingSphere(Vec3d(1000.0, 200.0, 0.0), 1.0, out));
            CHECK(out.IsEmpty());
            // local 질의는 컴포넌트 공간 그대로다.
            REQUIRE(ism.GetInstancesOverlappingSphere(Vec3d(100.0, 0.0, 0.0), 1.0, out, false));
            CHECK(SameIndices(out, {0}));
            REQUIRE(ism.GetInstancesOverlappingSphere(Vec3d(100.0, 0.0, 0.0), 1.0, out));
            CHECK(out.IsEmpty());
            // world 상자: 근사 역변환이 A 중심으로 옮기는 (1000, 100, 0) 주변(local x 99..101).
            Box<double> aroundA{Vec3d(999.0, 99.0, -1.0), Vec3d(1001.0, 101.0, 1.0)};
            REQUIRE(ism.GetInstancesOverlappingBox(aroundA, out));
            CHECK(SameIndices(out, {0}));
            Box<double> localA{Vec3d(99.0, -1.0, -1.0), Vec3d(101.0, 1.0, 1.0)};
            REQUIRE(ism.GetInstancesOverlappingBox(localA, out, false));
            CHECK(SameIndices(out, {0}));

            // 잘못된 입력.
            CHECK(ErrorOf(ism.GetInstancesOverlappingSphere(Vec3d::Zero(), -1.0, out)) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.GetInstancesOverlappingSphere(Vec3d::Zero(), NAN, out)) ==
                  ErrorCode::InvalidArgument);
            CHECK(ErrorOf(ism.GetInstancesOverlappingSphere(Vec3d(NAN, 0.0, 0.0), 1.0, out)) ==
                  ErrorCode::InvalidArgument);
            Box<double> inverted{Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 1.0)};
            CHECK(ErrorOf(ism.GetInstancesOverlappingBox(inverted, out)) ==
                  ErrorCode::InvalidArgument);
            Box<double> infinite{Vec3d(0.0, 0.0, 0.0), Vec3d(INFINITY, 1.0, 1.0)};
            CHECK(ErrorOf(ism.GetInstancesOverlappingBox(infinite, out)) ==
                  ErrorCode::InvalidArgument);
        }));
    REQUIRE(world.Shutdown());
}

// 43.9절 시험 3: 필드 setter(경로 쓰기·원소 지우기) 맞추기 — 번호를 모르는 인스턴스 배열 길이
// 변경은 끝에서 맞추고 custom data가 있으면 Warning(ERD162), custom data 길이 변경은 Warning 뒤 0
// 채움, numCustomDataFloats 변경은 0으로 다시 만듦·음수는 Warning 뒤 0, 잘못된 변환은 Warning 뒤
// 항등(ERD163), 모두 bounds 무효화·Reset 통지.
TEST(InstancedStaticMesh_FieldSettersReconcile) {
    WarningCounter diagnostics("(InstancedStaticMeshCustomDataSize)");
    WarningCounter transforms("(InstancedStaticMeshInstanceTransform)");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(diagnostics) && logs.AddSink(transforms));
    LogInstallScope installed(logs);

    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    CubeMesh cube(fixture);
    REQUIRE(cube.mesh != nullptr);
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    Allocator& allocator = fixture.allocator;
    Recorder recorder;
    using Type = InstanceIndexUpdateType;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(cube.Apply(ism, allocator));
            REQUIRE(ism.AddInstanceIndexListener(recorder));
            REQUIRE(ism.SetNumCustomDataFloats(2));
            for (int32 at = 0; at < 3; ++at) {
                REQUIRE(ism.AddInstance(At(100.0 * at, 0.0, 0.0)));
                const float values[] = {static_cast<float>(at) + 1.0f,
                                        static_cast<float>(at) + 0.5f};
                REQUIRE(ism.SetCustomData(at, Span<const float>(values, 2)));
            }

            // custom data는 [1, 0.5, 2, 1.5, 3, 2.5]다.
            CHECK(NearVector(ism.Bounds().origin, 100.0, 0.0, 0.0));
            recorder.Clear();
        }));

    // 편집 밖에서 인스턴스 0을 지운다: 번호를 모르므로 끝을 잘라 맞추고(남은 인스턴스가 지운
    // 인스턴스의 값을 갖는다) Warning, Reset(새 수 − 1).
    REQUIRE(RemovePath(fixture, handle, "perInstanceSmData[0]"));
    static_cast<void>(logs.Pump());
    CHECK(diagnostics.warnings == 1);
    CHECK(recorder.calls == 1 && recorder.Is(0, Type::Reset, 1));
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.GetInstanceCount() == 2);
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {1.0f, 0.5f, 2.0f, 1.5f}));
            // bounds 무효화: 인스턴스 (100, 0, 0)·(200, 0, 0).
            CHECK(NearVector(ism.Bounds().origin, 150.0, 0.0, 0.0));
        }));

    // custom data 원소를 지운다: Warning 뒤 0으로 채운다.
    recorder.Clear();
    REQUIRE(RemovePath(fixture, handle, "perInstanceSmCustomData[0]"));
    static_cast<void>(logs.Pump());
    CHECK(diagnostics.warnings == 2);
    CHECK(recorder.calls == 1 && recorder.Is(0, Type::Reset, 1));
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {0.5f, 2.0f, 1.5f, 0.0f}));
        }));

    // custom data 값 하나 쓰기(길이 그대로): Warning 없이 Reset.
    recorder.Clear();
    REQUIRE(WritePath(fixture, handle, "perInstanceSmCustomData[3]", FloatValue(allocator, 9.0f)));
    static_cast<void>(logs.Pump());
    CHECK(diagnostics.warnings == 2);
    CHECK(recorder.calls == 1 && recorder.Is(0, Type::Reset, 1));

    // numCustomDataFloats 변경: 0으로 다시 만든다.
    recorder.Clear();
    REQUIRE(WritePath(fixture, handle, "numCustomDataFloats", IntValue(allocator, 3)));
    static_cast<void>(logs.Pump());
    CHECK(diagnostics.warnings == 2);
    CHECK(recorder.calls == 1 && recorder.Is(0, Type::Reset, 1));
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.NumCustomDataFloats() == 3);
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {0, 0, 0, 0, 0, 0}));
        }));

    // 편집 밖에서 끝에 원소 넣기(기본 원소 — 원점): 끝을 0으로 늘리고 Warning(번호를 모른다),
    // Reset(2), bounds 무효화.
    recorder.Clear();
    REQUIRE(InsertPath(fixture, handle, "perInstanceSmData[2]"));
    static_cast<void>(logs.Pump());
    CHECK(diagnostics.warnings == 3);
    CHECK(recorder.calls == 1 && recorder.Is(0, Type::Reset, 2));
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.GetInstanceCount() == 3 && ism.PerInstanceSmCustomData().Size() == 9);
            // 인스턴스 (100, 0, 0)·(200, 0, 0)·(0, 0, 0).
            CHECK(NearVector(ism.Bounds().origin, 100.0, 0.0, 0.0));
        }));

    // 잘못된 변환(경로 쓰기는 API 검증을 거치지 않는다): Warning 뒤 항등(ERD163).
    recorder.Clear();
    REQUIRE(WritePath(fixture, handle, "perInstanceSmData[1].transform.translation.x",
                      DoubleValue(allocator, NAN)));
    static_cast<void>(logs.Pump());
    CHECK(transforms.warnings == 1 && diagnostics.warnings == 3);
    CHECK(recorder.calls == 1 && recorder.Is(0, Type::Reset, 2));
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            auto value = ism.GetInstanceTransform(1);
            REQUIRE(value);
            CHECK(NearVector(value.Value().translation, 0.0, 0.0, 0.0));
            CHECK(NearVector(value.Value().scale, 1.0, 1.0, 1.0));
            // 인스턴스 (100, 0, 0)·(0, 0, 0)·(0, 0, 0).
            CHECK(NearVector(ism.Bounds().origin, 50.0, 0.0, 0.0));
        }));

    // numCustomDataFloats 음수(경로 쓰기는 Min을 보지 않는다): Warning 뒤 0.
    recorder.Clear();
    REQUIRE(WritePath(fixture, handle, "numCustomDataFloats", IntValue(allocator, -2)));
    static_cast<void>(logs.Pump());
    CHECK(diagnostics.warnings == 4);
    CHECK(recorder.calls == 1 && recorder.Is(0, Type::Reset, 2));
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.NumCustomDataFloats() == 0 && ism.PerInstanceSmCustomData().IsEmpty());
        }));

    // custom data가 없으면 번호를 모르는 길이 변경도 Warning이 없다.
    recorder.Clear();
    REQUIRE(RemovePath(fixture, handle, "perInstanceSmData[0]"));
    static_cast<void>(logs.Pump());
    CHECK(diagnostics.warnings == 4 && transforms.warnings == 1);
    CHECK(recorder.calls == 1 && recorder.Is(0, Type::Reset, 1));
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.RemoveInstanceIndexListener(InstanceIndexListenerHandle{1}));
        }));
    REQUIRE(world.Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
// 43.9절 시험 3: 편집기 원소 편집(CN-D16 개정 27 원소 번호)은 custom data 묶음을 번호대로 넣고
// 지운다(ERD162 — Warning 없음, Reset 하나). 편집은 custom data를 동반 필드로 알리고, undo는
// 세 필드를 함께 되돌린다(데이터 유지, Warning 없음).
TEST(InstancedStaticMesh_EditorElementEdits) {
    WarningCounter diagnostics("(InstancedStaticMeshCustomDataSize)");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(diagnostics));
    LogInstallScope installed(logs);

    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    Recorder recorder;
    using Type = InstanceIndexUpdateType;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(ism.AddInstanceIndexListener(recorder));
            REQUIRE(ism.SetNumCustomDataFloats(2));
            for (int32 at = 0; at < 4; ++at) {
                REQUIRE(ism.AddInstance(At(10.0 * at, 0.0, 0.0)));
                const float values[] = {static_cast<float>(at) + 1.0f,
                                        static_cast<float>(at) + 0.5f};
                REQUIRE(ism.SetCustomData(at, Span<const float>(values, 2)));
            }

            recorder.Clear();
        }));

    ObjectRegistry& registry = world.Objects();
    EditObservers observers(fixture.allocator);
    CompanionWatcher watcher;
    REQUIRE(observers.Add(watcher));
    registry.SetEditObservers(&observers);
    const Guid instancesField = IsmFieldId("perInstanceSmData");
    const Guid countField = IsmFieldId("numCustomDataFloats");
    const Guid customField = IsmFieldId("perInstanceSmCustomData");
    REQUIRE(instancesField != Guid{} && countField != Guid{} && customField != Guid{});

    // undo 기록(편집 전 세 필드).
    DetachedValue instancesBox(registry.ObjectAllocator());
    DetachedValue countBox(registry.ObjectAllocator());
    DetachedValue customBox(registry.ObjectAllocator());
    REQUIRE(CaptureUndoValue(registry, world.Access(), handle, instancesField, instancesBox));
    REQUIRE(CaptureUndoValue(registry, world.Access(), handle, countField, countBox));
    REQUIRE(CaptureUndoValue(registry, world.Access(), handle, customField, customBox));

    // 가운데 지우기(1): 그 묶음만 빠진다(UE RemoveInstanceInternal(i, true)와 같다).
    auto removed =
        EditElement(fixture, handle, EditChangeKind::ElementRemoved, 1, "perInstanceSmData[1]");
    REQUIRE(removed && removed.Value().written == 1);
    CHECK(watcher.batches == 1 && watcher.companions == 1 && watcher.first == customField);
    CHECK(recorder.calls == 1 && recorder.Is(0, Type::Reset, 2));
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.GetInstanceCount() == 3);
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {1, 0.5f, 3, 2.5f, 4, 3.5f}));
        }));

    // 가운데 넣기(1): 그 자리에 0 묶음(UE는 끝에 붙인다 — ERD162).
    recorder.Clear();
    auto inserted =
        EditElement(fixture, handle, EditChangeKind::ElementAdded, 1, "perInstanceSmData[1]");
    REQUIRE(inserted && inserted.Value().written == 1);
    CHECK(recorder.calls == 1 && recorder.Is(0, Type::Reset, 3));
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {1, 0.5f, 0, 0, 3, 2.5f, 4, 3.5f}));
        }));

    // 복제(0): 사본은 바로 뒤(1)이고 custom data는 0이다(UE와 같다), 변환은 원본과 같다.
    auto duplicated =
        EditElement(fixture, handle, EditChangeKind::ElementDuplicated, 0, "perInstanceSmData[0]");
    REQUIRE(duplicated && duplicated.Value().written == 1);
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.GetInstanceCount() == 5);
            CHECK(
                SameFloats(ism.PerInstanceSmCustomData(), {1, 0.5f, 0, 0, 0, 0, 3, 2.5f, 4, 3.5f}));
            auto copy = ism.GetInstanceTransform(1);
            REQUIRE(copy);
            CHECK(NearVector(copy.Value().translation, 0.0, 0.0, 0.0));
        }));

    // 끝에 더하기(번호 없음): 끝에 0 묶음.
    auto appended = EditElement(fixture, handle, EditChangeKind::ElementAdded, NoEditElement,
                                "perInstanceSmData[5]");
    REQUIRE(appended && appended.Value().written == 1);
    static_cast<void>(logs.Pump());
    CHECK(diagnostics.warnings == 0);
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.GetInstanceCount() == 6);
            CHECK(SameFloats(ism.PerInstanceSmCustomData(),
                             {1, 0.5f, 0, 0, 0, 0, 3, 2.5f, 4, 3.5f, 0, 0}));
        }));

    // 개수도 바꾼다(3 — 0으로 다시 만듦). undo가 개수를 되돌릴 때 custom data도 함께 돌아와 길이가
    // 맞으므로 0으로 다시 만들지 않는다(43.2절 유지 조건).
    REQUIRE(WritePath(fixture, handle, "numCustomDataFloats", IntValue(fixture.allocator, 3)));

    // undo: 세 필드를 함께 되돌린다 — 맞춘 값이 그대로 남는다(Warning 없음).
    recorder.Clear();
    const Guid fields[] = {instancesField, countField, customField};
    DetachedValue* const boxes[] = {&instancesBox, &countBox, &customBox};
    const UndoTarget target{
        handle, Span<const Guid>(fields, 3), Span<DetachedValue* const>(boxes, 3), {}, {}};
    auto undone = ApplyUndo(registry, world.Access(), Span<const UndoTarget>(&target, 1));
    REQUIRE(undone && undone.Value().written == 1);
    static_cast<void>(logs.Pump());
    CHECK(diagnostics.warnings == 0);
    CHECK(recorder.calls >= 1 && recorder.Is(recorder.size - 1, Type::Reset, 3));
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.GetInstanceCount() == 4 && ism.NumCustomDataFloats() == 2);
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {1, 0.5f, 2, 1.5f, 3, 2.5f, 4, 3.5f}));
            CHECK(ism.RemoveInstanceIndexListener(InstanceIndexListenerHandle{1}));
        }));

    registry.SetEditObservers(nullptr);
    REQUIRE(world.Shutdown());
}
#endif

// 43.9절 시험 2: 저장 왕복(인스턴스·custom data·거리·seed 0)과 길이 어긋난 저장 데이터의 등록
// 맞추기(짧음 → 0 채움, 김 → 자름, 음수 개수 → 0 — Warning), 어긋나지 않으면 그대로.
TEST(InstancedStaticMesh_SaveRoundTripAndRegisterReconcile) {
    WarningCounter diagnostics("(InstancedStaticMeshCustomDataSize)");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(diagnostics));
    LogInstallScope installed(logs);

    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    Allocator& allocator = fixture.allocator;
    auto level = world.CreateLevel("Forest");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    ObjectHandle actor;
    ObjectHandle components[4];
    for (ObjectHandle& component : components) {
        component = fixture.AddInstanced(actor, params);
        REQUIRE(!component.IsNull());
    }

    // 0: 그대로(seed 0·거리·custom), 1: custom 짧음, 2: custom 김, 3: 음수 개수.
    for (usize which = 0; which < 4; ++which) {
        CHECK(world.With<InstancedStaticMeshComponent>(
            components[which], [&](InstancedStaticMeshComponent& ism) noexcept {
                REQUIRE(ism.SetNumCustomDataFloats(2));
                REQUIRE(ism.AddInstance(At(1.0, 2.0, 3.0)));
                REQUIRE(ism.AddInstance(Turned(30.0, Vec3d(4.0, 5.0, 6.0), Vec3d(1.0, 2.0, 3.0))));
                const float values[] = {1, 2, 3, 4};
                REQUIRE(ism.SetCustomDataRange(0, 1, Span<const float>(values, 4)));
                ism.SetCullDistances(300, 600);
                ism.SetInstanceMinDrawDistance(10);
                if (which == 1) {
                    REQUIRE(RawRemove(fixture, ism, "perInstanceSmCustomData[3]"));
                } else if (which == 2) {
                    REQUIRE(RawInsert(fixture, ism, "perInstanceSmCustomData[4]",
                                      FloatValue(allocator, 5.0f)));
                } else if (which == 3) {
                    REQUIRE(RawWrite(fixture, ism, "numCustomDataFloats", IntValue(allocator, -1)));
                }
            }));
    }

    // Raw 쓰기는 setter를 거치지 않았다(아직 맞추지 않음).
    CHECK(world.With<InstancedStaticMeshComponent>(
        components[1], [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.PerInstanceSmCustomData().Size() == 3);
        }));
    static_cast<void>(logs.Pump());
    CHECK(diagnostics.warnings == 0);

    Array<uint8> saved(allocator);
    {
        auto bytes = SaveObjectGraph(allocator, world.Objects(), world.Access(), level.Value());
        REQUIRE(bytes);
        saved = Move(bytes.Value());
    }

    REQUIRE(world.Shutdown());

    // 다른 World에 편입한다(등록 = OnRegister 맞추기).
    Fixture other(WorldKind::Editor);
    REQUIRE(other.registered);
    World& target = *other.world;
    REQUIRE(target.Initialize());
    {
        auto permit = target.BeginExternalCreation();
        REQUIRE(permit);
        ObjectGraphLoadOptions load;
        load.worldOnlyCreationKey = permit.Value().CreationKey();
        auto root = LoadObjectGraph(other.allocator, target.Objects(), other.types, target.Access(),
                                    saved.View(), load);
        REQUIRE(root);
        auto adopted = target.AdoptLevel(Move(root.Value()), LevelAdoptOptions{});
        permit.Value().Release();
        REQUIRE(adopted);
    }

    static_cast<void>(logs.Pump());
    // 짧음·김 각각 길이 Warning 1, 음수는 개수 Warning 1 + 길이 Warning 1.
    CHECK(diagnostics.warnings == 4);

    // 편입한 Actor의 ISM을 순서대로 찾는다.
    ObjectHandle loaded[4];
    usize found = 0;
    target.ForEachLevel([&](ObjectHandle levelHandle) noexcept {
        static_cast<void>(target.With<Level>(levelHandle, [&](Level& value) noexcept {
            for (const ObjectHandle actorHandle : value.Actors()) {
                static_cast<void>(target.With<Actor>(actorHandle, [&](Actor& owner) noexcept {
                    for (const ObjectHandle component : owner.Components()) {
                        const bool instanced =
                            target
                                .With<InstancedStaticMeshComponent>(
                                    component, [](InstancedStaticMeshComponent&) noexcept {})
                                .IsOk();
                        if (instanced && found < 4) {
                            loaded[found] = component;
                            ++found;
                        }
                    }
                }));
            }
        }));
    });
    REQUIRE(found == 4);

    CHECK(target.With<InstancedStaticMeshComponent>(
        loaded[0], [](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(ism.GetInstanceCount() == 2);
            auto second = ism.GetInstanceTransform(1);
            REQUIRE(second);
            CHECK(NearVector(second.Value().translation, 4.0, 5.0, 6.0));
            CHECK(NearVector(second.Value().scale, 1.0, 2.0, 3.0));
            CHECK(ism.NumCustomDataFloats() == 2);
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {1, 2, 3, 4}));
            CHECK(ism.InstancingRandomSeed() == 0);
            CHECK(ism.InstanceStartCullDistance() == 300 && ism.InstanceEndCullDistance() == 600 &&
                  ism.InstanceMinDrawDistance() == 10);
        }));
    CHECK(target.With<InstancedStaticMeshComponent>(
        loaded[1], [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {1, 2, 3, 0}));
        }));
    CHECK(target.With<InstancedStaticMeshComponent>(
        loaded[2], [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(SameFloats(ism.PerInstanceSmCustomData(), {1, 2, 3, 4}));
        }));
    CHECK(target.With<InstancedStaticMeshComponent>(
        loaded[3], [](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(ism.NumCustomDataFloats() == 0 && ism.PerInstanceSmCustomData().IsEmpty());
            CHECK(ism.GetInstanceCount() == 2);
        }));
    REQUIRE(target.Shutdown());
}

// 43.9절 시험 4: 할당 실패 주입 — 변경 API는 OutOfMemory이고 데이터·통지가 그대로다.
TEST(InstancedStaticMesh_AllocationFailureLeavesStateUnchanged) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    ObjectHandle actor;
    const ObjectHandle handle = fixture.AddInstanced(actor);
    REQUIRE(!handle.IsNull());
    test::NFailAllocator& gate = fixture.gate;
    Recorder recorder;
    CHECK(world.With<InstancedStaticMeshComponent>(handle, [&](InstancedStaticMeshComponent&
                                                                   ism) noexcept {
        REQUIRE(ism.AddInstanceIndexListener(recorder));
        REQUIRE(ism.SetNumCustomDataFloats(1));
        // 실패 지점을 하나씩 옮기며 같은 호출을 되풀이한다. 성공하면 끝이다.
        const auto exhaust = [&](auto&& call, auto&& unchanged) noexcept {
            uint32 failures = 0;
            for (uint64 attempt = 1; attempt < 64; ++attempt) {
                recorder.Clear();
                gate.FailOnAttempt(attempt);
                const ErrorCode error = call();
                const uint64 attempts = gate.Attempts();
                gate.DisableFailure();
                if (error == ErrorCode::None) {
                    return failures;
                }

                CHECK(error == ErrorCode::OutOfMemory);
                CHECK(recorder.calls == 0);
                CHECK(unchanged());
                CHECK(attempts >= attempt);
                ++failures;
            }

            CHECK(false);
            return failures;
        };

        const int32 before = ism.GetInstanceCount();
        uint32 failures = exhaust(
            [&]() noexcept {
                auto added = ism.AddInstance(At(1.0, 0.0, 0.0));
                return added ? ErrorCode::None : added.Error();
            },
            [&]() noexcept {
                return ism.GetInstanceCount() == before &&
                       ism.PerInstanceSmCustomData().Size() == static_cast<usize>(before);
            });
        CHECK(failures >= 2);
        CHECK(ism.GetInstanceCount() == 1 && recorder.Is(0, InstanceIndexUpdateType::Added, 0));

        // 번호 목록도 gate로 할당한다(인스턴스 배열은 AddInstance의 성장 여유로 이미 넉넉하다).
        Array<int32> indices(gate);
        const Transform many[] = {At(2.0, 0.0, 0.0), At(3.0, 0.0, 0.0), At(4.0, 0.0, 0.0)};
        failures = exhaust(
            [&]() noexcept {
                return ErrorOf(ism.AddInstances(Span<const Transform>(many, 3), false, &indices));
            },
            [&]() noexcept {
                return ism.GetInstanceCount() == 1 && indices.IsEmpty() &&
                       ism.PerInstanceSmCustomData().Size() == 1;
            });
        CHECK(failures >= 1);
        CHECK(ism.GetInstanceCount() == 4 && SameIndices(indices, {1, 2, 3}));

        failures = exhaust([&]() noexcept { return ErrorOf(ism.SetNumCustomDataFloats(4)); },
                           [&]() noexcept {
                               return ism.NumCustomDataFloats() == 1 &&
                                      ism.PerInstanceSmCustomData().Size() == 4;
                           });
        CHECK(failures >= 1);
        CHECK(ism.PerInstanceSmCustomData().Size() == 16);

        const int32 several[] = {0, 2};
        failures = exhaust(
            [&]() noexcept { return ErrorOf(ism.RemoveInstances(Span<const int32>(several, 2))); },
            [&]() noexcept { return ism.GetInstanceCount() == 4; });
        CHECK(failures >= 1);
        CHECK(ism.GetInstanceCount() == 2);

        // 용량을 이미 확보했으면 실패 지점이 없을 수 있다(실패하면 무변경이어야 한다).
        const auto xOf = [&](int32 index) noexcept {
            auto value = ism.GetInstanceTransform(index);
            return value ? value.Value().translation.x : -1.0;
        };
        static_cast<void>(exhaust(
            [&]() noexcept { return ErrorOf(ism.UpdateInstanceTransform(0, At(7.0, 0.0, 0.0))); },
            [&]() noexcept { return xOf(0) != 7.0; }));
        CHECK(Near(xOf(0), 7.0));
        const Transform pair[] = {At(8.0, 0.0, 0.0), At(9.0, 0.0, 0.0)};
        static_cast<void>(exhaust(
            [&]() noexcept {
                return ErrorOf(
                    ism.BatchUpdateInstancesTransforms(0, Span<const Transform>(pair, 2)));
            },
            [&]() noexcept { return xOf(1) != 9.0; }));
        CHECK(Near(xOf(0), 8.0) && Near(xOf(1), 9.0));
        static_cast<void>(exhaust([&]() noexcept { return ErrorOf(ism.RemoveInstance(1)); },
                                  [&]() noexcept { return ism.GetInstanceCount() == 2; }));
        CHECK(ism.GetInstanceCount() == 1);

        // 구독 추가: 실패하면 다음 통지를 받지 않는다.
        Recorder extra;
        InstanceIndexListenerHandle extraHandle{};
        static_cast<void>(exhaust(
            [&]() noexcept {
                auto added = ism.AddInstanceIndexListener(extra);
                if (added) {
                    extraHandle = added.Value();
                }

                return added ? ErrorCode::None : added.Error();
            },
            [&]() noexcept { return extraHandle.IsNull(); }));
        REQUIRE(!extraHandle.IsNull());
        static_cast<void>(exhaust([&]() noexcept { return ErrorOf(ism.ClearInstances()); },
                                  [&]() noexcept { return ism.GetInstanceCount() == 1; }));
        CHECK(ism.GetInstanceCount() == 0);
        CHECK(extra.calls == 1 && extra.Is(0, InstanceIndexUpdateType::Cleared, 0));
        REQUIRE(ism.RemoveInstanceIndexListener(extraHandle));

        failures = exhaust([&]() noexcept { return ErrorOf(ism.ReserveInstances(1000)); },
                           [&]() noexcept { return ism.GetInstanceCount() == 0; });
        CHECK(failures >= 1);
        REQUIRE(ism.RemoveInstanceIndexListener(InstanceIndexListenerHandle{1}));
    }));
    REQUIRE(world.Shutdown());
}

} // namespace instanced_static_mesh_component_tests_file
