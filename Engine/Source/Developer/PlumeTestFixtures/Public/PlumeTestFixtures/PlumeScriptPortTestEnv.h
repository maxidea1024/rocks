#pragma once

#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortSpecifierValue.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompiledExternal.h>
#include <PlumeCompiler/PlumeCompiledPort.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumePortCallPins.h>
#include <PlumeSchema/PlumePortCalls.h>
#include <PlumeVm/PlumeVmExternal.h>

// PU8b1 포트 컴파일 시험 환경이다(Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md
// 9.8.11절). 시험 포트(PlumeFixturePort·PlumeFixtureOtherPort)를 catalog 등록 전에 넣은 등록표,
// 포트 함수 호출 노드 도움 함수, 컴파일 결과 externals로 묶는 시험 결합 함수(Scale = value × 3,
// Echo·CaseEcho = value, Tagged = Mode마다 다른 상수 vec3, Emit = count를 기록에 더함, MakeCoord·
// ReadCoord = PortRunMakeCoord·PortRunReadCoord)다.
namespace rocks::plume_compiler_test {

// 시험 결합 함수 Scale의 배율이다(서술의 port scale과 상관없는 시험 상수).
inline constexpr float PortRunScaleFactor = 3.0f;
// MakeCoord 결합 값: BaryCoord = (value, 2·value, 3·value), Tri = PortRunCoordTri.
inline constexpr int32 PortRunCoordTri = 7;
// ReadCoord 결합 값: BaryCoord.x + 10·y + 100·z + 1000·Tri(성분마다 다른 무게 — slot 차례 시험).
inline constexpr float PortRunCoordWeights[] = {1.0f, 10.0f, 100.0f, 1000.0f};

// Tagged 결합 값이다(Mode=Linear·Cubic).
inline constexpr float PortRunLinear[] = {1.0f, 2.0f, 3.0f};
inline constexpr float PortRunCubic[] = {4.0f, 5.0f, 6.0f};

// 시험 포트를 catalog 등록보다 먼저 넣는다(catalog가 등록 때 핀 타입 표를 만든다 —
// PlumeEnsureFixturePorts 계약). 기반 클래스라 ScriptEnv보다 먼저 만들어진다.
struct PortFixtureStart {
    PortFixtureStart() noexcept : ports(PlumeEnsureFixturePorts()) {
    }

    PlumeFixturePortTypes ports;
};

// 시험 포트가 핀 타입인 단계 스크립트 시험 등록표다.
struct PortScriptEnv : PortFixtureStart, ScriptEnv {
    PortScriptEnv() noexcept : leases(allocator) {
    }

    // name의 글이다(등록표 pool — 시험 비교용, 수명은 env).
    StringView Text(Name name) noexcept {
        auto lease = names.Acquire(name);
        Need(static_cast<bool>(lease), "Plume port test name was not found");
        Need(leases.TryPushBack(Move(lease.Value())).IsOk(), "Plume port test lease failed");
        return leases.Last().View();
    }

