#include <Base/Compiler.h>

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EnginePlume/EffectComponent.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

#include "EnginePlumeEffectFixture.h"
#include "EnginePlumeObjectScene.h"

// PU7d3b 효과 컴포넌트 객체 User 매개변수 override 시험이다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.4·10.17.8절 d3b): Set·Get 규칙(이름·등급·타입·renderTarget·하위
// 객체 경로·World 밖), 준비 통지(인스턴스 저장소 값·늦은 통지·실패 Warning과 기본 객체·빈 참조),
// override 저장(같은 이름 바꾸기·차례·값 ↔ 객체·resetOverrides), 33번째 객체 override Warning,
// 다시 활성할 때 넣기, 리플렉션으로 남은 DataPort override는 Warning 뒤 무시(활성은 그대로), 등록이
// 여는 것, 같은 자리는 다시 열지 않음, 이름을 바꾼 리플렉션 쓰기가 옛 handle을 되돌림, 참조 수
// 어긋남(Warning 한 번·채우기), 하위 객체 경로를 본다. 로더가 없는 World라 준비 통지는
// ApplyLoadedObject로 넣는다(로더 통지가 부르는 함수와 같다). 실제 로더 경로는
// PlumeSystemCookLoad_EffectObjectLoads다.
namespace engine_plume_effect_object_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

constexpr uint64 ObjectAssetLowA = 0x9181;
constexpr uint64 ObjectAssetLowB = 0x9182;
constexpr uint64 ObjectOtherSystemLow = 0x9183;
// 준비 통지가 넣는 시험 handle이다(저장소는 handle만 갖는다).
constexpr ObjectHandle ObjectLoadedA{9, 1, 1};
constexpr StringView ObjectInnerPath = "Inner";
constexpr uint32 ObjectFirst = 0;
constexpr uint32 ObjectSecond = 1;
// slot 범위(32)를 넘는 객체 override 수와 이름 글자 수다.
constexpr uint32 ObjectOverLimit = ComponentPlumeUserObjectSlotCount + 1;
constexpr usize ObjectNameLetters = 26;
constexpr const char* NotSetWarning = "Effect parameter {Name} was not set ({Error})";
constexpr const char* FailedWarning =
    "Effect parameter {Name} object {Asset} failed to load ({Error})";
constexpr const char* LimitWarning =
    "Effect parameter {Name} object is not loaded: more than {Count} object overrides";
constexpr const char* NotAppliedWarning =
    "Effect parameter override {Name} was not applied ({Error})";
constexpr const char* MismatchWarning =
    "Effect parameter object overrides do not match: {Objects} references for {Count} object "
    "overrides";
constexpr const char* SubObjectWarning =
    "Effect parameter {Name} object {Asset} is not loaded: sub-object paths are not supported";
// 리플렉션 쓰기 경로다(Apply RestartObjectLoads를 부른다).
constexpr const char* FirstOverrideNamePath = "parameterOverrides[0].name";
constexpr const char* FirstOverrideStaticPath = "parameterOverrides[0].isStatic";
constexpr const char* SecondOverrideStaticPath = "parameterOverrides[1].isStatic";
constexpr int32 ObjectStateValue = 3;
constexpr usize ObjectOneOverride = 1;
constexpr usize ObjectTwoOverrides = 2;
constexpr usize ObjectThreeOverrides = 3;

template <class T>
SoftObjectRef<T> SoftRefTo(Allocator& allocator, uint64 low,
                           StringView path = StringView()) noexcept {
    SoftObjectRef<T> reference(allocator);
    Need(reference.TryAssign(asset_test::FixedId(low), path).IsOk(), "reference was not set");
    return reference;
}

SharedPtr<const PlumeSystemRuntimeData> ObjectData(ObjectScene& scene) noexcept {
    auto made = scene.Make();
    Need(static_cast<bool>(made), "object runtime data was not made");
    return SharedPtr<const PlumeSystemRuntimeData>(Move(made.Value()));
}

// 인스턴스 저장소의 객체 값이다(인스턴스가 없으면 빈 handle).
ObjectHandle StoreObject(EffectFixture& fixture, ObjectHandle component, StringView name) noexcept {
    PlumeSystemInstance* instance = fixture.InstanceOf(component);
    Need(instance != nullptr, "effect instance is missing");
    auto object = instance->Users().GetObject(name);
    Need(static_cast<bool>(object), "store object was not read");
    return object.Value();
}

