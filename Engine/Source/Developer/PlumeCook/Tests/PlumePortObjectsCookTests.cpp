#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/RandomStream.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <EnginePlume/PlumeSystemRuntimeInput.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeGraphPortDefault.generated.h>
#include <Plume/PlumeGraphPortDefault.h>
#include <Plume/PlumeInstanceDataRow.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumePortDefaultObjects.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSimulationHostSettings.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeCook/PlumeMakePortObjects.h>
#include <PlumeCook/PlumePortObjects.h>
#include <PlumeCook/PlumePortOwnerLookup.h>
#include <PlumeSchema/PlumePortDefaultIssueKind.h>
#include <PlumeSchema/PlumePortDefaults.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixtureOtherPort.generated.h>
#include <PlumeTestFixtures/PlumeFixtureOtherPort.h>
#include <PlumeTestFixtures/PlumeFixturePort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePort.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>

#include "PlumeSystemCookTestScene.h"

// PU8c2 포트 객체 사본 시험이다(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.6·
// 9.9.9절): 공용 사본 함수(주인 셋의 기본값 복사·원소 없는 노드·User 자리·실패 되돌리기·범위 밖
// 근원), 쿠킹 사본(시스템·이미터·스크립트 주인 값, holder 제외, 에디터 되돌리기, 같은 byte, 같은
// Registry 두 번), 진단 분류 표의 칸, User 포트 매개변수 검사, 예약 이름 겹침, 쓰기 실패 뒤 사본
// Discard. PU8d2 실행 설정 포트 테이블(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
// 9.10.7절 — 쿠킹 패키지의 portObjects·기본 User 객체로 만든 실행 객체, 손상 CorruptData)와 그
// 설정으로 호스트에서 도는 쿠킹 값(PU8d2b — 9.10.9절)도 본다.
namespace rocks::plume_port_objects_cook_test {

using namespace plume_compiler_test;
using namespace plume_system_cook_test;

namespace {

// 기본값 객체의 scale이다(사본 값 비교 — 주인마다 다른 값).
constexpr float PortCookSystemScale = 2.5f;
constexpr float PortCookEmitterScale = 4.0f;
constexpr float PortCookModuleScale = 6.0f;
constexpr float PortCookUserScale = 8.0f;
constexpr float PortCookUnusedScale = 9.0f;
// 원소 없는 노드의 새 객체 값(PlumeFixturePort::scale 기본값)이다.
constexpr float PortCookFreshScale = 1.0f;
// 읽지 못한 사본의 표시 값이다(어떤 기대 값과도 다르다).
constexpr float PortCookUnreadScale = -1.0f;
// 그래프에 없는 노드 id다(NodeMissing).
constexpr Guid PortCookMissingNode{0x504c504f52544d53ull, 0x77};
// 모든 포트 모양의 근원 수다(시스템 하나, 이미터 둘, 모듈 하나 — Object 넷과 User 하나).
constexpr usize PortCookObjectSources = 4;
constexpr usize PortCookUserSources = 1;
// 쓰지 않는 원소 경고 시험의 경고 수다(시스템 NodeMissing, 이미터 NotInput·NotPortType·Null).
constexpr usize PortCookUnusedWarnings = 4;
// 사본 이름이다(근원 번호 0·1).
constexpr StringView PortCookFirstCopy = "PlumePort_0";
constexpr StringView PortCookSecondCopy = "PlumePort_1";
constexpr StringView PortCookObjectsFailed = "Plume port objects failed: {Cause} ({Error})";
// 실패 시험의 로그 줄 수다(주인 찾기·이름 겹침·범위 밖·주인 없음·포트 아닌 타입).
constexpr uint32 PortCookFailureLogs = 5;
// 실행 설정 시험(9.10.7절)의 시스템 이름·시드와 쿠킹 패키지 안 slot 0 이미터 판 경로다.
constexpr StringView PortRuntimeSystemName = "PortSystem";
constexpr int32 PortRuntimeSeed = 9;
constexpr StringView PortRuntimeEmitterName = "A";
constexpr StringView PortRuntimeVersionName = "V1";
// 쿠킹 실행 시험(PU8d2b)의 프레임 수·dt·프레임마다 생성 수와 시험 포트 Scale 입력 기본값
// (PlumeFixturePorts.cpp ScaleDefault)이다.
constexpr int32 PortRunFrames = 3;
constexpr float PortRunDelta = 0.25f;
constexpr int32 PortRunSpawnCount = 2;
constexpr float PortRunScaleInput = 2.0f;
// User 근원 이름을 바꿔 매개변수를 찾지 못하게 하는 이름이다.
constexpr StringView PortRuntimeMissingUser = "User.Missing";
constexpr StringView PortRuntimeCountError =
    "Plume system {System} has {Objects} port objects for {Sources} port sources";
// 시스템과 컬렉션 값이 함께 쓰는 꼴이다(Kind system — PlumeMakeRuntimePort, 12.12.4절).
constexpr StringView PortRuntimeObjectError =
    "Plume {Kind} {Owner} port {Index} ({Name}) has no usable runtime object ({Error})";
constexpr StringView PortRuntimeRegistryError =
    "Plume system {System} has data ports but no object registry to read them";
constexpr StringView PortCookDefaultInvalid =
    "Plume system cook of {Asset}: port default {Index} of node {Node} is invalid ({Kind})";
constexpr StringView PortCookUserInvalid =
    "Plume system cook of {Asset}: user port parameter {Name} has no object of its port class "
    "({Problem})";
// User 포트 매개변수 검사 detail이다(9.9.6절).
constexpr uint64 PortCookUserNull = 1;
constexpr uint64 PortCookUserClassMismatch = 2;

// 쓰기를 늘 거절하는 출력이다(쓰기 실패 뒤 사본 Discard).
class PortCookFailingSink final : public PackageSink {
public:
    Result<void> Append(Span<const uint8> bytes) noexcept override {
        (void)bytes;
        return Result<void>::Failure(ErrorCode::IoError);
    }

