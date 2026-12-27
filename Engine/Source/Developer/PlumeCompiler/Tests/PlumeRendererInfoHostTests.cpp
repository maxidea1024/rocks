#include "PlumePortRuntimeRig.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Math/Shapes.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Plume/MeshRendererInfoPort.generated.h>
#include <Plume/PlumeMeshBoundsLookup.h>
#include <Plume/PlumeMeshBoundsResult.h>
#include <Plume/PlumeMeshBoundsStatus.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumeRendererSourceMode.h>
#include <Plume/PlumeSpriteAlignment.h>
#include <Plume/PlumeSpriteFacing.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/SpriteRendererInfoPort.generated.h>
#include <TestSupport/Test.h>

// PU8f3 렌더러 정보 포트 호스트 실행 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.12절 HostReads): 시스템 갱신이 Object 근원 sprite 포트의
// 다섯 함수를, 입자 갱신이 mesh 포트의 세 함수를 읽고 같은 프레임 값이 렌더러 값(실행 객체를 만들
// 때 복사)이다.
namespace plume_renderer_info_host_tests_file {

using namespace rocks;
using namespace rocks::plume_compiler_test;
using namespace rocks::plume_compiler_test::port_runtime_test;

namespace {

constexpr StringView SpriteType = "SpriteRendererInfoPort";
constexpr StringView MeshType = "MeshRendererInfoPort";
constexpr StringView SpriteMember = "SpriteRendererInfo";
constexpr StringView MeshMember = "MeshRendererInfo";
constexpr uint32 Axes = 3;
constexpr int32 VmTrue = -1;
constexpr int32 VmFalse = 0;
constexpr double SpriteSubImageX = 4.0;
constexpr double SpriteSubImageY = 2.0;
constexpr double MeshSubImageX = 3.0;
constexpr double MeshSubImageY = 5.0;
constexpr double FoundLow[Axes] = {-1.0, -2.0, -3.0};
constexpr double FoundHigh[Axes] = {1.0, 2.0, 3.0};
constexpr double FoundScale[Axes] = {2.0, -1.0, 0.5};
// 음수 scale의 뒤집힌 min·max는 그대로다(PUD304).
constexpr float ScaledLow[Axes] = {-2.0f, 2.0f, -1.5f};
constexpr float ScaledHigh[Axes] = {2.0f, -2.0f, 1.5f};
// 메시 원소 둘(경계 있는 메시·빈 참조)이다.
constexpr int32 MeshCount = 2;
// 프레임 0에 생긴 입자가 프레임 1 갱신을 지난다(새 입자는 그 프레임 갱신을 건너뛴다 — 08.16절).
constexpr int32 HostFrames = 2;

PlumeTypeId TypeOf(StringView name) noexcept {
    auto found = PlumeTypeRegistry::Find(name);
    Need(static_cast<bool>(found), "renderer info port type is not registered");
    return found.Value();
}

// 찾은 메시 하나의 경계를 돌려주는 찾기다(다른 handle은 NotFound).
class OneMeshLookup final : public PlumeMeshBoundsLookup {
public:
    explicit OneMeshLookup(ObjectHandle mesh) noexcept : mesh_(mesh) {
    }

