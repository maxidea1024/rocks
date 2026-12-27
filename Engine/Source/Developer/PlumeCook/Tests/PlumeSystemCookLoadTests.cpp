#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookLoadRig.h"

#include <EnginePlume/EffectArrayPorts.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeSystemInstance.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/SoftObjectRef.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixturePort.generated.h>
#include <PlumeTestFixtures/PlumeFixturePort.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeTestFixtures/PlumeFixtureTickPort.generated.h>
#include <PlumeTestFixtures/PlumeFixtureTickPort.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// PU5h3b2 쿠킹 → 로드 왕복 시험이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b2): 처리기가 쓴 시스템 패키지를 손으로 돌리는
// 로더 IO·worker 위의 AssetManager로 읽고, World의 ComponentAssetLoader가 효과 컴포넌트에 공유
// 실행 자료를 넣어 활성한다. 실패 통지(IO 실패·손상된 compiled)와 동기 실패(매니페스트에 없는 id)는
// 활성이 대기에 머물지 않는다. 객체 User 매개변수 override(PU7d3b — 10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.4절)는 등록이 열고, 선언 타입으로 좁혀 다시 열며, 시스템을 바꾸면
// 놓는다. DataPort User override(PU8d2 — 09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.7절 개정
// 150)는 시스템 기본 User 포트 객체를 컴포넌트 하위 객체로 복사해 User 포트 실행 객체를 바꾸고,
// 포트 tick 그룹 요구(9.10.8절)는 효과 phase를 정한다. 순서는 모두 시험이 정한다(Settle·Tick).
namespace rocks::plume_system_cook_load_test {

using namespace rocks::asset_test;
using namespace rocks::plume_system_cook_test;

namespace {

constexpr StringView LoadFailedWarning = "Plume system {Asset} failed to load: {Error}";
constexpr StringView LoadNotActivatedWarning =
    "Effect component was not activated: Plume system {Asset} failed to load";
constexpr StringView LoadRequestWarning = "Plume system {Asset} could not be requested: {Error}";
// 실행 자료 읽기 실패 Error다(손상 compiled만 — IO 실패는 로더 오류라 읽지 않는다).
constexpr StringView LoadReadError =
    "Plume system {Asset} runtime data was not read: {Step} ({Error})";
// 손상 compiled 틀 Error다(4 byte라 compiled 판독기가 머리에서 멈춘다 — 단계 Error는 따로 내지
// 않는다).
constexpr StringView LoadCorruptError = "Compiled Plume system is corrupt: {Cause}";
constexpr StringView LoadSubObjectWarning =
    "Plume system {Asset} is not loaded: sub-object paths are not supported";
// 하위 객체 경로다(지원하지 않는 참조).
constexpr StringView LoadSubObjectPath = "Inner";
constexpr StringView LoadObjectFailedWarning =
    "Effect parameter {Name} object {Asset} failed to load ({Error})";
// 객체 override 차례(Thing·Mesh)와 그 로더 slot이다.
constexpr uint32 LoadThingOrder = 0;
constexpr uint32 LoadMeshOrder = 1;
constexpr uint32 LoadThingSlot = ComponentPlumeUserObjectSlotFirst + LoadThingOrder;
constexpr uint32 LoadMeshSlot = ComponentPlumeUserObjectSlotFirst + LoadMeshOrder;
// User 포트 이름(User. 앞부분 없이)·대소문자가 다른 같은 이름·시스템에 없는 이름이다.
constexpr StringView LoadPortShortName = "Px";
constexpr StringView LoadPortOtherCaseName = "user.px";
constexpr StringView LoadPortMissingName = "Missing";
// 첫 override 사본의 객체 이름(UserPort_<번호> — 가장 작은 빈 번호)과 시험 Warning이다.
constexpr StringView LoadPortFirstCopyName = "UserPort_0";
// 포트 초기화 실패 Error다(PlumeSystemBatchPorts — 인스턴스는 완료한다).
constexpr StringView LoadPortInitError =
    "Plume port {Index} of system {System} could not initialize ({Error}); the instance completes";
constexpr StringView LoadPortMismatchWarning =
    "Effect user port override {Name} does not match the system ({Error}); the default user port "
    "is used";
constexpr StringView LoadPortCountWarning =
    "Effect has {Names} user port override names for {Objects} objects";
constexpr StringView LoadPortNotOverriddenWarning =
    "Effect user port {Name} could not be overridden ({Error})";
// 리플렉션으로 지우는 override 이름 원소 경로다(객체 표와 길이가 어긋난다).
constexpr const char* LoadPortFirstNamePath = "userPortOverrideNames[0]";

constexpr StringView LoadTickConflictWarning =
    "Effect ports require conflicting phases {First} and {Last}; using {Phase}";

} // namespace

// 같은 쿠킹 시스템의 컴포넌트 둘은 준비 뒤 같은 공유 실행 자료를 받고, 자동 활성해 tick하면
// 인스턴스가 돈다.
TEST(PlumeSystemCookLoad_RoundTripSharesData) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    const ObjectHandle first = rig.Spawn(SystemCookId(SystemCookSystemLow));
    const ObjectHandle second = rig.Spawn(SystemCookId(SystemCookSystemLow));
    CHECK(rig.DataOf(first) == nullptr);
    REQUIRE(rig.Settle());
    const PlumeSystemRuntimeData* data = rig.DataOf(first);
    REQUIRE(data != nullptr);
    CHECK(rig.DataOf(second) == data);
    REQUIRE(rig.Tick());
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(first));
    CHECK(rig.IsActive(second));
}