// 리플렉션 경로에 bool을 쓴다(Details·undo와 같은 길 — Apply가 slot을 다시 맞춘다).
void WriteStatic(EffectFixture& fixture, ObjectHandle component, const char* path) noexcept {
    FieldValue value(fixture.allocator);
    value.kind = ValueKind::Bool;
    value.boolean = false;
    Need(fixture.WritePath(component, path, value).IsOk(), "reflection write failed");
}

// override 목록을 항목 하나(이름·타입만 — 값 byte·참조 없음)로 바꾼다(리플렉션으로 어긋난 상태 —
// AssignParameterOverrides의 Apply가 slot을 다시 맞춘다).
void AssignBareOverride(EffectFixture& fixture, EffectComponent& effect, StringView name,
                        PlumeTypeId type) noexcept {
    Array<PlumeStoredParameter> overrides(fixture.allocator);
    auto added = overrides.TryEmplaceBack(fixture.allocator);
    auto internedName = fixture.names.TryIntern(name);
    auto internedType = fixture.names.TryIntern(PlumeTypeRegistry::Name(type));
    Need(added && internedName && internedType, "bare override was not added");
    added.Value()->name = internedName.Value();
    added.Value()->type = internedType.Value();
    Need(effect.AssignParameterOverrides(overrides).IsOk(), "overrides were not assigned");
}

// 준비 데이터를 넣어 활성한 컴포넌트다.
ObjectHandle LoadedComponent(EffectFixture& fixture,
                             const SharedPtr<const PlumeSystemRuntimeData>& data) noexcept {
    const ObjectHandle component = fixture.Spawn();
    Need(fixture.Load(component, data), "object system was not loaded");
    Need(fixture.InstanceOf(component) != nullptr, "effect instance was not made");
    return component;
}

// Set 규칙: `User.` 생략, 선언 타입이 다른 SetMaterial(Object·DataPort 선언)·int 선언·없는 이름·
// renderTarget에 참조·하위 객체 경로는 거절하고 Warning이다(override 그대로). SetObject는 Object
// 등급 아무 선언이나 받고 DataPort 선언은 거절하며(User 포트는 UserPortOverride —
// Docs/Design/Plume/ 09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.7절 개정 150) renderTarget은 빈
// 참조만 받는다. Get은 등급이 다르면 TypeMismatch, 없으면 NotFound다.
TEST(EnginePlume_EffectObjectSetRules) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle component = LoadedComponent(fixture, ObjectData(scene));
    Allocator& allocator = fixture.allocator;
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetStaticMesh("Mesh", SoftRefTo<StaticMesh>(allocator, ObjectAssetLowA)));
        CHECK(effect.SetMaterial("Mesh", SoftRefTo<MaterialBase>(allocator, ObjectAssetLowA))
                  .Error() == ErrorCode::TypeMismatch);
        const SoftObjectRef<Object> any = SoftRefTo<Object>(allocator, ObjectAssetLowA);
        CHECK(effect.SetMaterial("Port", SoftRefTo<MaterialBase>(allocator, ObjectAssetLowA))
                  .Error() == ErrorCode::TypeMismatch);
        CHECK(effect.SetObject("State", any).Error() == ErrorCode::TypeMismatch);
        CHECK(effect.SetObject("Port", any).Error() == ErrorCode::TypeMismatch);
        CHECK(effect.SetObject("Missing", any).Error() == ErrorCode::NotFound);
        CHECK(effect.SetObject("Target", any).Error() == ErrorCode::TypeMismatch);
        CHECK(
            effect
                .SetObject("Empty", SoftRefTo<Object>(allocator, ObjectAssetLowA, ObjectInnerPath))
                .Error() == ErrorCode::InvalidArgument);
        CHECK(effect.SetObject("Target", SoftObjectRef<Object>(allocator)));
        CHECK(effect.SetObject("user.empty", any));
        CHECK(effect.ParameterOverrides().Size() == ObjectThreeOverrides);
        CHECK(effect.ParameterOverrideObjects().Size() == ObjectThreeOverrides);
        CHECK(effect.GetObject("Target").Value().IsNull());
        CHECK(effect.GetObject("State").Error() == ErrorCode::TypeMismatch);
        CHECK(effect.GetObject("Port").Error() == ErrorCode::TypeMismatch);
        CHECK(effect.GetObject("Missing").Error() == ErrorCode::NotFound);
    }));
    CHECK(logs.Count(NotSetWarning) == 7);
}