    Result<void> WriteAt(uint64 offset, Span<const uint8> bytes) noexcept override {
        (void)offset;
        (void)bytes;
        return Result<void>::Failure(ErrorCode::IoError);
    }
};

// 모든 포트 모양이다.
SystemCookShape PortCookAllShape() noexcept {
    SystemCookShape shape;
    shape.systemPort = true;
    shape.emitterPort = true;
    shape.modulePort = true;
    shape.userPort = true;
    return shape;
}

// owner의 portDefaults에 원소 {node, port}를 더한다(port가 null이면 빈 원소).
template <class Owner>
void PortCookAddEntry(PortCookScene& scene, ObjectHandle owner, Guid node,
                      ObjectHandle port) noexcept {
    scene.WithOwner<Owner>(owner, [&](Owner& value) noexcept {
        auto added = scene.Objects().AddElement(scene.Access(), owner, value.portDefaults);
        if (!added) {
            return false;
        }

        PlumeGraphPortDefault& entry = value.portDefaults[added.Value()];
        entry.node = node;
        return port.IsNull() || scene.Objects()
                                    .SetElementReference(scene.Access(), owner, value.portDefaults,
                                                         added.Value(), entry.port, port)
                                    .IsOk();
    });
}

// owner의 holder 아래 node 기본값 객체(T)를 만들어 표에 더한다.
template <class Owner, class T>
ObjectHandle PortCookNewDefault(PortCookScene& scene, ObjectHandle owner, Guid node) noexcept {
    auto made = PlumeNewPortDefault(scene.Objects(), scene.Access(), owner, node, TypeIdOf<T>());
    Need(static_cast<bool>(made), "port default was not made");
    const ObjectHandle port = made.Value().Handle();
    PortCookAddEntry<Owner>(scene, owner, node, port);
    return port;
}

// owner의 node 기본값(PlumeFixturePort, scale)을 만든다.
template <class Owner>
ObjectHandle PortCookDefault(PortCookScene& scene, ObjectHandle owner, Guid node,
                             float scale) noexcept {
    const ObjectHandle port = PortCookNewDefault<Owner, PlumeFixturePort>(scene, owner, node);
    scene.At<PlumeFixturePort>(port).scale = scale;
    return port;
}

// 시스템의 첫 User 객체 원소를 object로 둔다(User 선언 하나 — userPort 모양).
void PortCookSetUserObject(PortCookScene& scene, ObjectHandle object) noexcept {
    scene.WithOwner<PlumeSystem>(scene.system, [&](PlumeSystem& value) noexcept {
        const ObjectHandle targets[1] = {object};
        return scene.Objects()
            .AssignReferences(scene.Access(), scene.system, value.userParameterObjects,
                              Span<const ObjectHandle>(targets))
            .IsOk();
    });
}

// 모든 포트 모양에 정상 기본값(시스템·이미터 EmitterFx·모듈 — EmitterGx는 원소 없음, 쓰지 않는
// EmitterUnused의 정상 원소)과 User 객체를 둔다.
void PortCookFillDefaults(PortCookScene& scene) noexcept {
    (void)PortCookDefault<PlumeSystem>(scene, scene.system, scene.systemPortNode,
                                       PortCookSystemScale);
    (void)PortCookDefault<PlumeEmitterVersion>(scene, scene.emitterVersion, scene.emitterPortNode,
                                               PortCookEmitterScale);
    (void)PortCookDefault<PlumeEmitterVersion>(scene, scene.emitterVersion, scene.emitterUnusedNode,
                                               PortCookUnusedScale);
    (void)PortCookDefault<PlumeScriptVersion>(scene, scene.scriptVersion, scene.modulePortNode,
                                              PortCookModuleScale);
    const ObjectHandle user = scene.NewInner<PlumeFixturePort>(scene.system, "UserPort");
    scene.At<PlumeFixturePort>(user).scale = PortCookUserScale;
    PortCookSetUserObject(scene, user);
}

// 근원의 origin 원소다(범위 밖이면 null).
const PlumeCompiledPortData* PortCookOrigin(const PlumeCompiledSystemData& data,
                                            const PlumeCompiledPortSourceData& source) noexcept {
    const PlumeCompiledScriptData* script = PlumeCompiledScriptAt(data, source.script);
    if (script == nullptr || source.element < 0 ||
        static_cast<usize>(source.element) >= script->ports.Size()) {
        return nullptr;
    }

    return &script->ports[static_cast<usize>(source.element)];
}

// 원소의 기대 사본 값이다(주인 종류와 노드로 찾는다 — 그래프마다 노드 id를 따로 매기므로 시스템과
// 이미터 그래프의 노드 id가 같을 수 있다). 모르는 원소면 Unread다.
float PortCookExpected(const PortCookScene& scene, const PlumeCompiledPortData& origin) noexcept {
    switch (origin.owner) {
    case PlumePortOwnerKind::System:
        return origin.node == scene.systemPortNode ? PortCookSystemScale : PortCookUnreadScale;
    case PlumePortOwnerKind::Emitter:
        if (origin.node == scene.emitterPortNode) {
            return PortCookEmitterScale;
        }

        return origin.node == scene.emitterBareNode ? PortCookFreshScale : PortCookUnreadScale;
    case PlumePortOwnerKind::Script:
        return origin.node == scene.modulePortNode ? PortCookModuleScale : PortCookUnreadScale;
    case PlumePortOwnerKind::None:
    case PlumePortOwnerKind::Request:
    case PlumePortOwnerKind::StageEmitter:
        break;
    }

    return PortCookUnreadScale;
}

// registry의 포트 객체 scale이다(읽지 못하면 Unread).
float PortCookScale(ObjectRegistry& registry, ObjectHandle port) noexcept {
    auto borrowed = registry.Resolve<PlumeFixturePort>(registry.OwnerAccess(), port);
    if (!borrowed) {
        return PortCookUnreadScale;
    }

    auto value = borrowed.Value().Get();
    return value ? value.Value()->scale : PortCookUnreadScale;
}

// 쿠킹 시스템의 portObjects handle이다.
Array<ObjectHandle> PortCookLoadedObjects(PortCookScene& scene, ObjectHandle loaded) noexcept {
    Array<ObjectHandle> out(scene.env.allocator);
    auto borrowed = scene.cooked->Resolve<PlumeSystem>(scene.cooked->OwnerAccess(), loaded);
    Need(borrowed && borrowed.Value().Get(), "cooked system was not read");
    const PlumeSystem& value = *borrowed.Value().Get().Value();
    for (usize index = 0; index < value.portObjects.Size(); ++index) {
        Need(out.TryPushBack(value.portObjects[index]).IsOk(), "copy failed");
    }

    return out;
}

// 근원마다 objects 자리를 본다: User는 null, Object는 outer의 자식이고 값이 기대 값이다. 근원 수를
// 센다.
void PortCookCheckObjects(const PortCookScene& scene, ObjectRegistry& registry, ObjectHandle outer,
                          const PlumeCompiledSystemData& data, Span<const ObjectHandle> objects,
                          usize& objectSources, usize& userSources) noexcept {
    objectSources = 0;
    userSources = 0;
    REQUIRE(objects.Size() == data.portSources.Size());
    for (usize index = 0; index < data.portSources.Size(); ++index) {
        const PlumeCompiledPortSourceData& source = data.portSources[index];
        if (source.kind == PlumePortSourceKind::User) {
            ++userSources;
            CHECK(objects[index].IsNull());
            CHECK(source.name.View() == SystemCookUserPortName);
            continue;
        }

        ++objectSources;
        const PlumeCompiledPortData* origin = PortCookOrigin(data, source);
        REQUIRE(origin != nullptr);
        const float expected = PortCookExpected(scene, *origin);
        CHECK(expected != PortCookUnreadScale);
        CHECK(PortCookScale(registry, objects[index]) == expected);
        auto parent = registry.GetOuter(registry.OwnerAccess(), objects[index]);
        CHECK(parent && parent.Value() == outer);
    }
}

// 에디터 시스템이 되돌아왔다: portObjects가 비고 사본 이름이 비었다.
bool PortCookRestored(PortCookScene& scene) noexcept {
    return scene.At<PlumeSystem>(scene.system).portObjects.Size() == 0 &&
           !scene.Objects().FindChild(scene.Access(), scene.system, PortCookFirstCopy);
}

// path 차례로 자식을 따라가 모두 찾으면 참이다(쿠킹 Registry).
bool PortCookCookedHas(PortCookScene& scene, ObjectHandle start,
                       std::initializer_list<StringView> path) noexcept {
    ObjectHandle at = start;
    for (const StringView name : path) {
        auto child = scene.cooked->FindChild(scene.cooked->OwnerAccess(), at, name);
        if (!child) {
            return false;
        }

        at = child.Value();
    }

    return true;
}

bool PortCookSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

bool PortCookHasWarning(const SystemCookOut& out, PlumePortDefaultIssueKind kind) noexcept {
    for (const CookDiagnostic& warning : out.warnings) {
        if (warning.warning && warning.code == AssetDiagnosticCode::PlumePortDefaultUnused &&
            warning.setting == static_cast<uint32>(kind)) {
            return true;
        }
    }

    return false;
}

// 스크립트 패키지를 연 의존 열기로 쿠킹한다.
Result<void> PortCookCook(PortCookScene& scene, SystemCookOut& out) noexcept {
    SystemCookOpener opener;
    opener.Add(SystemCookId(SystemCookScriptLow), scene.scriptPackage.Handle());
    return scene.Cook(out, &opener);
}

// 쿠킹 패키지의 compiled 읽기 결과다.
void PortCookLoadedData(PortCookScene& scene, ObjectHandle loaded,
                        PlumeCompiledSystemData& data) noexcept {
    const Array<uint8> compiled = scene.LoadedCompiled(loaded);
    REQUIRE(ReadPlumeCompiledSystemData(compiled.View(), data));
}

// 에디터 장면의 주인 찾기다(시스템, slot 0 이미터 판, 모듈 스크립트 판 — 고르면 하나를 없앰).
class PortCookLookup final : public PlumePortOwnerLookup {
public:
    explicit PortCookLookup(const PortCookScene& scene) noexcept : scene_(&scene) {
    }