    Array<NameLease> leases;
};

struct PortSpecifier {
    StringView key;
    StringView value;
};

// 포트 함수 호출 노드다(핀·입력 기본값은 PlumeMakePortCallPins, 판은 서술 판). 음성 시험용으로
// 저장할 portType·function 글(비면 실제 이름)·판(음수면 서술 판)·script를 바꿀 수 있다.
inline Guid PortCallAs(ScriptDoc& doc, PlumeTypeId portType, StringView function,
                       StringView storedType, StringView storedFunction, AssetId script = AssetId(),
                       int64 version = -1,
                       std::initializer_list<PortSpecifier> specifiers = {}) noexcept {
    const PlumePortFunction* signature = PlumePortRegistry::FindFunction(portType, function);
    Need(signature != nullptr, "Plume port test function is missing");
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern(function);
    properties.script = script;
    properties.function = doc.env.Intern(storedFunction.IsEmpty() ? function : storedFunction);
    properties.portType =
        doc.env.Intern(storedType.IsEmpty() ? PlumeTypeRegistry::Name(portType) : storedType);
    properties.functionVersion = version < 0 ? signature->version : static_cast<uint32>(version);
    for (const PortSpecifier& specifier : specifiers) {
        PlumePortSpecifierValue value;
        value.key = doc.env.Intern(specifier.key);
        value.value = doc.env.Intern(specifier.value);
        Need(properties.specifiers.TryPushBack(value).IsOk(), "Plume port test specifier failed");
    }

    PlumePortCallPins pins(doc.env.allocator);
    Need(PlumeMakePortCallPins(portType, function, doc.env.objects, pins).IsOk(),
         "Plume port test call pins failed");
    properties.inputs = Move(pins.inputs);
    properties.outputs = Move(pins.outputs);
    const Guid id = doc.Add(PlumeNodeKind::Call, properties);
    for (nodegraph::PinValueEntry& entry : pins.inputDefaults) {
        Need(doc.Find(id).inputDefaults.TryPushBack(Move(entry)).IsOk(),
             "Plume port test input default failed");
    }

    return id;
}

inline Guid PortCall(ScriptDoc& doc, PlumeTypeId portType, StringView function,
                     std::initializer_list<PortSpecifier> specifiers = {},
                     int64 version = -1) noexcept {
    return PortCallAs(doc, portType, function, StringView(), StringView(), AssetId(), version,
                      specifiers);
}

// 서술 핀 뒤에 가변 핀 inputs·outputs를 더한 포트 함수 호출 노드다(Docs/Design/Plume/
// 12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.3절).
inline Guid PortCallVariadic(ScriptDoc& doc, PlumeTypeId portType, StringView function,
                             std::initializer_list<ScriptPin> inputs,
                             std::initializer_list<ScriptPin> outputs) noexcept {
    const PlumePortFunction* signature = PlumePortRegistry::FindFunction(portType, function);
    Need(signature != nullptr, "Plume port test function is missing");
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern(function);
    properties.function = doc.env.Intern(function);
    properties.portType = doc.env.Intern(PlumeTypeRegistry::Name(portType));
    properties.functionVersion = signature->version;
    PlumePortCallPins pins(doc.env.allocator);
    Need(PlumeMakePortCallPins(portType, function, doc.env.objects, pins).IsOk(),
         "Plume port test call pins failed");
    properties.inputs = Move(pins.inputs);
    properties.outputs = Move(pins.outputs);
    doc.env.Pins(properties.inputs, inputs);
    doc.env.Pins(properties.outputs, outputs);
    const Guid id = doc.Add(PlumeNodeKind::Call, properties);
    for (nodegraph::PinValueEntry& entry : pins.inputDefaults) {
        Need(doc.Find(id).inputDefaults.TryPushBack(Move(entry)).IsOk(),
             "Plume port test input default failed");
    }

    return id;
}

// 핀 목록을 손으로 준 포트 함수 호출 노드다(핀 대조 음성 시험).
inline Guid PortCallPins(ScriptDoc& doc, PlumeTypeId portType, StringView function,
                         std::initializer_list<ScriptPin> inputs,
                         std::initializer_list<ScriptPin> outputs) noexcept {
    const PlumePortFunction* signature = PlumePortRegistry::FindFunction(portType, function);
    Need(signature != nullptr, "Plume port test function is missing");
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern(function);
    properties.function = doc.env.Intern(function);
    properties.portType = doc.env.Intern(PlumeTypeRegistry::Name(portType));
    properties.functionVersion = signature->version;
    doc.env.Pins(properties.inputs, inputs);
    doc.env.Pins(properties.outputs, outputs);
    return doc.Add(PlumeNodeKind::Call, properties);
}

// 포트 타입 Input 노드다(usage Parameter, 노출 표시 exposed).
inline Guid PortInput(ScriptDoc& doc, StringView name, StringView type = "PlumeFixturePort",
                      bool exposed = true,
                      PlumeInputUsage usage = PlumeInputUsage::Parameter) noexcept {
    PlumeInputNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern(name);
    properties.type = doc.env.Intern(type);
    properties.exposed = exposed;
    properties.usage = usage;
    return doc.Add(PlumeNodeKind::Input, properties);
}

// Emit 결합 함수가 더하는 기록이다.
inline constexpr int32 PortEmitLogCapacity = 8;

struct PortEmitLog {
    int32 total = 0;
    int32 calls = 0;
    // 부른 차례의 0행 count다(앞 PortEmitLogCapacity번).
    int32 counts[PortEmitLogCapacity] = {};
};

inline ErrorCode PortRunScale(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, context.InputFloat(0, row) * PortRunScaleFactor);
    }

    return ErrorCode::None;
}