// World 밖 컴포넌트의 객체 Set은 WrongContext다.
TEST(EnginePlume_EffectObjectWrongContext) {
    SystemAllocator allocator;
    EffectComponent standalone(allocator);
    CHECK(standalone.SetObject("Mesh", SoftObjectRef<Object>(allocator)).Error() ==
          ErrorCode::WrongContext);
    CHECK(standalone.ParameterOverrides().IsEmpty());
    CHECK(standalone.ParameterOverrideObjects().IsEmpty());
}

// World 밖 컴포넌트의 SetWorldObject도 WrongContext이고(값을 남기지 않음) GetWorldObject는
// NotFound다 (09.15-Pu8f4ExportPort.ko.md 9.15.11절).
TEST(EnginePlume_EffectWorldObjectWrongContext) {
    SystemAllocator allocator;
    constexpr StringView HandlerName = "Handler";
    EffectComponent standalone(allocator);
    CHECK(standalone.SetWorldObject(HandlerName, ObjectHandle{}).Error() ==
          ErrorCode::WrongContext);
    CHECK(standalone.GetWorldObject(HandlerName).Error() == ErrorCode::NotFound);
}

// 준비 통지 차례: 대기 동안 기본 객체, 다른 에셋 통지(늦은 통지)는 InvalidArgument, 준비되면 저장소
// 값, 같은 이름 다시 넣으면 그 자리를 다시 열고 기본 객체로 돌아가며, 실패 통지는 Warning과 기본
// 객체다. 빈 참조는 바로 객체 없음이고, 다시 활성하면 준비된 override만 들어간다.
TEST(EnginePlume_EffectObjectLoadFlow) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle component = LoadedComponent(fixture, ObjectData(scene));
    Allocator& allocator = fixture.allocator;
    const AssetId assetA = asset_test::FixedId(ObjectAssetLowA);
    const AssetId assetB = asset_test::FixedId(ObjectAssetLowB);
    CHECK(StoreObject(fixture, component, ObjectMeshName) == scene.mesh);
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetStaticMesh("Mesh", SoftRefTo<StaticMesh>(allocator, ObjectAssetLowA)));
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Pending);
        CHECK(effect.GetObject("Mesh").Value() == scene.mesh);
        CHECK(
            effect.ApplyLoadedObject(ObjectFirst, assetB, ObjectLoadedA, ErrorCode::None).Error() ==
            ErrorCode::InvalidArgument);
        CHECK(effect.ApplyLoadedObject(ObjectSecond, assetA, ObjectLoadedA, ErrorCode::None)
                  .Error() == ErrorCode::InvalidArgument);
        REQUIRE(effect.ApplyLoadedObject(ObjectFirst, assetA, ObjectLoadedA, ErrorCode::None));
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Ready);
        CHECK(effect.GetObject("Mesh").Value() == ObjectLoadedA);
        // 이미 끝난 자리의 통지는 늦은 통지다.
        CHECK(
            effect.ApplyLoadedObject(ObjectFirst, assetA, ObjectLoadedA, ErrorCode::None).Error() ==
            ErrorCode::InvalidArgument);
    }));
    CHECK(StoreObject(fixture, component, ObjectMeshName) == ObjectLoadedA);

    // 에디터가 에셋을 저장해 새 판이 왔다. 끝난 자리도 새 객체로 바뀐다.
    const ObjectHandle refreshed = scene.mesh;
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ApplyLoadedObject(ObjectFirst, assetB, refreshed, ErrorCode::None, true)
                  .Error() == ErrorCode::InvalidArgument);
        REQUIRE(effect.ApplyLoadedObject(ObjectFirst, assetA, refreshed, ErrorCode::None, true));
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Ready);
        CHECK(effect.GetObject("Mesh").Value() == refreshed);
    }));
    CHECK(StoreObject(fixture, component, ObjectMeshName) == refreshed);

    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetStaticMesh("Mesh", SoftRefTo<StaticMesh>(allocator, ObjectAssetLowB)));
        CHECK(effect.ParameterOverrideObjects().Size() == 1);
        CHECK(effect.ParameterOverrideObjects()[ObjectFirst].asset == assetB);
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Pending);
    }));
    CHECK(StoreObject(fixture, component, ObjectMeshName) == scene.mesh);

    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(
            effect.ApplyLoadedObject(ObjectFirst, assetB, ObjectHandle{}, ErrorCode::TypeMismatch));
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Failed);
        REQUIRE(effect.SetObject("Empty", SoftObjectRef<Object>(allocator)));
        CHECK(effect.ObjectLoadState(ObjectSecond) == EffectObjectLoad::Ready);
    }));
    CHECK(logs.Count(FailedWarning) == 1);
    CHECK(StoreObject(fixture, component, ObjectMeshName) == scene.mesh);
    CHECK(StoreObject(fixture, component, ObjectEmptyName).IsNull());

    // 다시 만든 인스턴스에도 준비된 빈 참조만 들어가고 실패한 메시는 기본 객체다.
    REQUIRE(fixture.On(component,
                       [&](EffectComponent& effect) noexcept { effect.ReinitializeSystem(); }));
    CHECK(StoreObject(fixture, component, ObjectMeshName) == scene.mesh);
    CHECK(StoreObject(fixture, component, ObjectEmptyName).IsNull());
}

