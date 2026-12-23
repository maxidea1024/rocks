#pragma once

#include <PlumeTestFixtures/PlumeHandSystem.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/NamePool.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <EnginePlume/PlumeSystemRuntimeInput.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeStoredParameter.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeTypeRegistry.h>

#include <string.h>

// EnginePlume 시험이 같이 쓰는 도우미다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.10·8.22.11절). 손 조립 컴파일 결과(PlumeHandSystem.h)와
// registry 없이 만든 PlumeSystem·이미터 판으로 공유 실행 데이터를 만든다.
namespace rocks::engine_plume_test {

using namespace plume_hand_test;

// 변환 입력 원본이다: 시스템(determinism, User.State·User.EmitterState int 0)과 이미터 판 둘.
struct RuntimeSource {
    explicit RuntimeSource(const HandOptions& handOptions = {}) noexcept
        : options(handOptions), names(TestAllocator()), system(TestAllocator()),
          versionA(TestAllocator()), versionB(TestAllocator()) {
        Need(names.Initialize().IsOk(), "name pool was not initialized");
        system.determinism = true;
        system.randomSeed = SystemSeed;
        AddUserInt("User.State", 0);
        AddUserInt("User.EmitterState", 0);
        if (options.spawnInfo) {
            AddUserInt("User.SpawnCount", 0);
            AddUserInt("User.SpawnGroup", 0);
        }
    }

    // 저장 매개변수 하나를 더한다(type은 PlumeTypeRegistry 이름, value는 값 byte).
    void AddUser(StringView name, StringView type, Span<const uint8> value) noexcept {
        auto added = system.userParameters.TryEmplaceBack(TestAllocator());
        Need(static_cast<bool>(added), "user parameter was not added");
        auto internedName = names.TryIntern(name);
        auto internedType = names.TryIntern(type);
        Need(internedName && internedType, "user parameter names were not interned");
        added.Value()->name = internedName.Value();
        added.Value()->type = internedType.Value();
        Need(static_cast<bool>(added.Value()->value.TryAppend(value)), "user value failed");
    }

    void AddUserInt(StringView name, int32 value) noexcept {
        AddUser(name, PlumeTypeRegistry::Name(PlumeTypes::Int),
                Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)));
    }

    // 손 조립 컴파일 결과다(부를 때마다 새로 만든다 — 변환이 소비한다).
    PlumeCompiledSystemData Compiled() const noexcept {
        PlumeCompiledSystemData data;
        MakeSystem(data, options);
        return data;
    }

    // 변환 입력이다(이미터 판은 컴파일 결과 이미터 수만큼 — A, B).
    PlumeSystemRuntimeInput Input() noexcept {
        versions[0] = &versionA;
        versions[1] = &versionB;
        PlumeSystemRuntimeInput input;
        input.name = "Hand";
        input.system = &system;
        input.emitterVersions =
            Span<const PlumeEmitterVersion* const>(versions, options.secondEmitter ? 2 : 1);
        input.names = &names;
        return input;
    }

    Result<SharedPtr<PlumeSystemRuntimeData>> TryMake() noexcept {
        return MakePlumeSystemRuntimeData(Compiled(), Input(), TestAllocator());
    }

    SharedPtr<const PlumeSystemRuntimeData> Make() noexcept {
        auto made = TryMake();
        Need(static_cast<bool>(made), "Plume runtime data was not made");
        return SharedPtr<const PlumeSystemRuntimeData>(Move(made.Value()));
    }

    HandOptions options;
    NamePool names;
    PlumeSystem system;
    PlumeEmitterVersion versionA;
    PlumeEmitterVersion versionB;
    const PlumeEmitterVersion* versions[2] = {};
};

// 값 byte가 value와 같은가.
template <class T>
inline bool BytesAre(Span<const uint8> bytes, const T& value) noexcept {
    return bytes.Size() == sizeof(T) && memcmp(bytes.Data(), &value, sizeof(T)) == 0;
}

} // namespace rocks::engine_plume_test