    Result<ObjectHandle> FindSystem() const noexcept override {
        return Result<ObjectHandle>::Success(scene_->system);
    }

    Result<ObjectHandle> FindEmitter(int32 slot) const noexcept override {
        if (slot != 0) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        return Result<ObjectHandle>::Success(scene_->emitterVersion);
    }

    Result<ObjectHandle> FindScript(AssetId script, Guid version) const noexcept override {
        ++scriptQueries;
        if (missingScript || !(script == SystemCookId(SystemCookScriptLow)) ||
            !(version == SystemCookVersion(SystemCookScriptVersionLow))) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        return Result<ObjectHandle>::Success(scene_->scriptVersion);
    }

    bool missingScript = false;
    mutable int32 scriptQueries = 0;

private:
    const PortCookScene* scene_;
};

// 모든 포트 모양을 쿠킹해 compiled 읽기 결과를 얻는다(공용 함수 시험의 입력).
void PortCookCompiledFor(PortCookScene& scene, PlumeCompiledSystemData& data) noexcept {
    SystemCookOut out(scene.env.allocator);
    REQUIRE(PortCookCook(scene, out));
    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    PortCookLoadedData(scene, loaded, data);
}

// out의 사본을 모두 Discard한다(공용 함수 시험의 뒷정리).
void PortCookDiscard(PortCookScene& scene, PlumePortObjects& out) noexcept {
    for (RootRef<PlumeDataPort>& object : out.objects) {
        const ObjectHandle handle = object.Handle();
        object.Reset();
        if (!handle.IsNull()) {
            CHECK(scene.Objects().Discard(scene.Access(), handle));
        }
    }

    out.objects.Clear();
}

// 모든 포트 모양을 쿠킹해 로드한 시스템 handle이다.
ObjectHandle PortRuntimeLoaded(PortCookScene& scene) noexcept {
    scene.Build(PortCookAllShape());
    PortCookFillDefaults(scene);
    SystemCookOut out(scene.env.allocator);
    Need(PortCookCook(scene, out).IsOk(), "port system was not cooked");
    return scene.Load(out.sink.Bytes());
}

// 쿠킹 Registry의 시스템 loaded와 그 compiled data로 실행 설정을 만든다(slot 0 이미터 판은 쿠킹
// 패키지 안 A/V1). withRegistry가 거짓이면 registry 없이 부른다.
Result<SharedPtr<PlumeSystemRuntimeData>> PortRuntimeMake(PortCookScene& scene, ObjectHandle loaded,
                                                          PlumeCompiledSystemData&& data,
                                                          bool withRegistry) noexcept {
    ObjectRegistry& registry = *scene.cooked;
    const ObjectAccessContext access = registry.OwnerAccess();
    auto system = registry.Resolve<PlumeSystem>(access, loaded);
    auto emitter = registry.FindChild(access, loaded, PortRuntimeEmitterName);
    Need(system && system.Value().Get() && emitter, "cooked port system was not read");
    auto versionHandle = registry.FindChild(access, emitter.Value(), PortRuntimeVersionName);
    Need(static_cast<bool>(versionHandle), "cooked emitter version is missing");
    auto version = registry.Resolve<PlumeEmitterVersion>(access, versionHandle.Value());
    Need(version && version.Value().Get(), "cooked emitter version was not read");
    const PlumeEmitterVersion* versions[1] = {version.Value().Get().Value()};
    PlumeSystemRuntimeInput input;
    input.name = PortRuntimeSystemName;
    input.system = system.Value().Get().Value();
    input.emitterVersions = Span<const PlumeEmitterVersion* const>(versions);
    input.names = registry.Names();
    input.registry = withRegistry ? &registry : nullptr;
    input.access = &access;
    return MakePlumeSystemRuntimeData(Move(data), input, scene.env.allocator);
}

// 인스턴스 System 값(float)이다.
float PortRunSystemFloat(const PlumeCompiledSystemData& data, const PlumeSystemInstance& instance,
                         StringView name) noexcept {
    auto found = data.instanceLayout.FindVariable(name);
    Need(static_cast<bool>(found), "port run system float is missing");
    const PlumeInstanceDataRow at = instance.InstanceDataRow();
    Need(at.buffer != nullptr, "port run instance has no data row");
    return at.buffer->FloatComponent(
        data.instanceLayout.Variable(found.Value()).floatStart)[at.row];
}

// slot 0 이미터 입자 중 name(float) 값이 value인 수다(속성이 없으면 0).
int32 PortRunCount(const PlumeCompiledSystemData& data, const PlumeSystemInstance& instance,
                   StringView name, float value) noexcept {
    const PlumeEmitterInstance& emitter = instance.Emitter(0);
    const PlumeDataSetLayout& layout = data.emitters[0].particleLayout;
    auto found = layout.FindVariable(name);
    const ParticleBuffer* buffer = emitter.Particles().CurrentData();
    if (!found || buffer == nullptr) {
        return 0;
    }

    const float* column = buffer->FloatComponent(layout.Variable(found.Value()).floatStart);
    int32 count = 0;
    for (int32 row = 0; row < emitter.NumParticles(); ++row) {
        count += column[row] == value ? 1 : 0;
    }

    return count;
}

} // namespace

// 공용 사본 함수: 시스템·이미터·스크립트 주인의 기본값 복사, 원소 없는 노드는 새 객체, User 자리
// null, 사본은 outer 아래. 스크립트 주인은 한 번만 찾는다. 같은 이름으로 다시 만들려면 Discard가
// 필요하다(두 번째 부름은 이름 겹침 AlreadyExists, 만든 사본 Discard·out 비움).
TEST(PlumeCook_MakePortObjects) {
    PortCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(PortCookAllShape());
    PortCookFillDefaults(scene);
    PlumeCompiledSystemData data;
    PortCookCompiledFor(scene, data);

    PortCookLookup lookup(scene);
    PlumePortObjects out(scene.env.allocator);
    REQUIRE(PlumeMakePortObjects(scene.Objects(), scene.Access(), data, lookup, scene.system, out));
    CHECK(lookup.scriptQueries == 1);
    CHECK(out.issues.IsEmpty());
    Array<ObjectHandle> handles(scene.env.allocator);
    for (const RootRef<PlumeDataPort>& object : out.objects) {
        REQUIRE(handles.TryPushBack(object.Handle()));
    }

    usize objectSources = 0;
    usize userSources = 0;
    PortCookCheckObjects(scene, scene.Objects(), scene.system, data, handles.View(), objectSources,
                         userSources);
    CHECK(objectSources == PortCookObjectSources);
    CHECK(userSources == PortCookUserSources);

    // 사본을 쥔 채 다시 부르면 첫 Object 근원 이름이 겹친다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PlumePortObjects again(scene.env.allocator);
    auto clashed =
        PlumeMakePortObjects(scene.Objects(), scene.Access(), data, lookup, scene.system, again);
    REQUIRE(!clashed);
    CHECK(clashed.Error() == ErrorCode::AlreadyExists);
    CHECK(again.objects.IsEmpty());
    CHECK(again.issues.IsEmpty());
    CHECK(logs.Count(LogLevel::Error, PortCookObjectsFailed) == 1);

    // Discard하면 같은 이름을 다시 쓴다.
    PortCookDiscard(scene, out);
    PlumePortObjects third(scene.env.allocator);
    REQUIRE(
        PlumeMakePortObjects(scene.Objects(), scene.Access(), data, lookup, scene.system, third));
    CHECK(third.objects.Size() == data.portSources.Size());
    PortCookDiscard(scene, third);
}

// 공용 사본 함수의 실패: 주인 찾기 실패는 그 오류(사본 전), 둘째 사본 이름 겹침은 첫 사본을
// Discard하고 out을 비움, 범위 밖 origin·주인 없는 origin·포트 아닌 근원 타입은 InvalidArgument.
// 실패마다 로그 한 줄.
TEST(PlumeCook_MakePortObjectsFailures) {
    PortCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(PortCookAllShape());
    PortCookFillDefaults(scene);
    PlumeCompiledSystemData data;
    PortCookCompiledFor(scene, data);
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);