// 준비 전 override 저장: 차례 규칙(k번째 객체 override ↔ k번째 참조), 같은 이름 다시 넣기, 값 ↔
// 객체 바꾸기, resetOverrides가 둘을 비우고 로드 상태를 지움.
TEST(EnginePlume_EffectObjectOverrideStorage) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    Allocator& allocator = fixture.allocator;
    const AssetId assetA = asset_test::FixedId(ObjectAssetLowA);
    const AssetId assetB = asset_test::FixedId(ObjectAssetLowB);
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetObject("First", SoftRefTo<Object>(allocator, ObjectAssetLowA)));
        REQUIRE(effect.SetFloat("Value", 1.0f));
        REQUIRE(effect.SetObject("Second", SoftRefTo<Object>(allocator, ObjectAssetLowB)));
        REQUIRE(effect.ParameterOverrides().Size() == 3);
        REQUIRE(effect.ParameterOverrideObjects().Size() == 2);
        CHECK(effect.ParameterOverrideObjects()[ObjectFirst].asset == assetA);
        CHECK(effect.ParameterOverrideObjects()[ObjectSecond].asset == assetB);
        // 같은 이름은 그 자리를 바꾼다.
        REQUIRE(effect.SetObject("user.first", SoftRefTo<Object>(allocator, ObjectAssetLowB)));
        CHECK(effect.ParameterOverrideObjects().Size() == 2);
        CHECK(effect.ParameterOverrideObjects()[ObjectFirst].asset == assetB);
        // 값 override를 객체로 바꾸면 객체 차례가 밀린다(First·Value·Second).
        REQUIRE(effect.SetObject("Value", SoftRefTo<Object>(allocator, ObjectAssetLowA)));
        REQUIRE(effect.ParameterOverrideObjects().Size() == 3);
        CHECK(effect.ParameterOverrideObjects()[ObjectSecond].asset == assetA);
        // 객체 override를 값으로 바꾸면 그 참조가 빠진다.
        REQUIRE(effect.SetFloat("Value", 2.0f));
        REQUIRE(effect.ParameterOverrideObjects().Size() == 2);
        CHECK(effect.ParameterOverrideObjects()[ObjectSecond].asset == assetB);
        CHECK(effect.ObjectLoadState(ObjectSecond) == EffectObjectLoad::Pending);

        SoftObjectRef<PlumeSystem> other(allocator);
        REQUIRE(other.TryAssign(asset_test::FixedId(ObjectOtherSystemLow), StringView()));
        REQUIRE(effect.SetSystem(other, true));
        CHECK(effect.ParameterOverrides().IsEmpty());
        CHECK(effect.ParameterOverrideObjects().IsEmpty());
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Idle);
    }));
}

