#include "PlumePortRuntimeRig.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Plume/CurlNoisePort.h>
#include <Plume/CurlNoisePort.generated.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

// PU8f1 curl noise 포트 호스트 실행
// 시험이다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.7절): 시스템 갱신이 같은
// 점을 Object 근원 포트(공유 결합 — 인스턴스 데이터 없음)와 User 근원 포트(인스턴스마다 override
// seed)로 표본한다.
namespace plume_curl_noise_host_tests_file {

using namespace rocks;
using namespace rocks::plume_compiler_test;
using namespace rocks::plume_compiler_test::port_runtime_test;

namespace {

constexpr StringView PortType = "CurlNoisePort";
constexpr StringView MemberPin = "NoiseField";
constexpr StringView Function = "SampleNoiseField";
constexpr StringView UserPoint = "User.P";
constexpr StringView UserPort = "User.CN";
constexpr uint32 Axes = 3;
constexpr uint32 SharedSeed = 7;
constexpr uint32 OtherSeed = 12345;
constexpr float PointValue = 1.25f;

PlumeTypeId PortTypeId() noexcept {
    auto found = PlumeTypeRegistry::Find(PortType);
    Need(static_cast<bool>(found), "CurlNoisePort is not registered");
    return found.Value();
}

// 시험 Registry의 포트 객체 하나와 그 실행 객체다(객체는 Registry가 가진다 — 끝에 지운다).
struct CurlObject {
    RootRef<CurlNoisePort> root;
    UniquePtr<PlumePortRuntime> runtime;
};

CurlObject MakeCurl(PortScriptEnv& env, uint32 seed) noexcept {
    ObjectRegistry& registry = env.objects;
    const ObjectAccessContext access = registry.OwnerAccess();
    auto made = registry.NewObject<CurlNoisePort>(access, TypeIdOf<CurlNoisePort>());
    Need(static_cast<bool>(made), "curl noise port object failed");
    CurlObject object;
    object.root = Move(made.Value());
    auto writable = registry.ResolveForWrite<CurlNoisePort>(access, object.root.Handle());
    Need(static_cast<bool>(writable), "curl noise port write failed");
    auto pointer = writable.Value().Get();
    Need(static_cast<bool>(pointer), "curl noise port pointer failed");
    pointer.Value()->seed = seed;
    auto runtime = pointer.Value()->MakeRuntime(PlumePortRuntimeSource{});
    Need(static_cast<bool>(runtime), "curl noise port runtime failed");
    object.runtime = Move(runtime.Value());
    return object;
}

void DiscardCurl(PortScriptEnv& env, CurlObject& object) noexcept {
    const ObjectHandle handle = object.root.Handle();
    object.root.Reset();
    ObjectRegistry& registry = env.objects;
    CHECK(static_cast<bool>(registry.Discard(registry.OwnerAccess(), handle)));
}

// 시스템 갱신: get{User.P, User.CN} → Object 포트 CN·User 포트의 SampleNoiseField(User.P) →
// set{System.Shared}·set{System.Own}.
void CurlScene(RuntimeScene& scene) noexcept {
    ScriptDoc& doc = scene.doc;
    const Guid get = doc.MapGet({{UserPoint, "vec3"}, {UserPort, PortType}});
    doc.Connect(scene.updateMap, "Output", get, "Source");
    const Guid port = PortInput(doc, "CN", PortType);
    const struct {
        Guid member;
        StringView memberPin;
        StringView target;
    } calls[] = {{port, "Output", "System.Shared"}, {get, UserPort, "System.Own"}};
    for (const auto& entry : calls) {
        const Guid call = PortCall(doc, PortTypeId(), Function);
        const Guid set = doc.MapSet({{entry.target, "vec3"}});
        doc.Connect(entry.member, entry.memberPin, call, MemberPin);
        doc.Connect(get, UserPoint, call, "XYZ");
        doc.Connect(call, "Value", set, entry.target);
        doc.Connect(scene.updateFront.node, scene.updateFront.pin, set, "Source");
        scene.updateFront = RuntimeFront{set, "Dest"};
    }
}

float SystemComponent(const RuntimeRun& run, const PlumeSystemInstance& instance, StringView name,
                      uint32 axis) noexcept {
    auto found = run.data.instanceLayout.FindVariable(name);
    Need(static_cast<bool>(found), "curl noise system value is missing");
    const PlumeInstanceDataRow at = instance.InstanceDataRow();
    Need(at.buffer != nullptr, "curl noise instance has no data row");
    return at.buffer->FloatComponent(run.data.instanceLayout.Variable(found.Value()).floatStart +
                                     axis)[at.row];
}

bool SameValue(const RuntimeRun& run, const PlumeSystemInstance& left, StringView leftName,
               const PlumeSystemInstance& right, StringView rightName) noexcept {
    for (uint32 axis = 0; axis < Axes; ++axis) {
        if (SystemComponent(run, left, leftName, axis) !=
            SystemComponent(run, right, rightName, axis)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(PlumeCurlNoisePort_HostSeeds) {
    PortScriptEnv env;
    REQUIRE(RegisterPlumeTypes(env.modules).IsOk());
    // 실행 객체는 호스트(RuntimeRun)보다 먼저 만든다 — 묶음보다 오래 산다.
    CurlObject shared = MakeCurl(env, SharedSeed);
    CurlObject sameSeed = MakeCurl(env, SharedSeed);
    CurlObject otherSeed = MakeCurl(env, OtherSeed);
    {
        RuntimeScene scene(env);
        CurlScene(scene);
        const PlumeUserParameterDecl decls[] = {{env.Intern(UserPoint), PlumeTypes::Vec3},
                                                {env.Intern(UserPort), PortTypeId()}};
        RuntimeRun run(env, scene, decls);
        RuntimeTable table;
        table.count = run.data.portSources.Size();
        for (usize index = 0; index < table.count; ++index) {
            if (run.data.portSources[index].kind != PlumePortSourceKind::User) {
                table.entries[index] = shared.runtime.Get();
            }
        }

        // User.P 값 자리를 묶음에 준다(없으면 인스턴스 Users()가 이름을 모른다).
        const float origin[Axes] = {};
        const PlumeSimUserParameter users[] = {
            {UserPoint,
             PlumeTypes::Vec3,
             Span<const uint8>(reinterpret_cast<const uint8*>(origin), sizeof(origin)),
             {}}};
        RuntimeBatchOptions options;
        options.userParameters = Span<const PlumeSimUserParameter>(users);
        auto batch = run.Add(table, options);
        REQUIRE(batch.IsOk());
        const PlumePortRuntime* firstPorts[] = {sameSeed.runtime.Get()};
        const PlumePortRuntime* secondPorts[] = {otherSeed.runtime.Get()};
        PlumeSystemInstance* first = RuntimeRun::Instance(*batch.Value(), firstPorts);
        PlumeSystemInstance* second = RuntimeRun::Instance(*batch.Value(), secondPorts);
        for (PlumeSystemInstance* instance : {first, second}) {
            REQUIRE(instance->Users().SetVec3(UserPoint, Vec3::Splat(PointValue)).IsOk());
        }

        run.Tick();
        // Object 근원은 공유 결합이라 두 인스턴스가 같은 값이다. User 근원은 인스턴스의 객체
        // seed다: 같은 seed면 Object 근원과 같고, 다른 seed면 다르다.
        CHECK(SameValue(run, *first, "System.Shared", *second, "System.Shared"));
        CHECK(SameValue(run, *first, "System.Own", *first, "System.Shared"));
        CHECK(!SameValue(run, *second, "System.Own", *second, "System.Shared"));
        bool nonZero = false;
        for (uint32 axis = 0; axis < Axes; ++axis) {
            nonZero = nonZero || SystemComponent(run, *first, "System.Shared", axis) != 0.0f;
        }

        CHECK(nonZero);
    }

    for (CurlObject* object : {&shared, &sameSeed, &otherSeed}) {
        DiscardCurl(env, *object);
    }
}

} // namespace plume_curl_noise_host_tests_file
