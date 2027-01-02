#include <Core/Function.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshPrimitives.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <MeshModelingTools/MeshModelingToolsModule.h>
#include <MeshModelingTools/MeshToolHost.h>
#include <MeshModelingTools/MeshToolRegistry.h>
#include <MeshModelingTools/MeshToolSession.h>
#include <MeshModelingTools/Tools/OffsetToolSettings.generated.h>
#include <MeshModelingTools/Tools/OffsetToolSettings.h>
#include <MeshModelingTools/Tools/SmoothToolSettings.generated.h>
#include <MeshModelingTools/Tools/SmoothToolSettings.h>
#include <MeshModelingTools/Tools/StandardMeshTools.h>
#include <MeshOperations/DiffuseMesh.h>
#include <MeshOperations/MeshOperationStop.h>
#include <MeshOperations/OffsetMesh.h>
#include <MeshOperations/OffsetMeshImplicit.h>
#include <MeshOperations/SmoothMesh.h>
#include <MeshOperations/SmoothMeshImplicit.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// Smooth와 Offset 도구의 시험이다(Docs/Design/MeshModeling 4.4절). 세션으로 켜고, 미리 보인 메시와
// 넘긴 메시를 계산 함수의 결과와 견준다.
namespace standard_mesh_tools_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

struct ToolsHost final : MeshToolHost {
    ToolsHost() noexcept
        : types(allocator), registration(types, allocator),
          registry(allocator, types, {0x4D4D5354, 1}), mesh(allocator), shown(allocator),
          editing(allocator, registry, registry.OwnerAccess(), {}), scheduler(allocator),
          tools(allocator), session(allocator, tools, *this) {
    }

    bool Start() noexcept {
        return RegisterMeshModelingToolsTypes(registration) && editing.Start() &&
               BuildCubeMesh(mesh, 10.0) && scheduler.Start({.workerCount = 1}) &&
               standard.Register(tools, {}) && session.Open();
    }

    TransactionHistory& History() noexcept override {
        return editing.History();
    }
    const DynamicMesh& Mesh() const noexcept override {
        return mesh;
    }
    Result<void> Commit(DynamicMesh&& edited) noexcept override {
        // 넘길 때는 미리보기가 그 메시를 가리키지 않는다.
        CHECK(preview == nullptr);
        if (commitError != ErrorCode::None) {
            // 실패해도 넘긴 메시는 남지 않을 수 있다(SkinnedEditMesh::Commit).
            const DynamicMesh dropped = Move(edited);
            return Result<void>::Failure(commitError);
        }

        mesh = Move(edited);
        ++commits;
        return Result<void>::Success();
    }
    Result<void> ApplyToAsset() noexcept override {
        return Result<void>::Success();
    }
    Result<WorkerScheduler*> Workers() noexcept override {
        return hasWorkers ? Result<WorkerScheduler*>::Success(&scheduler)
                          : Result<WorkerScheduler*>::Failure(ErrorCode::Unsupported);
    }
    void ShowPreview(const DynamicMesh* next) noexcept override {
        preview = next;
    }
    void ShowNotice(const Text& notice) noexcept override {
        hasNotice = !notice.IsEmpty();
    }

    // 넣어 둔 계산이 끝날 때까지 기다린 뒤 세션을 한 번 돌린다. worker가 하나라 뒤에 넣은 빈 작업이
    // 끝나면 앞의 것도 끝났다.
    void Compute() noexcept {
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            allocator, [](WorkerTaskContext&) noexcept {});
        REQUIRE(body);
        auto marker = scheduler.Submit(Move(body.Value()));
        REQUIRE(marker);
        CHECK(marker.Value().Wait());
        session.Tick(0.1);
    }

    // 켜진 도구의 설정 필드를 세부 창처럼 고친다.
    template <class T, class Fill>
    bool Set(StringView path, Fill&& fill) noexcept {
        auto lease = types.Acquire(TypeIdOf<T>());
        PropertyPathBuffer parsed;
        if (!lease || !ParsePropertyPath(lease.Value(), path, parsed)) {
            return false;
        }

        FieldValue value(allocator);
        fill(value);
        const ObjectHandle objects[] = {session.Settings()};
        return EditField(registry, registry.OwnerAccess(), objects, parsed.View(), value,
                         EditChangeKind::Committed, EditOrigin::User)
            .IsOk();
    }

    template <class T, class Kind>
    bool SetType(Kind kind) noexcept {
        return Set<T>("type", [kind](FieldValue& value) noexcept {
            value.kind = ValueKind::Enum;
            value.signedInteger = static_cast<int64>(kind);
            value.type = TypeIdOf<Kind>();
        });
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    DynamicMesh mesh;
    DynamicMesh shown;
    RegistryEditing editing;
    WorkerScheduler scheduler;
    const DynamicMesh* preview = nullptr;
    ErrorCode commitError = ErrorCode::None;
    bool hasWorkers = true;
    bool hasNotice = false;
    uint32 commits = 0;
    MeshToolRegistry tools;
    StandardMeshTools standard;
    MeshToolSession session;
};