// 33번째 객체 override부터는 남기지만 열지 않고 Warning 한 번이다.
TEST(EnginePlume_EffectObjectSlotLimit) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    Allocator& allocator = fixture.allocator;
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        for (uint32 index = 0; index < ObjectOverLimit; ++index) {
            const char name[] = {'O', static_cast<char>('A' + index / ObjectNameLetters),
                                 static_cast<char>('A' + index % ObjectNameLetters)};
            REQUIRE(effect.SetObject(StringView(name, sizeof(name)),
                                     SoftRefTo<Object>(allocator, ObjectAssetLowA)));
        }

        CHECK(effect.ParameterOverrideObjects().Size() == ObjectOverLimit);
        CHECK(effect.ObjectLoadState(ComponentPlumeUserObjectSlotCount - 1) ==
              EffectObjectLoad::Pending);
        CHECK(effect.ObjectLoadState(ComponentPlumeUserObjectSlotCount) ==
              EffectObjectLoad::Skipped);
    }));
    CHECK(logs.Count(LimitWarning) == 1);
}

// 리플렉션으로 남은 DataPort 값·객체 override는 넣지 않고(User 포트는 UserPortOverride — 9.10.7절
// 개정 150) 인스턴스를 만들 때 TypeMismatch Warning 한 번이며 다시 활성한 인스턴스는 만들어진다.
TEST(EnginePlume_EffectObjectPortOverrideUnused) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle component = LoadedComponent(fixture, ObjectData(scene));
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        AssignBareOverride(fixture, effect, ObjectPortName, PlumeTypes::DataPort);
        effect.ReinitializeSystem();
    }));
    CHECK(fixture.InstanceOf(component) != nullptr);
    CHECK(logs.Count(NotAppliedWarning) == 1);
}

// 등록 전 Set은 참조만 남기고(빈 참조는 준비) 등록(OnRegister — World가 등록 표지를 세우기 전)이
// 연다.
TEST(EnginePlume_EffectObjectRequestOnRegister) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    Allocator& allocator = fixture.allocator;
    auto actor = fixture.world->SpawnActorDeferred<EffectFixtureActor>();
    REQUIRE(actor);
    auto added = fixture.world->AddComponent<EffectComponent>(actor.Value());
    REQUIRE(added);
    const ObjectHandle component = added.Value();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetObject("Mesh", SoftRefTo<Object>(allocator, ObjectAssetLowA)));
        REQUIRE(effect.SetObject("Empty", SoftObjectRef<Object>(allocator)));
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Idle);
        CHECK(effect.ObjectLoadState(ObjectSecond) == EffectObjectLoad::Ready);
    }));
    REQUIRE(fixture.world->FinishSpawning(actor.Value()));
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.IsRegistered());
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Pending);
        CHECK(effect.ObjectLoadState(ObjectSecond) == EffectObjectLoad::Ready);
    }));
}

// 같은 참조를 다시 넣거나 값 override만 고치거나(Set·리플렉션 쓰기) 다시 활성해도 준비된 자리는
// 그대로이고 저장소 값도 남는다.
TEST(EnginePlume_EffectObjectSameReferenceKept) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle component = LoadedComponent(fixture, ObjectData(scene));
    Allocator& allocator = fixture.allocator;
    const AssetId assetA = asset_test::FixedId(ObjectAssetLowA);
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetStaticMesh("Mesh", SoftRefTo<StaticMesh>(allocator, ObjectAssetLowA)));
        REQUIRE(effect.ApplyLoadedObject(ObjectFirst, assetA, ObjectLoadedA, ErrorCode::None));
        REQUIRE(effect.SetStaticMesh("Mesh", SoftRefTo<StaticMesh>(allocator, ObjectAssetLowA)));
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Ready);
        REQUIRE(effect.SetInt("State", ObjectStateValue));
        CHECK(effect.ParameterOverrides().Size() == ObjectTwoOverrides);
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Ready);
    }));
    WriteStatic(fixture, component, SecondOverrideStaticPath);
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Ready);
        CHECK(effect.GetObject("Mesh").Value() == ObjectLoadedA);
    }));
    CHECK(StoreObject(fixture, component, ObjectMeshName) == ObjectLoadedA);
    REQUIRE(fixture.On(component,
                       [&](EffectComponent& effect) noexcept { effect.ReinitializeSystem(); }));
    CHECK(StoreObject(fixture, component, ObjectMeshName) == ObjectLoadedA);
}