    PortCookLookup missing(scene);
    missing.missingScript = true;
    PlumePortObjects out(scene.env.allocator);
    auto notFound =
        PlumeMakePortObjects(scene.Objects(), scene.Access(), data, missing, scene.system, out);
    REQUIRE(!notFound);
    CHECK(notFound.Error() == ErrorCode::NotFound);
    CHECK(out.objects.IsEmpty());
    CHECK(!scene.Objects().FindChild(scene.Access(), scene.system, PortCookFirstCopy));

    // 근원 0과 1이 Object 근원이면 둘째 이름을 막는다(첫 사본은 만든 뒤 Discard된다).
    REQUIRE(data.portSources.Size() >= 2);
    REQUIRE(data.portSources[0].kind == PlumePortSourceKind::Object);
    REQUIRE(data.portSources[1].kind == PlumePortSourceKind::Object);
    const ObjectHandle blocker = scene.NewInner<PlumeFixturePort>(scene.system, PortCookSecondCopy);
    PortCookLookup lookup(scene);
    auto clashed =
        PlumeMakePortObjects(scene.Objects(), scene.Access(), data, lookup, scene.system, out);
    REQUIRE(!clashed);
    CHECK(clashed.Error() == ErrorCode::AlreadyExists);
    CHECK(out.objects.IsEmpty());
    CHECK(out.issues.IsEmpty());
    CHECK(!scene.Objects().FindChild(scene.Access(), scene.system, PortCookFirstCopy));
    CHECK(scene.Objects().Discard(scene.Access(), blocker));