// 시스템 패키지 IO 실패는 실패 통지와 로드 실패 표지다 — 자동 활성은 경고로 끝나고 대기에 머물지
// 않는다.
TEST(PlumeSystemCookLoad_IoFailureNotifies) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    REQUIRE(rig.FailIo(SystemCookSystemLow, ErrorCode::IoError));
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = rig.Spawn(SystemCookId(SystemCookSystemLow));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Tick());
    CHECK(rig.DataOf(component) == nullptr);
    CHECK(!rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Warning, LoadFailedWarning) == 1);
    CHECK(logs.Count(LogLevel::Warning, LoadNotActivatedWarning) >= 1);
    CHECK(logs.Count(LogLevel::Error, LoadReadError) == 0);
}

// 손상된 compiled bulk는 형식 Error를 남기고 IO 실패와 같은 실패 경로다.
TEST(PlumeSystemCookLoad_CorruptCompiledNotifies) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadCorruptLow));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Tick());
    CHECK(rig.DataOf(component) == nullptr);
    CHECK(!rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Warning, LoadFailedWarning) == 1);
    CHECK(logs.Count(LogLevel::Warning, LoadNotActivatedWarning) >= 1);
    CHECK(logs.Count(LogLevel::Error, LoadCorruptError) == 1);
}

// 매니페스트에 없는 id는 요청이 바로 실패한다 — 경고와 실패 표지라 자동 활성이 대기에 머물지
// 않는다(PUD182).
TEST(PlumeSystemCookLoad_UnknownIdFailsSynchronously) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadMissingLow));
    CHECK(logs.Count(LogLevel::Warning, LoadRequestWarning) == 1);
    REQUIRE(rig.Tick());
    REQUIRE(rig.Tick());
    CHECK(!rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Warning, LoadNotActivatedWarning) >= 1);
}

// 하위 객체 경로 참조는 요청하지 않고 경고와 실패 표지다 — 자동 활성이 대기에 머물지 않는다
// (PUD182).
TEST(PlumeSystemCookLoad_SubObjectPathFails) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = rig.Spawn(SystemCookId(SystemCookSystemLow), LoadSubObjectPath);
    CHECK(logs.Count(LogLevel::Warning, LoadSubObjectWarning) == 1);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Tick());
    CHECK(rig.DataOf(component) == nullptr);
    CHECK(!rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Warning, LoadNotActivatedWarning) >= 1);
}