    PlumeMeshBoundsResult Find(const ObjectRef<StaticMesh>& mesh) const noexcept override {
        PlumeMeshBoundsResult result;
        if (mesh.Handle() == mesh_) {
            result.status = PlumeMeshBoundsStatus::Found;
            result.box = Box<double>(Vec3d(FoundLow[0], FoundLow[1], FoundLow[2]),
                                     Vec3d(FoundHigh[0], FoundHigh[1], FoundHigh[2]));
        }

        return result;
    }

private:
    ObjectHandle mesh_;
};

// graph front 사슬에 port → function(멤버 핀 member) → set{targets}를 더한다(출력 핀 이름 = 서술
// 출력 이름 차례).
void Read(ScriptDoc& graph, RuntimeFront& front, Guid port, PlumeTypeId type, StringView member,
          StringView function, std::initializer_list<ScriptPin> targets,
          std::initializer_list<StringView> outputs) noexcept {
    const Guid call = PortCall(graph, type, function);
    const Guid set = graph.MapSet(targets);
    graph.Connect(port, "Output", call, member);
    const StringView* output = outputs.begin();
    for (const ScriptPin& target : targets) {
        graph.Connect(call, *output, set, target.name);
        ++output;
    }

    graph.Connect(front.node, front.pin, set, "Source");
    front = RuntimeFront{set, "Dest"};
}

// 시험 Registry의 렌더러·포트 객체와 실행 객체다(객체는 끝에 지운다 — 실행 객체는 묶음보다 오래
// 산다).
struct InfoObjects {
    explicit InfoObjects(PortScriptEnv& environment) noexcept : env(environment) {
        Need(RegisterMeshTypes(env.modules).IsOk() && RegisterPlumeTypes(env.modules).IsOk(),
             "renderer info object types did not register");
        ObjectRegistry& registry = env.objects;
        const ObjectAccessContext access = registry.OwnerAccess();
        sprite = New<PlumeSpriteRendererProperties>();
        meshRenderer = New<PlumeMeshRendererProperties>();
        mesh = New<StaticMesh>();
        spritePort = New<SpriteRendererInfoPort>();
        meshPort = New<MeshRendererInfoPort>();
        Write<PlumeSpriteRendererProperties>(sprite, [&](PlumeSpriteRendererProperties& value) {
            value.sourceMode = PlumeRendererSourceMode::Emitter;
            value.alignment = PlumeSpriteAlignment::CustomAlignment;
            value.facing = PlumeSpriteFacing::FaceCameraPosition;
            value.subImageBlend = false;
            value.subImageSize = Vec2d(SpriteSubImageX, SpriteSubImageY);
            return true;
        });
        Write<PlumeMeshRendererProperties>(meshRenderer, [&](PlumeMeshRendererProperties& value) {
            value.subImageBlend = false;
            value.subImageSize = Vec2d(MeshSubImageX, MeshSubImageY);
            for (int32 entry = 0; entry < MeshCount; ++entry) {
                auto added = registry.AddElement(access, meshRenderer.Handle(), value.meshes);
                if (!added) {
                    return false;
                }

                if (entry == 0) {
                    PlumeMeshRendererMesh& element = value.meshes[added.Value()];
                    element.scale = Vec3d(FoundScale[0], FoundScale[1], FoundScale[2]);
                    if (!registry
                             .SetElementReference(access, meshRenderer.Handle(), value.meshes,
                                                  added.Value(), element.mesh, mesh.Handle())
                             .IsOk()) {
                        return false;
                    }
                }
            }

            return true;
        });
        Write<SpriteRendererInfoPort>(spritePort, [&](SpriteRendererInfoPort& value) {
            return registry
                .SetReference(access, spritePort.Handle(), value.spriteRenderer, sprite.Handle())
                .IsOk();
        });
        Write<MeshRendererInfoPort>(meshPort, [&](MeshRendererInfoPort& value) {
            return registry
                .SetReference(access, meshPort.Handle(), value.meshRenderer, meshRenderer.Handle())
                .IsOk();
        });
        const OneMeshLookup lookup(mesh.Handle());
        PlumePortRuntimeSource source;
        source.registry = &registry;
        source.access = &access;
        source.meshBounds = &lookup;
        source.label = "Host port";
        spriteRuntime = MakeRuntime<SpriteRendererInfoPort>(spritePort, source);
        meshRuntime = MakeRuntime<MeshRendererInfoPort>(meshPort, source);
    }

    ~InfoObjects() {
        ObjectRegistry& registry = env.objects;
        for (RootRef<Object>* root : {&spritePort, &meshPort, &sprite, &meshRenderer, &mesh}) {
            const ObjectHandle handle = root->Handle();
            root->Reset();
            CHECK(static_cast<bool>(registry.Discard(registry.OwnerAccess(), handle)));
        }
    }

    template <class T>
    RootRef<Object> New() noexcept {
        ObjectRegistry& registry = env.objects;
        auto made = registry.NewObject<Object>(registry.OwnerAccess(), TypeIdOf<T>());
        Need(static_cast<bool>(made), "renderer info object failed");
        return Move(made.Value());
    }

    template <class T, class Fn>
    void Write(const RootRef<Object>& root, Fn&& fn) noexcept {
        ObjectRegistry& registry = env.objects;
        // owner Borrow를 쥔 채 고친다(Registry 참조·원소 변경 규칙 — asset_test::WithBorrow와
        // 같음).
        auto borrowed = registry.Resolve<T>(registry.OwnerAccess(), root.Handle());
        Need(static_cast<bool>(borrowed), "renderer info object borrow failed");
        auto pointer = borrowed.Value().Get();
        Need(static_cast<bool>(pointer) && fn(*pointer.Value()),
             "renderer info object edit failed");
    }