    const int32 element = data.portSources[0].element;
    data.portSources[0].element = NumericLimits<int32>::Max();
    auto outside =
        PlumeMakePortObjects(scene.Objects(), scene.Access(), data, lookup, scene.system, out);
    REQUIRE(!outside);
    CHECK(outside.Error() == ErrorCode::InvalidArgument);
    data.portSources[0].element = element;

    // origin 주인 종류가 None이면 주인을 모으지 못한다(조용히 새 객체로 대신하지 않음).
    const PlumeCompiledScriptData* originScript =
        PlumeCompiledScriptAt(data, data.portSources[0].script);
    REQUIRE(originScript != nullptr);
    // 시험이 손상 compiled를 만들려고 읽기 결과를 고친다(공개 접근은 const뿐).
    PlumeCompiledPortData& origin =
        const_cast<PlumeCompiledPortData&>(originScript->ports[static_cast<usize>(element)]);
    const PlumePortOwnerKind originOwner = origin.owner;
    origin.owner = PlumePortOwnerKind::None;
    auto ownerless =
        PlumeMakePortObjects(scene.Objects(), scene.Access(), data, lookup, scene.system, out);
    REQUIRE(!ownerless);
    CHECK(ownerless.Error() == ErrorCode::InvalidArgument);
    origin.owner = originOwner;

    data.portSources[0].type = PlumeTypes::Float;
    auto numeric =
        PlumeMakePortObjects(scene.Objects(), scene.Access(), data, lookup, scene.system, out);
    REQUIRE(!numeric);
    CHECK(numeric.Error() == ErrorCode::InvalidArgument);
    CHECK(out.objects.IsEmpty());
    CHECK(logs.Count(LogLevel::Error, PortCookObjectsFailed) == PortCookFailureLogs);
}

// 쿠킹 사본: 쿠킹 시스템의 portObjects는 근원 차례이고(시스템·이미터·스크립트 주인 값, 원소 없는
// 노드는 새 객체, User 자리 null) 원소는 시스템 하위 객체다. 쿠킹 패키지에 holder가 없고, 에디터
// 시스템은 되돌아오며(portObjects 빔·사본 Discard, 기본값 객체 그대로), 같은 Registry에서 다시
// 쿠킹하면 같은 byte다.
TEST(PlumeSystemCook_PortObjects) {
    PortCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(PortCookAllShape());
    PortCookFillDefaults(scene);
    SystemCookOut out(scene.env.allocator);
    REQUIRE(PortCookCook(scene, out));
    CHECK(out.warnings.IsEmpty());
    CHECK(PortCookRestored(scene));
    // 에디터 holder와 기본값 객체는 그대로다.
    CHECK(scene.Objects().FindChild(scene.Access(), scene.system, PlumePortDefaultHolderName));
    const ObjectHandle systemDefault =
        scene.At<PlumeSystem>(scene.system).portDefaults[0].port.Handle();
    CHECK(PortCookScale(scene.Objects(), systemDefault) == PortCookSystemScale);

    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    PlumeCompiledSystemData data;
    PortCookLoadedData(scene, loaded, data);
    const Array<ObjectHandle> objects = PortCookLoadedObjects(scene, loaded);
    usize objectSources = 0;
    usize userSources = 0;
    PortCookCheckObjects(scene, *scene.cooked, loaded, data, objects.View(), objectSources,
                         userSources);
    CHECK(objectSources == PortCookObjectSources);
    CHECK(userSources == PortCookUserSources);
    CHECK(!PortCookCookedHas(scene, loaded, {PlumePortDefaultHolderName}));
    // 이미터 판은 쿠킹 패키지에 있고 그 아래 holder만 빠진다.
    CHECK(PortCookCookedHas(scene, loaded, {"A", "V1"}));
    CHECK(!PortCookCookedHas(scene, loaded, {"A", "V1", PlumePortDefaultHolderName}));

    SystemCookOut again(scene.env.allocator);
    REQUIRE(PortCookCook(scene, again));
    CHECK(PortCookSameBytes(again.sink.Bytes(), out.sink.Bytes()));
    CHECK(PortCookRestored(scene));
}

namespace {

// 로드 의존 시험의 없는 에셋 id다(의존 열기가 NotFound).
constexpr uint64 PortLoadMissingLow = 0x5050;
constexpr StringView PortLoadMissingPath = "Missing";

// port의 loadAsset을 (asset, path)로 둔다.
void PortLoadSet(PortCookScene& scene, ObjectHandle port, AssetId asset, StringView path) noexcept {
    Need(scene.At<PlumeFixturePort>(port).loadAsset.TryAssign(asset, path).IsOk(),
         "load asset was not set");
}

// 쿠킹 패키지 bytes의 asset Hard 의존 수다.
usize PortLoadHardCount(PortCookScene& scene, Span<const uint8> bytes, AssetId asset) noexcept {
    PackageReadOptions read;
    read.expectedKind = PackageKind::Cooked;
    auto contents = ReadPackage(scene.env.allocator, bytes, read);
    Need(static_cast<bool>(contents), "cooked package was not read");
    usize count = 0;
    for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
        count += entry.asset == asset && entry.kind == PackageDependencyKind::Hard ? 1 : 0;
    }

    return count;
}

// 이미터 판의 쓰지 않는 노드(EmitterUnused) 기본값 객체다.
ObjectHandle PortLoadUnusedDefault(PortCookScene& scene) noexcept {
    const PlumeEmitterVersion& version = scene.At<PlumeEmitterVersion>(scene.emitterVersion);
    for (usize index = 0; index < version.portDefaults.Size(); ++index) {
        if (version.portDefaults[index].node == scene.emitterUnusedNode) {
            return version.portDefaults[index].port.Handle();
        }
    }

    Need(false, "unused emitter default is missing");
    return ObjectHandle{};
}

} // namespace