// 객체 override 로드 왕복: 등록 전 Set은 등록이 연다. object 선언(Thing)은 아무 에셋이나 받아
// 준비되면 인스턴스 저장소 값이다. 준비 전 SetObject로 연 staticMesh 선언(Mesh)은 선언을 알게 되면
// StaticMesh 기대 타입으로 다시 열려 로더 실패 통지(Warning 한 번)와 기본 객체다. 시스템을
// resetOverrides로 바꾸면 lease와 실패 항목을 모두 놓는다.
TEST(PlumeSystemCookLoad_EffectObjectLoads) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets() && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    const AssetId other = SystemCookId(SystemCookSystemLow);
    const ObjectHandle component =
        rig.SpawnWith(SystemCookId(LoadObjectLow), StringView(), [&](EffectComponent& effect) {
            SoftObjectRef<Object> reference(rig.allocator);
            REQUIRE(reference.TryAssign(other, StringView()));
            CHECK(effect.SetObject(SystemCookObjectThingName, reference));
            CHECK(effect.SetObject(SystemCookObjectMeshName, reference));
            CHECK(effect.ObjectLoadState(LoadThingOrder) == EffectObjectLoad::Idle);
        });
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ObjectLoadState(LoadThingOrder) == EffectObjectLoad::Pending);
        CHECK(effect.ObjectLoadState(LoadMeshOrder) == EffectObjectLoad::Pending);
    });
    CHECK(rig.Loader().IsPending(component, LoadThingSlot));
    CHECK(rig.Loader().IsPending(component, LoadMeshSlot));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ObjectLoadState(LoadThingOrder) == EffectObjectLoad::Ready);
        CHECK(effect.ObjectLoadState(LoadMeshOrder) == EffectObjectLoad::Failed);
        auto thing = effect.GetObject(SystemCookObjectThingName);
        REQUIRE(thing);
        CHECK(!thing.Value().IsNull());
        auto mesh = effect.GetObject(SystemCookObjectMeshName);
        REQUIRE(mesh);
        CHECK(mesh.Value().IsNull());
    });
    CHECK(rig.Loader().FindLease(component, LoadThingSlot) != nullptr);
    CHECK(logs.Count(LogLevel::Warning, LoadObjectFailedWarning) == 1);

    rig.On(component, [&](EffectComponent& effect) noexcept {
        SoftObjectRef<PlumeSystem> next(rig.allocator);
        REQUIRE(next.TryAssign(other, StringView()));
        REQUIRE(effect.SetSystem(next, true));
        CHECK(effect.ParameterOverrideObjects().IsEmpty());
    });
    CHECK(rig.Loader().FindLease(component, LoadThingSlot) == nullptr);
    CHECK(!rig.Loader().IsPending(component, LoadThingSlot));
    CHECK(!rig.Loader().IsPending(component, LoadMeshSlot));
}