class NeverStop final : public MeshOperationStop {
public:
    bool IsRequested() const noexcept override {
        return false;
    }
};

bool SamePositions(const DynamicMesh& left, const DynamicMesh& right) noexcept {
    if (left.VertexIdLimit() != right.VertexIdLimit()) {
        return false;
    }

    for (uint32 vertex = 0; vertex < left.VertexIdLimit(); ++vertex) {
        const Vec3d a = left.Position(vertex);
        const Vec3d b = right.Position(vertex);
        if (a.x != b.x || a.y != b.y || a.z != b.z) {
            return false;
        }
    }

    return true;
}

// 지금 설정의 미리보기가 mesh에 run을 부른 결과와 같은가다.
template <class Run>
bool PreviewIs(ToolsHost& host, Run&& run) noexcept {
    DynamicMesh expected(host.allocator);
    const NeverStop never;
    return expected.CopyFrom(host.mesh) && run(expected, never) && host.preview != nullptr &&
           SamePositions(*host.preview, expected) && !SamePositions(*host.preview, host.mesh);
}

} // namespace

TEST(StandardMeshTools_Registers) {
    ToolsHost host;
    REQUIRE(host.Start());
    CHECK(host.standard.Register(host.tools, {}).Error() == ErrorCode::AlreadyExists);
    REQUIRE(host.tools.Count() == 2u);
    CHECK(host.tools.At(0).id == "Smooth" && host.tools.At(1).id == "Offset" &&
          host.tools.At(0).group == "Deform" && host.tools.At(1).group == "Deform");
    host.standard.Release();
    CHECK(host.tools.Count() == 0u);
}

// 켜면 계산하고, 끝난 결과를 보인다. 수락하면 한 번 넘기고 미리보기를 거둔다.
TEST(StandardMeshTools_SmoothAccepts) {
    ToolsHost host;
    REQUIRE(host.Start());
    REQUIRE(host.session.Start("Smooth"));
    CHECK(host.session.NeedsTick() && !host.session.CanAccept() && host.preview == nullptr);
    host.Compute();
    REQUIRE(host.session.CanAccept());
    CHECK(!host.session.NeedsTick());
    CHECK(PreviewIs(host, [](DynamicMesh& mesh, const MeshOperationStop& stop) noexcept {
        return SmoothMesh(mesh, {}, stop);
    }));
    REQUIRE(host.shown.CopyFrom(*host.preview));

    // 넘기지 못하면 도구가 남아 다시 계산한다.
    host.commitError = ErrorCode::OutOfMemory;
    CHECK(host.session.End(MeshToolEnd::Accept).Error() == ErrorCode::OutOfMemory);
    CHECK(host.session.IsActive() && !host.session.CanAccept() && host.preview == nullptr);
    host.Compute();
    REQUIRE(host.preview != nullptr);
    CHECK(SamePositions(*host.preview, host.shown));

    host.commitError = ErrorCode::None;
    REQUIRE(host.session.End(MeshToolEnd::Accept));
    CHECK(host.commits == 1u && host.preview == nullptr && SamePositions(host.mesh, host.shown));
}