    template <class T>
    UniquePtr<PlumePortRuntime> MakeRuntime(const RootRef<Object>& root,
                                            const PlumePortRuntimeSource& source) noexcept {
        ObjectRegistry& registry = env.objects;
        auto borrowed = registry.Resolve<T>(registry.OwnerAccess(), root.Handle());
        Need(static_cast<bool>(borrowed), "renderer info port borrow failed");
        auto pointer = borrowed.Value().Get();
        Need(static_cast<bool>(pointer), "renderer info port read failed");
        auto runtime = pointer.Value()->MakeRuntime(source);
        Need(static_cast<bool>(runtime), "renderer info port runtime failed");
        return Move(runtime.Value());
    }

    PortScriptEnv& env;
    RootRef<Object> sprite;
    RootRef<Object> meshRenderer;
    RootRef<Object> mesh;
    RootRef<Object> spritePort;
    RootRef<Object> meshPort;
    UniquePtr<PlumePortRuntime> spriteRuntime;
    UniquePtr<PlumePortRuntime> meshRuntime;
};

int32 SystemInt(const RuntimeRun& run, const PlumeSystemInstance& instance,
                StringView name) noexcept {
    auto found = run.data.instanceLayout.FindVariable(name);
    Need(static_cast<bool>(found), "renderer info system value is missing");
    const PlumeInstanceDataRow at = instance.InstanceDataRow();
    Need(at.buffer != nullptr, "renderer info instance has no data row");
    return at.buffer->Int32Component(
        run.data.instanceLayout.Variable(found.Value()).int32Start)[at.row];
}

float SystemFloat(const RuntimeRun& run, const PlumeSystemInstance& instance, StringView name,
                  uint32 component) noexcept {
    auto found = run.data.instanceLayout.FindVariable(name);
    Need(static_cast<bool>(found), "renderer info system value is missing");
    const PlumeInstanceDataRow at = instance.InstanceDataRow();
    Need(at.buffer != nullptr, "renderer info instance has no data row");
    return at.buffer->FloatComponent(run.data.instanceLayout.Variable(found.Value()).floatStart +
                                     component)[at.row];
}

// 입자 행 row의 name 변수(int 열 또는 float 성분 component)다.
PlumeDataSetVariable ParticleVariable(const RuntimeRun& run, StringView name) noexcept {
    const PlumeDataSetLayout& layout = run.data.emitters[0].particleLayout;
    auto found = layout.FindVariable(name);
    Need(static_cast<bool>(found), "renderer info particle value is missing");
    return layout.Variable(found.Value());
}

} // namespace

TEST(PlumeRendererInfoPort_HostReads) {
    PortScriptEnv env;
    InfoObjects objects(env);
    const PlumeTypeId spriteType = TypeOf(SpriteType);
    const PlumeTypeId meshType = TypeOf(MeshType);
    RuntimeScene scene(env);
    // 시스템 갱신: sprite 포트 Input 하나 → 다섯 함수.
    const Guid spritePort = PortInput(scene.doc, "SP", SpriteType);
    Read(scene.doc, scene.updateFront, spritePort, spriteType, SpriteMember, "IsValid",
         {{"System.Valid", "bool"}}, {"IsValid"});
    Read(scene.doc, scene.updateFront, spritePort, spriteType, SpriteMember, "GetSourceMode",
         {{"System.Source", PlumeRendererSourceModeTypeName}}, {"SourceMode"});
    Read(scene.doc, scene.updateFront, spritePort, spriteType, SpriteMember, "GetAlignment",
         {{"System.Alignment", PlumeSpriteAlignmentTypeName}}, {"Alignment"});
    Read(scene.doc, scene.updateFront, spritePort, spriteType, SpriteMember, "GetFacingMode",
         {{"System.Facing", PlumeSpriteFacingTypeName}}, {"FacingMode"});
    Read(scene.doc, scene.updateFront, spritePort, spriteType, SpriteMember, "GetSubUVDetails",
         {{"System.Blend", "bool"}, {"System.SubImage", "vec2"}}, {"BlendEnabled", "SubImageSize"});
    // 입자 갱신: mesh 포트 Input 하나 → 세 함수(MeshIndex는 핀 기본값 0 — 상수 레지스터).
    const Guid meshPort = PortInput(scene.emitter.doc, "MP", MeshType);
    Read(scene.emitter.doc, scene.particleUpdate, meshPort, meshType, MeshMember, "GetNumMeshes",
         {{"Particles.Count", "int"}}, {"OutNumMeshes"});
    Read(scene.emitter.doc, scene.particleUpdate, meshPort, meshType, MeshMember,
         "GetMeshLocalBounds",
         {{"Particles.Low", "vec3"}, {"Particles.High", "vec3"}, {"Particles.Size", "vec3"}},
         {"OutMinBounds", "OutMaxBounds", "OutSize"});
    Read(scene.emitter.doc, scene.particleUpdate, meshPort, meshType, MeshMember, "GetSubUVDetails",
         {{"Particles.Blend", "bool"}, {"Particles.SubImage", "vec2"}},
         {"BlendEnabled", "SubImageSize"});
    RuntimeRun run(env, scene);
    // 근원은 둘(Input 노드마다 — 시스템 갱신 sprite, 입자 갱신 mesh)이다.
    REQUIRE(run.data.portSources.Size() == 2);
    RuntimeTable table;
    table.count = run.data.portSources.Size();
    for (usize index = 0; index < table.count; ++index) {
        const PlumeCompiledPortSourceData& source = run.data.portSources[index];
        CHECK(source.kind == PlumePortSourceKind::Object);
        table.entries[index] =
            source.type == spriteType ? objects.spriteRuntime.Get() : objects.meshRuntime.Get();
    }

    auto batch = run.Add(table);
    REQUIRE(batch.IsOk());
    PlumeSystemInstance* instance = RuntimeRun::Instance(*batch.Value());
    for (int32 frame = 0; frame < HostFrames; ++frame) {
        run.Tick();
    }

    // 시스템 갱신 값은 렌더러 값이다(bool은 VM 표현).
    CHECK(SystemInt(run, *instance, "System.Valid") == VmTrue);
    CHECK(SystemInt(run, *instance, "System.Source") ==
          static_cast<int32>(PlumeRendererSourceMode::Emitter));
    CHECK(SystemInt(run, *instance, "System.Alignment") ==
          static_cast<int32>(PlumeSpriteAlignment::CustomAlignment));
    CHECK(SystemInt(run, *instance, "System.Facing") ==
          static_cast<int32>(PlumeSpriteFacing::FaceCameraPosition));
    CHECK(SystemInt(run, *instance, "System.Blend") == VmFalse);
    CHECK(SystemFloat(run, *instance, "System.SubImage", 0) == static_cast<float>(SpriteSubImageX));
    CHECK(SystemFloat(run, *instance, "System.SubImage", 1) == static_cast<float>(SpriteSubImageY));

    // 입자 갱신을 지난 입자(프레임 0 생성 — RuntimeSpawnCount개)는 mesh 값이다. 이번 프레임에 생긴
    // 입자는 갱신을 건너뛰어 0이다.
    const PlumeEmitterInstance& emitter = instance->Emitter(0);
    const ParticleBuffer* buffer = emitter.Particles().CurrentData();
    REQUIRE(buffer != nullptr);
    const PlumeDataSetVariable& count = ParticleVariable(run, "Particles.Count");
    const PlumeDataSetVariable& low = ParticleVariable(run, "Particles.Low");
    const PlumeDataSetVariable& high = ParticleVariable(run, "Particles.High");
    const PlumeDataSetVariable& size = ParticleVariable(run, "Particles.Size");
    const PlumeDataSetVariable& blend = ParticleVariable(run, "Particles.Blend");
    const PlumeDataSetVariable& subImage = ParticleVariable(run, "Particles.SubImage");
    int32 updated = 0;
    for (int32 row = 0; row < emitter.NumParticles(); ++row) {
        if (buffer->Int32Component(count.int32Start)[row] != MeshCount) {
            CHECK(buffer->Int32Component(count.int32Start)[row] == 0);
            continue;
        }

        ++updated;
        for (uint32 axis = 0; axis < Axes; ++axis) {
            CHECK(buffer->FloatComponent(low.floatStart + axis)[row] == ScaledLow[axis]);
            CHECK(buffer->FloatComponent(high.floatStart + axis)[row] == ScaledHigh[axis]);
            CHECK(buffer->FloatComponent(size.floatStart + axis)[row] ==
                  ScaledHigh[axis] - ScaledLow[axis]);
        }

        CHECK(buffer->Int32Component(blend.int32Start)[row] == VmFalse);
        CHECK(buffer->FloatComponent(subImage.floatStart)[row] ==
              static_cast<float>(MeshSubImageX));
        CHECK(buffer->FloatComponent(subImage.floatStart + 1)[row] ==
              static_cast<float>(MeshSubImageY));
    }

    CHECK(updated == RuntimeSpawnCount);
}

} // namespace plume_renderer_info_host_tests_file