// 포트 로드 의존(09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.4절): 근원 포트 사본과 User
// 포트의 CollectLoadDependencies가 쿠킹 시스템의 Hard 의존 portLoadDependencies가 된다(같은 객체는
// 한 번). 근원이 아닌 원소(쓰지 않는 이미터 원소)는 모으지 않는다. 에디터 시스템은 되돌아온다.
TEST(PlumeSystemCook_PortLoadDependencies) {
    PortCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(PortCookAllShape());
    PortCookFillDefaults(scene);
    const AssetId script = SystemCookId(SystemCookScriptLow);
    {
        // 로드 의존이 없으면 스크립트는 쿠킹 시스템의 Hard 의존이 아니다.
        SystemCookOut out(scene.env.allocator);
        REQUIRE(PortCookCook(scene, out));
        CHECK(PortLoadHardCount(scene, out.sink.Bytes(), script) == 0);
    }

    const ObjectHandle systemDefault =
        scene.At<PlumeSystem>(scene.system).portDefaults[0].port.Handle();
    auto user = scene.Objects().FindChild(scene.Access(), scene.system, "UserPort");
    REQUIRE(user);
    PortLoadSet(scene, systemDefault, script, StringView());
    PortLoadSet(scene, user.Value(), script, StringView());
    PortLoadSet(scene, PortLoadUnusedDefault(scene), SystemCookId(PortLoadMissingLow),
                StringView());
    SystemCookOut out(scene.env.allocator);
    REQUIRE(PortCookCook(scene, out));
    CHECK(out.warnings.IsEmpty());
    CHECK(PortCookRestored(scene));
    CHECK(scene.At<PlumeSystem>(scene.system).portLoadDependencies.Size() == 0);
    CHECK(PortLoadHardCount(scene, out.sink.Bytes(), script) == 1);

    SystemCookOut again(scene.env.allocator);
    REQUIRE(PortCookCook(scene, again));
    CHECK(PortCookSameBytes(again.sink.Bytes(), out.sink.Bytes()));
}

// 로드 의존을 찾지 못하면 쿠킹 실패다: 열 수 없는 에셋은 그 열기 오류와 opener 진단 code(시험
// opener는 MissingFile — related = 그 에셋), 에셋 안 경로가 없으면 MissingDependency(related = 그
// 에셋). 사본은 Discard되고 시스템은 되돌아온다.
TEST(PlumeSystemCook_PortLoadDependencyFailures) {
    const AssetId script = SystemCookId(SystemCookScriptLow);
    const AssetId missing = SystemCookId(PortLoadMissingLow);
    for (const bool missingAsset : {true, false}) {
        PortCookScene scene;
        REQUIRE(scene.ready);
        scene.Build(PortCookAllShape());
        PortCookFillDefaults(scene);
        const ObjectHandle systemDefault =
            scene.At<PlumeSystem>(scene.system).portDefaults[0].port.Handle();
        PortLoadSet(scene, systemDefault, missingAsset ? missing : script,
                    missingAsset ? StringView() : PortLoadMissingPath);
        SystemCookOut out(scene.env.allocator);
        const Result<void> cooked = PortCookCook(scene, out);
        REQUIRE(!cooked);
        CHECK(cooked.Error() == ErrorCode::NotFound);
        CHECK(out.failure.related == (missingAsset ? missing : script));
        CHECK(out.failure.code == (missingAsset ? AssetDiagnosticCode::MissingFile
                                                : AssetDiagnosticCode::MissingDependency));

        CHECK(PortCookRestored(scene));
        CHECK(scene.At<PlumeSystem>(scene.system).portLoadDependencies.Size() == 0);
    }
}

// 쓰는 노드 원소의 진단은 쿠킹 Error PlumePortDefaultInvalid(detail = 종류, related = 주인
// 에셋 — 시스템, 이미터 slot id, 스크립트 id)이고 사본은 Discard된다: 시스템 Null·OutsideHolder,
// 이미터 ClassMismatch, 스크립트 Duplicate.
TEST(PlumeSystemCook_PortDiagnosticsUsed) {
    // 종류마다 주인: Null·OutsideHolder 시스템, ClassMismatch 이미터, Duplicate 스크립트.
    const PlumePortDefaultIssueKind kinds[] = {
        PlumePortDefaultIssueKind::Null,
        PlumePortDefaultIssueKind::OutsideHolder,
        PlumePortDefaultIssueKind::ClassMismatch,
        PlumePortDefaultIssueKind::Duplicate,
    };
    for (const PlumePortDefaultIssueKind kind : kinds) {
        PortCookScene scene;
        REQUIRE(scene.ready);
        SystemCookShape shape;
        shape.systemPort = true;
        shape.emitterPort = true;
        shape.modulePort = true;
        scene.Build(shape);
        AssetId related = scene.systemId;
        switch (kind) {
        case PlumePortDefaultIssueKind::Null:
            PortCookAddEntry<PlumeSystem>(scene, scene.system, scene.systemPortNode,
                                          ObjectHandle{});
            break;
        case PlumePortDefaultIssueKind::OutsideHolder:
            PortCookAddEntry<PlumeSystem>(scene, scene.system, scene.systemPortNode,
                                          scene.NewInner<PlumeFixturePort>(scene.system, "Stray"));
            break;
        case PlumePortDefaultIssueKind::ClassMismatch:
            (void)PortCookNewDefault<PlumeEmitterVersion, PlumeFixtureOtherPort>(
                scene, scene.emitterVersion, scene.emitterPortNode);
            related = AssetId{StageEmitterId(0)};
            break;
        default: {
            const ObjectHandle port = PortCookDefault<PlumeScriptVersion>(
                scene, scene.scriptVersion, scene.modulePortNode, PortCookModuleScale);
            PortCookAddEntry<PlumeScriptVersion>(scene, scene.scriptVersion, scene.modulePortNode,
                                                 port);
            related = SystemCookId(SystemCookScriptLow);
            break;
        }
        }

        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        SystemCookOut out(scene.env.allocator);
        auto cooked = PortCookCook(scene, out);
        REQUIRE(!cooked);
        CHECK(cooked.Error() == ErrorCode::InvalidArgument);
        CHECK(out.failure.code == AssetDiagnosticCode::PlumePortDefaultInvalid);
        CHECK(out.failure.detail == static_cast<uint64>(kind));
        CHECK(out.failure.related == related);
        CHECK(out.sink.Bytes().IsEmpty());
        CHECK(PortCookRestored(scene));
        CHECK(logs.Count(LogLevel::Error, PortCookDefaultInvalid) == 1);
    }
}