// DataPort User override(9.10.7절 개정 150 — UE OverrideParameters의 DI 사본): UserPortOverride는
// 시스템 기본 User 포트 객체를 컴포넌트 하위 객체(UserPort_0)로 복사해 돌려주고 그 실행 객체가 User
// 포트가 된다. 값을 고친 뒤 RefreshUserPort가 실행 객체를 바꾸고, ClearUserPortOverride가 기본
// User 포트로 돌린다. SetObject·GetObject는 DataPort 선언을 거절한다. 같은 이름의 다른 포트 class
// 시스템으로 바꾸면 Warning과 기본 User 포트이고(그동안 UserPortOverride는 TypeMismatch) 원래
// 시스템으로 돌아오면 override를 다시 쓴다.
// resetOverrides는 override를 지운다. 끈 컴포넌트는 바꾸기만 하고, 다시 만든 인스턴스는 override로
// 시작한다. 리플렉션으로 두 표의 길이가 어긋나면 Warning 한 번이다.
TEST(EnginePlume_PortUserOverride) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(true, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto settle = [&]() noexcept {
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
    };
    auto userScale = [&](ObjectHandle component) noexcept {
        float scale = PortCookNoScale;
        rig.On(component, [&](EffectComponent& effect) noexcept {
            if (effect.UserPorts().Size() == 1 && effect.UserPorts()[0] != nullptr) {
                scale = PortCookRuntimeScale(*effect.UserPorts()[0]);
            }
        });
        return scale;
    };
    // User 포트 테이블이 시스템 기본 실행 객체인가다.
    auto usesDefault = [&](ObjectHandle component) noexcept {
        bool same = false;
        rig.On(component, [&](EffectComponent& effect) noexcept {
            const PlumeSystemRuntimeData* data = effect.SystemData().Get();
            same = data != nullptr && data->userPorts.Size() == 1 &&
                   effect.UserPorts().Size() == 1 && effect.UserPorts()[0] == data->userPorts[0];
        });
        return same;
    };
    auto overridePort = [&](ObjectHandle component) noexcept {
        ObjectHandle port;
        rig.On(component, [&](EffectComponent& effect) noexcept {
            auto made = effect.UserPortOverride(LoadPortShortName);
            REQUIRE(made);
            port = made.Value();
        });
        return port;
    };
    auto setSystem = [&](ObjectHandle component, uint64 low, bool resetOverrides) noexcept {
        rig.On(component, [&](EffectComponent& effect) noexcept {
            SoftObjectRef<PlumeSystem> reference(rig.allocator);
            REQUIRE(reference.TryAssign(SystemCookId(low), StringView()));
            CHECK(effect.SetSystem(reference, resetOverrides));
        });
    };

    // 준비 전에는 선언을 모른다(InvalidArgument).
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadPortLow));
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.UserPortOverride(LoadPortShortName).Error() == ErrorCode::InvalidArgument);
        CHECK(effect.RefreshUserPort(LoadPortShortName).Error() == ErrorCode::InvalidArgument);
    });
    settle();
    REQUIRE(rig.IsActive(component));
    CHECK(usesDefault(component));
    CHECK(userScale(component) == LoadPortDefaultScale);

    // 오류: 없는 이름 NotFound, 없는 override의 Refresh·Clear NotFound, SetObject·GetObject는
    // DataPort 선언을 거절한다(TypeMismatch — User 포트는 UserPortOverride).
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.UserPortOverride(LoadPortMissingName).Error() == ErrorCode::NotFound);
        CHECK(effect.RefreshUserPort(LoadPortShortName).Error() == ErrorCode::NotFound);
        CHECK(effect.ClearUserPortOverride(LoadPortShortName).Error() == ErrorCode::NotFound);
        CHECK(effect.SetObject(SystemCookUserPortName, SoftObjectRef<Object>(rig.allocator))
                  .Error() == ErrorCode::TypeMismatch);
        CHECK(effect.GetObject(SystemCookUserPortName).Error() == ErrorCode::TypeMismatch);
    });

    // 사본은 기본 값을 갖는 하위 객체 UserPort_0이고 그 실행 객체가 User 포트다. 두 번째 부름(User.
    // 앞부분·대소문자 무시)은 같은 객체다.
    const ObjectHandle first = overridePort(component);
    REQUIRE(!first.IsNull());
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto child = rig.world->Objects().FindChild(rig.world->Access(), effect.Handle(),
                                                    LoadPortFirstCopyName);
        REQUIRE(child);
        CHECK(child.Value() == first);
        auto again = effect.UserPortOverride(LoadPortOtherCaseName);
        REQUIRE(again);
        CHECK(again.Value() == first);
    });
    CHECK(!usesDefault(component));
    CHECK(userScale(component) == LoadPortDefaultScale);
    rig.EditPort<PlumeFixturePort>(
        first, [](PlumeFixturePort& port) noexcept { CHECK(port.scale == LoadPortDefaultScale); });

    // 값을 고쳐도 실행 객체는 사본이라 그대로이고, RefreshUserPort가 바꾼다(도는 인스턴스는 다시
    // 초기화하고 계속 돈다).
    rig.EditPort<PlumeFixturePort>(
        first, [](PlumeFixturePort& port) noexcept { port.scale = LoadPortEditedScale; });
    CHECK(userScale(component) == LoadPortDefaultScale);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.RefreshUserPort(LoadPortShortName));
    });
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    CHECK(userScale(component) == LoadPortEditedScale);

    // Clear: 기본 User 포트로 돌아가고 사본은 Discard다. 다시 override하면 새 사본(기본 값)이다.
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ClearUserPortOverride(LoadPortShortName));
    });
    CHECK(usesDefault(component));
    CHECK(!rig.world->With<PlumeFixturePort>(first, [](PlumeFixturePort&) noexcept {}));
    const ObjectHandle second = overridePort(component);
    CHECK(second != first);
    CHECK(userScale(component) == LoadPortDefaultScale);
    rig.EditPort<PlumeFixturePort>(
        second, [](PlumeFixturePort& port) noexcept { port.scale = LoadPortEditedScale; });
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.RefreshUserPort(LoadPortShortName));
    });
    CHECK(userScale(component) == LoadPortEditedScale);

    // 같은 이름(User.Px)이 Tick 포트 class인 시스템: override가 맞지 않아 Warning 한 번과 기본 User
    // 포트다(override 객체는 남는다). 원래 시스템으로 돌아오면 override를 다시 쓴다.
    const uint32 mismatchBefore = logs.Count(LogLevel::Warning, LoadPortMismatchWarning);
    setSystem(component, LoadTickPortLow, false);
    settle();
    CHECK(rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Warning, LoadPortMismatchWarning) == mismatchBefore + 1);
    CHECK(usesDefault(component));
    CHECK(rig.world->With<PlumeFixturePort>(second, [](PlumeFixturePort&) noexcept {}));
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.UserPortOverride(LoadPortShortName).Error() == ErrorCode::TypeMismatch);
    });
    setSystem(component, LoadPortLow, false);
    settle();
    CHECK(rig.IsActive(component));
    CHECK(userScale(component) == LoadPortEditedScale);

    // resetOverrides는 override를 지운다(사본 Discard — 돌아와도 기본 값이다).
    setSystem(component, LoadTickPortLow, true);
    settle();
    CHECK(!rig.world->With<PlumeFixturePort>(second, [](PlumeFixturePort&) noexcept {}));
    setSystem(component, LoadPortLow, false);
    settle();
    CHECK(usesDefault(component));
    CHECK(userScale(component) == LoadPortDefaultScale);

    // 끈 컴포넌트는 바꾸기만 하고 활성하지 않는다. 다시 만든 인스턴스는 override로 시작한다.
    rig.On(component, [&](EffectComponent& effect) noexcept { effect.DeactivateImmediate(); });
    CHECK(!rig.IsActive(component));
    const ObjectHandle third = overridePort(component);
    rig.EditPort<PlumeFixturePort>(
        third, [](PlumeFixturePort& port) noexcept { port.scale = LoadPortEditedScale; });
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.RefreshUserPort(LoadPortShortName));
    });
    REQUIRE(rig.Tick());
    CHECK(!rig.IsActive(component));
    CHECK(userScale(component) == LoadPortEditedScale);
    rig.On(component, [&](EffectComponent& effect) noexcept { effect.ReinitializeSystem(); });
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    CHECK(userScale(component) == LoadPortEditedScale);

    // Object 선언(User.Thing)은 User 포트가 아니다(TypeMismatch).
    const ObjectHandle objects = rig.Spawn(SystemCookId(LoadObjectLow));
    settle();
    rig.On(objects, [&](EffectComponent& effect) noexcept {
        CHECK(effect.UserPortOverride(SystemCookObjectThingName).Error() ==
              ErrorCode::TypeMismatch);
    });

    // 리플렉션으로 이름 원소를 지우면 객체 표와 길이가 어긋난다: Warning 한 번(다시 맞추기는 다시
    // 경고하지 않는다)과 기본 User 포트이고, 그동안 UserPortOverride는 CorruptData다.
    const uint32 countBefore = logs.Count(LogLevel::Warning, LoadPortCountWarning);
    REQUIRE(rig.RemovePath(component, LoadPortFirstNamePath));
    CHECK(logs.Count(LogLevel::Warning, LoadPortCountWarning) == countBefore + 1);
    CHECK(usesDefault(component));
    const uint32 notOverriddenBefore = logs.Count(LogLevel::Warning, LoadPortNotOverriddenWarning);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.UserPortOverride(LoadPortShortName).Error() == ErrorCode::CorruptData);
        effect.ReinitializeSystem();
    });
    CHECK(logs.Count(LogLevel::Warning, LoadPortNotOverriddenWarning) == notOverriddenBefore + 1);
    CHECK(logs.Count(LogLevel::Warning, LoadPortCountWarning) == countBefore + 1);
}