// 설정을 바꾸면 다시 계산한다. 그동안 앞 결과가 보이지만 수락할 수 없다.
TEST(StandardMeshTools_SmoothTypes) {
    ToolsHost host;
    REQUIRE(host.Start());
    REQUIRE(host.session.Start("Smooth"));
    host.Compute();
    REQUIRE(host.SetType<SmoothToolSettings>(SmoothToolType::FastImplicit));
    CHECK(!host.session.CanAccept() && host.preview != nullptr);
    host.Compute();
    CHECK(host.session.CanAccept() &&
          PreviewIs(host, [](DynamicMesh& mesh, const MeshOperationStop& stop) noexcept {
              return SmoothMeshImplicit(mesh, {}, stop);
          }));

    REQUIRE(host.SetType<SmoothToolSettings>(SmoothToolType::IterativeDiffusion));
    REQUIRE(host.Set<SmoothToolSettings>("diffusionSteps", [](FieldValue& value) noexcept {
        value.kind = ValueKind::Int32;
        value.signedInteger = 3;
    }));
    host.Compute();
    CHECK(PreviewIs(host, [](DynamicMesh& mesh, const MeshOperationStop& stop) noexcept {
        return DiffuseMesh(mesh, {.steps = 3}, stop);
    }));

    // 취소하면 아무것도 넘기지 않는다.
    REQUIRE(host.session.End(MeshToolEnd::Cancel));
    CHECK(host.commits == 0u && host.preview == nullptr);

    // 지난번 설정으로 다시 켜진다.
    REQUIRE(host.session.Start("Smooth"));
    host.Compute();
    CHECK(PreviewIs(host, [](DynamicMesh& mesh, const MeshOperationStop& stop) noexcept {
        return DiffuseMesh(mesh, {.steps = 3}, stop);
    }));
    REQUIRE(host.session.Close());
    CHECK(host.preview == nullptr);
}

TEST(StandardMeshTools_OffsetTypes) {
    ToolsHost host;
    REQUIRE(host.Start());
    REQUIRE(host.session.Start("Offset"));
    REQUIRE(host.Set<OffsetToolSettings>("distance", [](FieldValue& value) noexcept {
        value.kind = ValueKind::Float32;
        value.float32 = -2.0f;
    }));
    host.Compute();
    CHECK(PreviewIs(host, [](DynamicMesh& mesh, const MeshOperationStop& stop) noexcept {
        return OffsetMesh(mesh, {.distance = -2.0}, stop);
    }));
    REQUIRE(host.Set<OffsetToolSettings>("createShell", [](FieldValue& value) noexcept {
        value.kind = ValueKind::Bool;
        value.boolean = true;
    }));
    host.Compute();
    REQUIRE(host.preview != nullptr);
    CHECK(host.preview->VertexIdLimit() == host.mesh.VertexIdLimit() * 2u);

    // 암시적 방식은 보이지 않는 Create Shell을 쓰지 않는다.
    REQUIRE(host.SetType<OffsetToolSettings>(OffsetToolType::Implicit));
    host.Compute();
    CHECK(PreviewIs(host, [](DynamicMesh& mesh, const MeshOperationStop& stop) noexcept {
        return OffsetMeshImplicit(mesh, {.distance = -2.0}, stop);
    }));
    REQUIRE(host.session.Close());
}

// 작업 스레드가 없으면 켜지지 않는다. 켠 뒤에 멈추면 알리고 수락할 수 없다.
TEST(StandardMeshTools_WithoutWorkers) {
    ToolsHost host;
    REQUIRE(host.Start());
    host.hasWorkers = false;
    CHECK(host.session.Start("Smooth").Error() == ErrorCode::Unsupported);
    CHECK(!host.session.IsActive() && host.preview == nullptr);

    host.hasWorkers = true;
    REQUIRE(host.session.Start("Smooth"));
    host.Compute();
    CHECK(host.session.CanAccept() && !host.hasNotice);
    REQUIRE(host.scheduler.Shutdown());
    REQUIRE(host.SetType<SmoothToolSettings>(SmoothToolType::FastImplicit));
    CHECK(host.hasNotice && !host.session.CanAccept() && !host.session.NeedsTick());
    REQUIRE(host.session.Close());
    CHECK(!host.hasNotice);
}

} // namespace standard_mesh_tools_tests_file