// 쓰지 않는 원소의 진단은 시스템·이미터면 처리기 경고 PlumePortDefaultUnused(setting = 종류),
// 스크립트면 없음, 진단 없는 쓰지 않는 원소도 없음. 쿠킹은 성공한다.
TEST(PlumeSystemCook_PortDiagnosticsUnused) {
    PortCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.systemPort = true;
    shape.emitterPort = true;
    shape.modulePort = true;
    scene.Build(shape);
    (void)PortCookDefault<PlumeSystem>(scene, scene.system, PortCookMissingNode,
                                       PortCookSystemScale);
    (void)PortCookDefault<PlumeEmitterVersion>(scene, scene.emitterVersion,
                                               scene.particleUpdateNode, PortCookEmitterScale);
    (void)PortCookDefault<PlumeEmitterVersion>(scene, scene.emitterVersion, scene.emitterMapNode,
                                               PortCookEmitterScale);
    PortCookAddEntry<PlumeEmitterVersion>(scene, scene.emitterVersion, scene.emitterUnusedNode,
                                          ObjectHandle{});
    (void)PortCookDefault<PlumeScriptVersion>(scene, scene.scriptVersion, PortCookMissingNode,
                                              PortCookModuleScale);
    // 쓰는 노드의 정상 원소(진단 없음)다.
    (void)PortCookDefault<PlumeSystem>(scene, scene.system, scene.systemPortNode,
                                       PortCookSystemScale);
    SystemCookOut out(scene.env.allocator);
    REQUIRE(PortCookCook(scene, out));
    CHECK(out.warnings.Size() == PortCookUnusedWarnings);
    CHECK(PortCookHasWarning(out, PlumePortDefaultIssueKind::NodeMissing));
    CHECK(PortCookHasWarning(out, PlumePortDefaultIssueKind::NotInput));
    CHECK(PortCookHasWarning(out, PlumePortDefaultIssueKind::NotPortType));
    CHECK(PortCookHasWarning(out, PlumePortDefaultIssueKind::Null));
    CHECK(!out.sink.Bytes().IsEmpty());
    CHECK(PortCookRestored(scene));
}

// User 포트 매개변수: 객체 없음 → PlumeUserPortParameterInvalid detail 1, 다른 class → detail 2.
TEST(PlumeSystemCook_PortDiagnosticsUser) {
    const uint64 details[] = {PortCookUserNull, PortCookUserClassMismatch};
    for (const uint64 detail : details) {
        PortCookScene scene;
        REQUIRE(scene.ready);
        SystemCookShape shape;
        shape.userPort = true;
        scene.Build(shape);
        if (detail == PortCookUserClassMismatch) {
            PortCookSetUserObject(scene,
                                  scene.NewInner<PlumeFixtureOtherPort>(scene.system, "UserPort"));
        }

        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        SystemCookOut out(scene.env.allocator);
        auto cooked = PortCookCook(scene, out);
        REQUIRE(!cooked);
        CHECK(cooked.Error() == ErrorCode::InvalidArgument);
        CHECK(out.failure.code == AssetDiagnosticCode::PlumeUserPortParameterInvalid);
        CHECK(out.failure.detail == detail);
        CHECK(out.sink.Bytes().IsEmpty());
        CHECK(PortCookRestored(scene));
        CHECK(logs.Count(LogLevel::Error, PortCookUserInvalid) == 1);
    }
}

// 예약 이름 겹침은 AlreadyExists(진단 code None)이고, 쓰기 실패 뒤에도 사본은 Discard되고 에디터
// 시스템이 되돌아온다.
TEST(PlumeSystemCook_PortCopyFailures) {
    {
        PortCookScene scene;
        REQUIRE(scene.ready);
        SystemCookShape shape;
        shape.systemPort = true;
        scene.Build(shape);
        const ObjectHandle blocker =
            scene.NewInner<PlumeFixturePort>(scene.system, PortCookFirstCopy);
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        SystemCookOut out(scene.env.allocator);
        auto cooked = PortCookCook(scene, out);
        REQUIRE(!cooked);
        CHECK(cooked.Error() == ErrorCode::AlreadyExists);
        CHECK(out.failure.code == AssetDiagnosticCode::None);
        CHECK(out.failure.error == ErrorCode::AlreadyExists);
        CHECK(scene.At<PlumeSystem>(scene.system).portObjects.Size() == 0);
        auto kept = scene.Objects().FindChild(scene.Access(), scene.system, PortCookFirstCopy);
        CHECK(kept && kept.Value() == blocker);
        CHECK(logs.Count(LogLevel::Error, PortCookObjectsFailed) == 1);
    }

    PortCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(PortCookAllShape());
    PortCookFillDefaults(scene);
    SystemCookOpener opener;
    opener.Add(SystemCookId(SystemCookScriptLow), scene.scriptPackage.Handle());
    SystemCookOut out(scene.env.allocator);
    PortCookFailingSink failing;
    CookContext context = scene.Context(out, &opener, ObjectHandle{}, AssetId{});
    context.sink = &failing;
    auto cooked = scene.processor.Cook(context);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::IoError);
    CHECK(PortCookRestored(scene));
}

// 실행 설정 포트 테이블(9.10.7절): 쿠킹 패키지의 portObjects로 Object 근원마다 실행 객체(사본
// 값을 복사), User 자리 null, User 근원은 시스템 기본 User 객체로 만든 기본 실행 객체다. 묶음
// 설정 ports가 테이블을 가리키고, 그 설정으로 만든 묶음이 기본 User 포트로 인스턴스를 더한다.
TEST(EnginePlume_PortRuntimeData) {
    PortCookScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle loaded = PortRuntimeLoaded(scene);
    PlumeCompiledSystemData data;
    PortCookLoadedData(scene, loaded, data);
    auto made = PortRuntimeMake(scene, loaded, Move(data), true);
    REQUIRE(made);
    const PlumeSystemRuntimeData& runtime = *made.Value();
    const usize sources = PortCookObjectSources + PortCookUserSources;
    REQUIRE(runtime.compiled.portSources.Size() == sources);
    REQUIRE(runtime.portRuntimes.Size() == sources);
    REQUIRE(runtime.portTable.Size() == sources);
    CHECK(runtime.settings.ports.Data() == runtime.portTable.Data());
    CHECK(runtime.settings.ports.Size() == sources);
    REQUIRE(runtime.userPortRuntimes.Size() == PortCookUserSources);
    REQUIRE(runtime.userPorts.Size() == PortCookUserSources);
    CHECK(runtime.userPorts[0] == runtime.userPortRuntimes[0].Get());
    CHECK(PortCookRuntimeScale(*runtime.userPorts[0]) == PortCookUserScale);
    for (usize index = 0; index < sources; ++index) {
        const PlumeCompiledPortSourceData& source = runtime.compiled.portSources[index];
        if (source.kind == PlumePortSourceKind::User) {
            CHECK(runtime.portTable[index] == nullptr);
            CHECK(runtime.portRuntimes[index].Get() == nullptr);
            continue;
        }

        REQUIRE(runtime.portTable[index] != nullptr);
        CHECK(runtime.portTable[index] == runtime.portRuntimes[index].Get());
        const PlumeCompiledPortData* origin = PortCookOrigin(runtime.compiled, source);
        REQUIRE(origin != nullptr);
        CHECK(PortCookRuntimeScale(*runtime.portTable[index]) == PortCookExpected(scene, *origin));
    }

    auto batch = PlumeSystemBatch::Create(runtime.settings);
    REQUIRE(batch);
    RandomStream stream(PortRuntimeSeed, PlumeHostRandomStream);
    PlumeInstanceSimSettings instanceSettings;
    instanceSettings.userPorts = runtime.userPorts.View();
    CHECK(static_cast<bool>(batch.Value()->AddInstance(instanceSettings, stream)));
}