// 포트 tick 그룹(9.10.8절): UsePrerequisites phase는 포트 first까지 오르고(활성 때 인스턴스를 만든
// 뒤 다시 정한다), 포트가 바뀌면 프레임 경계에서 따라가며, 범위 밖 요구는 PreRender로 clamp한다.
// first > last면 활성 때 경고를 한 번 낸다(프레임마다 다시 보는 계산은 경고하지 않는다). 다른 tick
// 방식과 이번 프레임 데이터가 필요 없는 시스템은 포트 요구를 보지 않는다. 포트는 override 사본의
// tickFirst·tickLast를 고치고 RefreshUserPort로 바꾼다.
TEST(EnginePlume_PortTickGroups) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto settle = [&]() noexcept {
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
    };
    auto phaseOf = [&](ObjectHandle component) noexcept {
        uint32 phase = PlumePhaseCount;
        rig.On(component, [&](EffectComponent& effect) noexcept {
            auto got = rig.world->GetSubsystem<PlumeWorldSubsystem>()->EffectPhase(effect.Effect());
            if (got) {
                phase = got.Value();
            }
        });
        return phase;
    };
    ObjectHandle port;
    auto refresh = [&](ObjectHandle component, int32 first, int32 last) noexcept {
        rig.EditPort<PlumeFixtureTickPort>(port, [&](PlumeFixtureTickPort& value) noexcept {
            value.tickFirst = first;
            value.tickLast = last;
        });
        rig.On(component, [&](EffectComponent& effect) noexcept {
            CHECK(effect.RefreshUserPort(LoadPortShortName));
        });
    };
    auto conflicts = [&]() noexcept {
        return logs.Count(LogLevel::Warning, LoadTickConflictWarning);
    };

    // 기본 User 포트가 LateUpdate부터 요구한다(부모가 없어 선행은 PrePhysics).
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadTickPortLow));
    settle();
    REQUIRE(rig.IsActive(component));
    CHECK(phaseOf(component) == PlumeLateUpdatePhase);

    // override 사본(처음엔 기본과 같은 LateUpdate)을 PostPhysics부터로 고치면 프레임 경계에서
    // phase를 내린다.
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto made = effect.UserPortOverride(SystemCookUserPortName);
        REQUIRE(made);
        port = made.Value();
    });
    REQUIRE(!port.IsNull());
    REQUIRE(rig.Tick());
    CHECK(phaseOf(component) == PlumeLateUpdatePhase);
    refresh(component, static_cast<int32>(PlumePostPhysicsPhase), LoadTickNoLast);
    settle();
    CHECK(rig.IsActive(component));
    CHECK(phaseOf(component) == PlumePostPhysicsPhase);

    // first > last: 프레임 계산은 경고하지 않고, 다시 만든 인스턴스의 활성이 한 번 경고한다.
    refresh(component, static_cast<int32>(PlumePreRenderPhase),
            static_cast<int32>(PlumePostPhysicsPhase));
    REQUIRE(rig.Tick());
    CHECK(phaseOf(component) == PlumePreRenderPhase);
    CHECK(conflicts() == 0);
    rig.On(component, [&](EffectComponent& effect) noexcept { effect.ReinitializeSystem(); });
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    CHECK(phaseOf(component) == PlumePreRenderPhase);
    CHECK(conflicts() == 1);

    // 범위 밖 first는 PreRender로 clamp한다(last 제한 없음 — 경고 없음).
    refresh(component, static_cast<int32>(LoadTickOutOfRangeFirst), LoadTickNoLast);
    rig.On(component, [&](EffectComponent& effect) noexcept { effect.ReinitializeSystem(); });
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    CHECK(phaseOf(component) == PlumePreRenderPhase);
    CHECK(conflicts() == 1);

    // 다른 tick 방식은 포트 요구를 보지 않는다.
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetTickBehavior(EffectTickBehavior::ForceFirst));
    });
    CHECK(phaseOf(component) == PlumePrePhysicsPhase);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetTickBehavior(EffectTickBehavior::UsePrerequisites));
    });
    CHECK(phaseOf(component) == PlumePreRenderPhase);

    // 이번 프레임 데이터가 필요 없는 시스템은 포트가 LateUpdate를 요구해도 PrePhysics다.
    const ObjectHandle frameless = rig.Spawn(SystemCookId(LoadTickFramelessLow));
    settle();
    REQUIRE(rig.IsActive(frameless));
    CHECK(phaseOf(frameless) == PlumePrePhysicsPhase);
    CHECK(conflicts() == 1);
}