// 리플렉션 쓰기로 준비된 객체 override의 이름이 바뀌면 옛 매개변수 저장소는 기본 객체로 돌아간다.
// 새 이름(material 선언)에 맞지 않는 staticMesh override는 열지 않고 실패다.
TEST(EnginePlume_EffectObjectRenameReverts) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle component = LoadedComponent(fixture, ObjectData(scene));
    Allocator& allocator = fixture.allocator;
    const AssetId assetA = asset_test::FixedId(ObjectAssetLowA);
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetStaticMesh("Mesh", SoftRefTo<StaticMesh>(allocator, ObjectAssetLowA)));
        REQUIRE(effect.ApplyLoadedObject(ObjectFirst, assetA, ObjectLoadedA, ErrorCode::None));
    }));
    REQUIRE(StoreObject(fixture, component, ObjectMeshName) == ObjectLoadedA);
    auto empty = fixture.names.TryIntern(ObjectEmptyName);
    REQUIRE(empty);
    FieldValue renamed(allocator);
    renamed.kind = ValueKind::Name;
    renamed.name = empty.Value();
    REQUIRE(fixture.WritePath(component, FirstOverrideNamePath, renamed));
    CHECK(StoreObject(fixture, component, ObjectMeshName) == scene.mesh);
    CHECK(StoreObject(fixture, component, ObjectEmptyName).IsNull());
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Failed);
        CHECK(effect.GetObject("Empty").Value().IsNull());
    }));
}

// 객체 override 수와 참조 수가 다르면 새로 어긋날 때 Warning 한 번이고 모자란 참조는 빈 참조다.
// 그 이름에 Set하면 모자란 자리를 채운 뒤 넣는다.
TEST(EnginePlume_EffectObjectCountMismatch) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle component = LoadedComponent(fixture, ObjectData(scene));
    Allocator& allocator = fixture.allocator;
    const AssetId assetA = asset_test::FixedId(ObjectAssetLowA);
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        AssignBareOverride(fixture, effect, ObjectMeshName, PlumeTypes::StaticMesh);
    }));
    WriteStatic(fixture, component, FirstOverrideStaticPath);
    WriteStatic(fixture, component, FirstOverrideStaticPath);
    CHECK(logs.Count(MismatchWarning) == 1);
    CHECK(StoreObject(fixture, component, ObjectMeshName).IsNull());
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Ready);
        REQUIRE(effect.SetStaticMesh("Mesh", SoftRefTo<StaticMesh>(allocator, ObjectAssetLowA)));
        REQUIRE(effect.ParameterOverrideObjects().Size() == ObjectOneOverride);
        CHECK(effect.ParameterOverrideObjects()[ObjectFirst].asset == assetA);
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Pending);
    }));
    CHECK(StoreObject(fixture, component, ObjectMeshName) == scene.mesh);
    CHECK(logs.Count(MismatchWarning) == 1);
}

// 리플렉션으로 들어온 하위 객체 경로 참조는 열지 않고 Warning 뒤 실패다(기본 객체).
TEST(EnginePlume_EffectObjectSubObjectFails) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    EffectFixture fixture;
    REQUIRE(fixture.started);
    ObjectScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle component = LoadedComponent(fixture, ObjectData(scene));
    Allocator& allocator = fixture.allocator;
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetStaticMesh("Mesh", SoftRefTo<StaticMesh>(allocator, ObjectAssetLowA)));
        Array<SoftObjectRef<Object>> references(allocator);
        REQUIRE(references.TryEmplaceBack(allocator));
        REQUIRE(references[ObjectFirst].TryAssign(asset_test::FixedId(ObjectAssetLowA),
                                                  ObjectInnerPath));
        REQUIRE(effect.AssignParameterOverrideObjects(references));
    }));
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ObjectLoadState(ObjectFirst) == EffectObjectLoad::Failed);
    }));
    CHECK(logs.Count(SubObjectWarning) == 1);
    CHECK(StoreObject(fixture, component, ObjectMeshName) == scene.mesh);
}

} // namespace engine_plume_effect_object_tests_file