// 쿠킹 값으로 도는 포트(PU8d2b — 9.10.9절): 모든 포트 모양 + 생성 정보를 쿠킹·로드해 실행 설정으로
// 호스트에서 돈다. Scale 입력 기본값(PortRunScaleInput)에 쿠킹 사본 값을 곱한 값이 나온다 — 시스템
// 갱신 System.F0(시스템 사본), 입자 갱신 PortA(이미터 사본)·PortB(원소 없는 노드의 새 객체)·
// PortUser(기본 User 객체), 입자 생성 모듈 호출의 Particles.Age(스크립트 주인 사본). 입자 갱신은 앞
// 프레임에 생긴 입자만 돈다(이번 프레임 생성은 갱신 앞이 아니다).
TEST(EnginePlume_PortRuntimeRuns) {
    PortCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape = PortCookAllShape();
    shape.spawnCount = PortRunSpawnCount;
    scene.Build(shape);
    PortCookFillDefaults(scene);
    SystemCookOut out(scene.env.allocator);
    REQUIRE(PortCookCook(scene, out).IsOk());
    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    PlumeCompiledSystemData data;
    PortCookLoadedData(scene, loaded, data);
    auto made = PortRuntimeMake(scene, loaded, Move(data), true);
    REQUIRE(made);
    const PlumeSystemRuntimeData& runtime = *made.Value();
    const PlumeCompiledSystemData& compiled = runtime.compiled;
    PlumeSimulationHostSettings hostSettings;
    hostSettings.seed = static_cast<uint64>(PortRuntimeSeed);
    hostSettings.limitDeltaTime = false;
    PlumeSimulationHost host(hostSettings);
    auto batch = host.AddSystem(runtime.settings);
    REQUIRE(batch);
    PlumeInstanceSimSettings instanceSettings;
    instanceSettings.userPorts = runtime.userPorts.View();
    auto added = batch.Value()->AddInstance(instanceSettings);
    REQUIRE(added);
    const PlumeSystemInstance& instance = *added.Value();
    for (int32 frame = 1; frame <= PortRunFrames; ++frame) {
        REQUIRE(host.Tick(PortRunDelta).IsOk());
    }

    const int32 total = PortRunSpawnCount * PortRunFrames;
    const int32 updated = PortRunSpawnCount * (PortRunFrames - 1);
    REQUIRE(instance.Emitter(0).NumParticles() == total);
    CHECK(PortRunSystemFloat(compiled, instance, "System.F0") ==
          PortRunScaleInput * PortCookSystemScale);
    CHECK(PortRunCount(compiled, instance, "Particles.Age",
                       PortRunScaleInput * PortCookModuleScale) == total);
    CHECK(PortRunCount(compiled, instance, "Particles.PortA",
                       PortRunScaleInput * PortCookEmitterScale) == updated);
    CHECK(PortRunCount(compiled, instance, "Particles.PortB",
                       PortRunScaleInput * PortCookFreshScale) == updated);
    CHECK(PortRunCount(compiled, instance, "Particles.PortUser",
                       PortRunScaleInput * PortCookUserScale) == updated);
}

// 손상된 포트 자료는 실행 설정을 만들지 않는다(Error 로그 하나씩): 근원 수가 portObjects 수와 다름·
// Object 근원 타입이 객체 class와 다름·User 근원 이름의 매개변수 없음 CorruptData, registry 없음
// InvalidArgument.
TEST(EnginePlume_PortRuntimeDataCorrupt) {
    PortCookScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle loaded = PortRuntimeLoaded(scene);
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);

    PlumeCompiledSystemData extra;
    PortCookLoadedData(scene, loaded, extra);
    REQUIRE(extra.portSources.TryEmplaceBack(scene.env.allocator));
    auto counted = PortRuntimeMake(scene, loaded, Move(extra), true);
    REQUIRE(!counted);
    CHECK(counted.Error() == ErrorCode::CorruptData);
    CHECK(logs.Count(LogLevel::Error, PortRuntimeCountError) == 1);

    PlumeCompiledSystemData mismatched;
    PortCookLoadedData(scene, loaded, mismatched);
    REQUIRE(mismatched.portSources[0].kind == PlumePortSourceKind::Object);
    mismatched.portSources[0].type = PlumeEnsureFixturePorts().other;
    auto classed = PortRuntimeMake(scene, loaded, Move(mismatched), true);
    REQUIRE(!classed);
    CHECK(classed.Error() == ErrorCode::CorruptData);
    CHECK(logs.Count(LogLevel::Error, PortRuntimeObjectError) == 1);

    PlumeCompiledSystemData renamed;
    PortCookLoadedData(scene, loaded, renamed);
    bool hasUser = false;
    for (PlumeCompiledPortSourceData& source : renamed.portSources) {
        if (source.kind == PlumePortSourceKind::User) {
            REQUIRE(source.name.TryAssign(PortRuntimeMissingUser));
            hasUser = true;
        }
    }

    REQUIRE(hasUser);
    auto unnamed = PortRuntimeMake(scene, loaded, Move(renamed), true);
    REQUIRE(!unnamed);
    CHECK(unnamed.Error() == ErrorCode::CorruptData);
    CHECK(logs.Count(LogLevel::Error, PortRuntimeObjectError) == 2);

    PlumeCompiledSystemData unread;
    PortCookLoadedData(scene, loaded, unread);
    auto registryless = PortRuntimeMake(scene, loaded, Move(unread), false);
    REQUIRE(!registryless);
    CHECK(registryless.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, PortRuntimeRegistryError) == 1);
}

} // namespace rocks::plume_port_objects_cook_test

#endif
