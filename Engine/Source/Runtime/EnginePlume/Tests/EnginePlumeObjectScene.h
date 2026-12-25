#pragma once

#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSystem.generated.h>

#include "EnginePlumeTestSupport.h"

// PU7d3 객체 User 매개변수 시험 장면이다(Docs/Design/Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md
// 10.17.4·10.17.8절): 에셋 Registry 안 시스템 자산이 객체 User 선언을 갖고, 그 자산으로 공유 실행
// 데이터를 만든다(EnginePlumeUserObjectTests.cpp·EnginePlumeEffectObjectTests.cpp).
namespace rocks::engine_plume_test {

inline constexpr uint64 ObjectPackageId = 0x9171;
inline constexpr StringView ObjectMeshName = "User.Mesh";
inline constexpr StringView ObjectEmptyName = "User.Empty";
inline constexpr StringView ObjectPortName = "User.Port";
inline constexpr StringView ObjectTargetName = "User.Target";
inline constexpr StringView ObjectStateName = "User.State";
// 손 조립 User 둘(User.State·User.EmitterState) 뒤 객체 선언 넷이다.
inline constexpr usize ObjectHandUsers = 2;
inline constexpr usize ObjectUserCount = ObjectHandUsers + 4;
// 포트 선언의 객체 원소 차례다(Mesh·Empty 다음).
inline constexpr usize ObjectPortElement = 2;

// 에셋 Registry의 시스템 자산과 그 아래 객체 둘(메시 자리·포트 자리 — 타입은 시험에 상관없다)이다.
// User 선언은 RuntimeSource 것(int 둘)을 옮기고 객체 선언 넷(staticMesh 기본 객체 있음·material·
// dataPort·renderTarget)을 더한다.
struct ObjectScene {
    ObjectScene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk();
        if (!ready) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(ObjectPackageId), PackageKind::Editor);
        if (!made) {
            ready = false;
            return;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        system = asset_test::Make<Asset>(registry, TypeIdOf<PlumeSystem>(), package, "");
        mesh = asset_test::Make<Object>(registry, TypeIdOf<PlumeSpriteRendererProperties>(), system,
                                        "Mesh");
        port = asset_test::Make<Object>(registry, TypeIdOf<PlumeSpriteRendererProperties>(), system,
                                        "Port");
        ready = !system.IsNull() && !mesh.IsNull() && !port.IsNull() && FillUsers();
    }

    bool FillUsers() noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<PlumeSystem>(
            registry, system, [&](PlumeSystem& value) noexcept {
                for (const PlumeStoredParameter& stored : source.system.userParameters) {
                    auto added = value.userParameters.TryEmplaceBack(TestAllocator());
                    if (!added || !added.Value()->value.TryAppend(stored.value.View())) {
                        return false;
                    }

                    added.Value()->name = stored.name;
                    added.Value()->type = stored.type;
                }

                return AddObjectUser(value, ObjectMeshName, PlumeTypes::StaticMesh, mesh) &&
                       AddObjectUser(value, ObjectEmptyName, PlumeTypes::Material,
                                     ObjectHandle{}) &&
                       AddObjectUser(value, ObjectPortName, PlumeTypes::DataPort, ObjectHandle{}) &&
                       AddObjectUser(value, ObjectTargetName, PlumeTypes::RenderTarget,
                                     ObjectHandle{});
            });
    }

    // 저장 선언 하나(값 byte 없음)와 그 차례 객체 원소를 더한다(owner Borrow를 쥔 채 부른다).
    bool AddObjectUser(PlumeSystem& value, StringView name, PlumeTypeId type,
                       ObjectHandle object) noexcept {
        auto added = value.userParameters.TryEmplaceBack(TestAllocator());
        auto internedName = source.names.TryIntern(name);
        auto internedType = source.names.TryIntern(PlumeTypeRegistry::Name(type));
        if (!added || !internedName || !internedType) {
            return false;
        }

        added.Value()->name = internedName.Value();
        added.Value()->type = internedType.Value();
        ObjectRegistry& registry = *env.source;
        return registry
            .AddReference(registry.OwnerAccess(), system, value.userParameterObjects, object)
            .IsOk();
    }

    // 포트 선언 원소(셋째 객체 원소)에 객체를 둔다.
    bool SetPortValue() noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<PlumeSystem>(
            registry, system, [&](PlumeSystem& value) noexcept {
                const usize last = ObjectPortElement;
                return registry
                    .SetReferenceAt(registry.OwnerAccess(), system, value.userParameterObjects,
                                    last, port)
                    .IsOk();
            });
    }

    Result<SharedPtr<PlumeSystemRuntimeData>> Make() noexcept {
        PlumeSystemRuntimeInput input = source.Input();
        input.system = asset_test::Pointer<PlumeSystem>(*env.source, system);
        return MakePlumeSystemRuntimeData(source.Compiled(), input, TestAllocator());
    }

    const PlumeSimUserParameter* Find(const PlumeSystemRuntimeData& data,
                                      StringView name) const noexcept {
        for (const PlumeSimUserParameter& user : data.userParameters) {
            if (user.name == name) {
                return &user;
            }
        }

        return nullptr;
    }

    asset_test::AssetEnv env;
    RuntimeSource source;
    RootRef<Package> packageRoot;
    ObjectHandle package{};
    ObjectHandle system{};
    ObjectHandle mesh{};
    ObjectHandle port{};
    bool ready = false;
};

} // namespace rocks::engine_plume_test