// 값만 바꾸기(9.13.5절 — PUD290): RefreshInPlace 포트(커브·배열)의 override·RefreshUserPort·배열
// 설정은 그 근원만 다시 만들어 시뮬레이션이 이어 가고(입자 수·나이) 다음 tick 입자 스크립트가 새
// 값을 읽는다. ClearUserPortOverride는 객체 교체라 ReInit이다(입자 0·나이 0).
TEST(EnginePlume_PortValuesOnly) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, true) && rig.StartWorld());
    constexpr StringView CurveName = "Cv";
    constexpr StringView ArrayName = "Px";
    // 커브 override는 첫 override라 UserPort_0이다. 키 없는 커브는 defaultValue를 낸다.
    constexpr StringView CurveCopyName = "UserPort_0";
    constexpr float CurveValue = 3.5f;
    auto settle = [&]() noexcept {
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
        REQUIRE(rig.Settle());
        REQUIRE(rig.Tick());
    };
    auto particles = [&](ObjectHandle component) noexcept {
        int32 count = -1;
        rig.On(component, [&](EffectComponent& effect) noexcept {
            if (const PlumeSystemInstance* instance = effect.Instance()) {
                count = instance->Emitter(0).NumParticles();
            }
        });
        return count;
    };
    auto age = [&](ObjectHandle component) noexcept {
        float value = -1.0f;
        rig.On(component, [&](EffectComponent& effect) noexcept {
            if (const PlumeSystemInstance* instance = effect.Instance()) {
                value = instance->Age();
            }
        });
        return value;
    };

    const ObjectHandle component = rig.Spawn(SystemCookId(LoadArrayCurveLow));
    settle();
    REQUIRE(rig.IsActive(component));
    const int32 started = particles(component);
    REQUIRE(started > 0);
    const float startAge = age(component);

    // 커브 override: 그 근원만 다시 만든다.
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.UserPortOverride(CurveName).IsOk());
    });
    CHECK(particles(component) == started);
    CHECK(age(component) == startAge);
    REQUIRE(rig.Tick());
    CHECK(particles(component) == started + LoadArraySpawnCount);
    CHECK(age(component) > startAge);

    CHECK(FloatRows(rig, component, "Particles.PortUser", LoadArrayDefaults[0]) > 0);
    CHECK(FloatRows(rig, component, "Particles.PortCurve", CurveValue) == 0);

    // RefreshUserPort(커브 사본 값을 바꾼 뒤)와 배열 설정도 제자리고, 앞서 있던 입자는 모두 다음
    // 갱신에서 새 값을 읽는다(새 입자는 그 프레임 갱신을 건너뛴다).
    const int32 running = particles(component);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto copy =
            rig.world->Objects().FindChild(rig.world->Access(), effect.Handle(), CurveCopyName);
        REQUIRE(copy);
        rig.EditPort<CurvePort>(
            copy.Value(), [&](CurvePort& port) noexcept { port.curve.defaultValue = CurveValue; });
        CHECK(effect.RefreshUserPort(CurveName).IsOk());
        const float values[] = {LoadArrayDefaults[2]};
        CHECK(SetEffectArray<float>(effect, ArrayName, Span<const float>(values)).IsOk());
    });
    CHECK(particles(component) == running);
    REQUIRE(rig.Tick());
    CHECK(particles(component) == running + LoadArraySpawnCount);
    CHECK(FloatRows(rig, component, "Particles.PortCurve", CurveValue) == running);
    CHECK(FloatRows(rig, component, "Particles.PortUser", LoadArrayDefaults[2]) == running);
    CHECK(IntRows(rig, component, "Particles.PortLength", 1) == running);

    // Clear는 객체를 바꾸므로 ReInit이다.
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ClearUserPortOverride(CurveName).IsOk());
    });
    CHECK(particles(component) == 0);
    CHECK(age(component) == 0.0f);
}