inline ErrorCode PortRunEcho(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, context.InputFloat(0, row));
    }

    return ErrorCode::None;
}

inline ErrorCode PortRunTagged(const PlumeVmExternalContext& context) noexcept {
    const auto* values = static_cast<const float*>(context.UserData());
    for (int32 row = 0; row < context.RowCount(); ++row) {
        for (uint32 component = 0; component < context.OutputCount(); ++component) {
            context.SetOutputFloat(component, row, values[component]);
        }
    }

    return ErrorCode::None;
}

inline ErrorCode PortRunEmit(const PlumeVmExternalContext& context) noexcept {
    auto* log = static_cast<PortEmitLog*>(context.UserData());
    if (log->calls < PortEmitLogCapacity && context.RowCount() > 0) {
        log->counts[log->calls] = context.InputInt(0, 0);
    }

    ++log->calls;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        log->total += context.InputInt(0, row);
    }

    return ErrorCode::None;
}

// struct PlumeMeshTriCoordinate 출력 slot은 float 먼저(BaryCoord 0–2), int 나중(Tri 3)이다.
inline ErrorCode PortRunMakeCoord(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const float value = context.InputFloat(0, row);
        for (uint32 component = 0; component < 3; ++component) {
            context.SetOutputFloat(component, row, value * static_cast<float>(component + 1));
        }

        context.SetOutputInt(3, row, PortRunCoordTri);
    }

    return ErrorCode::None;
}

inline ErrorCode PortRunReadCoord(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        float sum = static_cast<float>(context.InputInt(3, row)) * PortRunCoordWeights[3];
        for (uint32 component = 0; component < 3; ++component) {
            sum += context.InputFloat(component, row) * PortRunCoordWeights[component];
        }

        context.SetOutputFloat(0, row, sum);
    }

    return ErrorCode::None;
}

// 출력 0 = 그 행 난수 카운터(Counter — UsesRandomCounter 선언이 있어야 한다).
inline ErrorCode PortRunCounter(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, static_cast<float>(context.NextRandomCounter(row)));
    }

    return ErrorCode::None;
}

inline ErrorCode PortRunValue(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputFloat(0, row, PortRunScaleFactor);
    }

    return ErrorCode::None;
}

// 컴파일 결과 externals(선언 번호 차례 — 7.5절 개정)로 시험 결합 표를 만든다.
struct PortBindings {
    PortBindings(PortScriptEnv& environment, const PlumeCompiledScript& compiled) noexcept
        : bound(environment.allocator) {
        for (const PlumeCompiledExternal& external : compiled.externals) {
            const StringView function = environment.Text(external.function);
            PlumeVmBoundExternal entry;
            if (function == "Scale") {
                entry.function = &PortRunScale;
            } else if (function == "Echo" || function == "CaseEcho") {
                entry.function = &PortRunEcho;
            } else if (function == "MakeCoord") {
                entry.function = &PortRunMakeCoord;
            } else if (function == "ReadCoord") {
                entry.function = &PortRunReadCoord;
            } else if (function == "Counter") {
                entry.function = &PortRunCounter;
            } else if (function == "Emit") {
                entry.function = &PortRunEmit;
                entry.userData = &emit;
            } else if (function == "Tagged") {
                bool cubic = false;
                for (const PlumePortSpecifierValue& specifier : external.specifiers) {
                    cubic = cubic || (environment.Text(specifier.key) == "Mode" &&
                                      environment.Text(specifier.value) == "Cubic");
                }

                entry.function = &PortRunTagged;
                entry.userData = const_cast<float*>(cubic ? PortRunCubic : PortRunLinear);
            } else {
                entry.function = &PortRunValue;
            }

            Need(bound.TryPushBack(entry).IsOk(), "Plume port test binding failed");
        }
    }

    Array<PlumeVmBoundExternal> bound;
    PortEmitLog emit;
};

} // namespace rocks::plume_compiler_test