// 재진입(PUD297): User 포트를 바꾼 ReInit이 실패하면 완료 알림이 SetUserPorts 안에서 나간다. 받는
// 함수가 다시 User 포트를 바꿔도(안쪽 ApplyUserPorts는 다시 맞춤만 표시) 바깥이 마지막 테이블로
// 다시 맞춰, 테이블은 받는 함수가 만든 실행 객체를 가리키고 다시 활성하면 그 값으로 돈다.
TEST(EnginePlume_PortReentrantApply) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, true) && rig.StartWorld());
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadTickPortLow));
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.IsActive(component));

    ObjectHandle copy;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto made = effect.UserPortOverride(LoadPortShortName);
        REQUIRE(made);
        copy = made.Value();
    });
    rig.EditPort<PlumeFixtureTickPort>(
        copy, [](PlumeFixtureTickPort& port) noexcept { port.failInit = true; });

    // 처리기 안의 다시 맞춤은 표시만 하고, 표는 처리기가 끝난 뒤 바뀐다(PUD297). 처리기 안에서 본
    // 표 값(적용 중인 옛 값)과 끝난 뒤 값이 달라야 하고, 처리기가 바꾼 실행 객체(failInit 거짓)가
    // 남아 다시 초기화가 성공해야 한다.
    int32 finished = 0;
    const PlumePortRuntime* inHandler = nullptr;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.systemFinished.TryAddLambda([&](WeakObjectRef<EffectComponent>) noexcept {
            if (++finished != 1) {
                return;
            }

            rig.EditPort<PlumeFixtureTickPort>(
                copy, [](PlumeFixtureTickPort& port) noexcept { port.failInit = false; });
            rig.On(component, [&](EffectComponent& self) noexcept {
                REQUIRE(self.UserPorts().Size() == 1);
                inHandler = self.UserPorts()[0];
                CHECK(self.RefreshUserPort(LoadPortShortName));
                REQUIRE(self.UserPorts().Size() == 1);
                CHECK(self.UserPorts()[0] == inHandler);
            });
        }));
    });

    const uint32 errorsBefore = logs.Count(LogLevel::Error, LoadPortInitError);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.RefreshUserPort(LoadPortShortName));
    });
    CHECK(finished == 1);
    CHECK(logs.Count(LogLevel::Error, LoadPortInitError) == errorsBefore + 1);
    CHECK(!rig.IsActive(component));
    REQUIRE(inHandler != nullptr);
    const PlumePortRuntime* applied = nullptr;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.UserPorts().Size() == 1);
        applied = effect.UserPorts()[0];
        CHECK(applied != nullptr);
        CHECK(applied != inHandler);
        effect.ReinitializeSystem();
    });
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Error, LoadPortInitError) == errorsBefore + 1);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.UserPorts().Size() == 1);
        CHECK(effect.UserPorts()[0] == applied);
    });
}

} // namespace rocks::plume_system_cook_load_test

#endif
