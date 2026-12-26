#include "PlumeCurlNoisePortNames.h"
#include "PlumeCurvePortNames.h"
#include "PlumeEmitterPropertiesInstance.h"
#include "PlumeEmitterPropertiesPortNames.h"
#include "PlumeEnginePorts.h"

#include <Base/TypeTraits.h>
#include <Core/Text/StringView.h>
#include <Plume/ColorCurvePort.generated.h>
#include <Plume/CurlNoisePort.generated.h>
#include <Plume/CurvePort.generated.h>
#include <Plume/EmitterPropertiesPort.generated.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortRoles.h>
#include <Plume/Vector2CurvePort.generated.h>
#include <Plume/Vector4CurvePort.generated.h>
#include <Plume/VectorCurvePort.generated.h>

// 엔진 포트 서술과 등록이다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.2·
// 9.11.7절, 09.12-Pu8fDataPorts.ko.md 9.12.5절). 대상은 모두 CPU다(GPU는 PU9). 커브 포트 함수는
// 입력 X(float) 하나·출력 Value 하나, flag Member, 판 0이다.
namespace rocks::detail {

namespace {

using plume_curve_ports::CurvePortNames;

constexpr PlumePortArgument SampleInputs[] = {
    {"X", "float", {"Plume.CurvePort.X", "Time at which the curve is sampled"}, {}, {}},
};

constexpr PlumePortText ValueText{"Plume.CurvePort.Value", "Curve value at X"};

constexpr PlumePortArgument FloatOutputs[] = {{"Value", "float", ValueText, {}, {}}};
constexpr PlumePortArgument Vector2Outputs[] = {{"Value", "vec2", ValueText, {}, {}}};
constexpr PlumePortArgument VectorOutputs[] = {{"Value", "vec3", ValueText, {}, {}}};
constexpr PlumePortArgument ColorOutputs[] = {{"Value", "color", ValueText, {}, {}}};

constexpr PlumePortText SampleText{"Plume.CurvePort.Sample", "Samples the curve at X"};

constexpr PlumePortFunction SampleFunction(const CurvePortNames& names,
                                           Span<const PlumePortArgument> outputs) noexcept {
    return PlumePortFunction{.name = names.function,
                             .inputs = SampleInputs,
                             .outputs = outputs,
                             .specifiers = {},
                             .description = SampleText,
                             .experimentalMessage = {},
                             .version = 0,
                             .targets = PlumePortTargets::Cpu,
                             .roles = 0,
                             .flags = PlumePortFunctionFlags::Member};
}

constexpr PlumePortFunction CurveFunctions[] = {
    SampleFunction(plume_curve_ports::CurveNames, FloatOutputs)};
constexpr PlumePortFunction Vector2Functions[] = {
    SampleFunction(plume_curve_ports::Vector2Names, Vector2Outputs)};
constexpr PlumePortFunction VectorFunctions[] = {
    SampleFunction(plume_curve_ports::VectorNames, VectorOutputs)};
constexpr PlumePortFunction Vector4Functions[] = {
    SampleFunction(plume_curve_ports::Vector4Names, ColorOutputs)};
constexpr PlumePortFunction ColorFunctions[] = {
    SampleFunction(plume_curve_ports::ColorNames, ColorOutputs)};

constexpr PlumePortArgument CurlNoiseInputs[] = {
    {"XYZ",
     "vec3",
     {"Plume.CurlNoisePort.XYZ", "Position at which the noise field is sampled"},
     {},
     {}},
};

constexpr PlumePortArgument CurlNoiseOutputs[] = {
    {"Value", "vec3", {"Plume.CurlNoisePort.Value", "Curl of the noise field at XYZ"}, {}, {}},
};

constexpr PlumePortFunction CurlNoiseFunctions[] = {
    PlumePortFunction{.name = plume_curl_noise_port::SampleNoiseField,
                      .inputs = CurlNoiseInputs,
                      .outputs = CurlNoiseOutputs,
                      .specifiers = {},
                      .description = {"Plume.CurlNoisePort.SampleNoiseField",
                                      "Samples the divergence-free curl noise field at XYZ"},
                      .experimentalMessage = {},
                      .version = 0,
                      .targets = PlumePortTargets::Cpu,
                      .roles = 0,
                      .flags = PlumePortFunctionFlags::Member},
};

namespace emitter_properties = plume_emitter_properties_port;

// bool 기본값 참이다(저장 값 표현 0·1 — 포트 등록 규칙 9.7.2절, VM 참으로는 컴파일러가 바꾼다).
constexpr int32 BoolTrueDefault[] = {1};

constexpr PlumePortArgument LocalSpaceOutputs[] = {
    {"IsLocalSpace",
     "bool",
     {"Plume.EmitterPropertiesPort.IsLocalSpace", "True if the emitter simulates in local space"},
     {},
     {}},
};

constexpr PlumePortArgument BoundsOutputs[] = {
    {"Valid",
     "bool",
     {"Plume.EmitterPropertiesPort.Valid", "True if the bounds are valid"},
     {},
     {}},
    {"Local Min",
     "vec3",
     {"Plume.EmitterPropertiesPort.LocalMin", "Local space minimum corner"},
     {},
     {}},
    {"Local Max",
     "vec3",
     {"Plume.EmitterPropertiesPort.LocalMax", "Local space maximum corner"},
     {},
     {}},
};

constexpr PlumePortArgument SetFixedBoundsInputs[] = {
    {"Execute",
     "bool",
     {"Plume.EmitterPropertiesPort.Execute", "Only rows with Execute set write the bounds"},
     {},
     BoolTrueDefault},
    {"Valid",
     "bool",
     {"Plume.EmitterPropertiesPort.SetValid", "False clears the runtime fixed bounds"},
     {},
     BoolTrueDefault},
    {"Local Min",
     "vec3",
     {"Plume.EmitterPropertiesPort.LocalMin", "Local space minimum corner"},
     {},
     {}},
    {"Local Max",
     "vec3",
     {"Plume.EmitterPropertiesPort.LocalMax", "Local space maximum corner"},
     {},
     {}},
};

// UE ModuleUsageBitmask Emitter | System의 단계 bit다(Module·DynamicInput·Function bit는 Plume
// roles가 받지 않아 뺀다 — 9.12.3절).
constexpr uint32 EmitterAndSystemRoles = PlumePortRoleBit(PlumeScriptRole::EmitterSpawn) |
                                         PlumePortRoleBit(PlumeScriptRole::EmitterUpdate) |
                                         PlumePortRoleBit(PlumeScriptRole::SystemSpawn) |
                                         PlumePortRoleBit(PlumeScriptRole::SystemUpdate);

constexpr PlumePortFunction EmitterPropertiesRead(StringView name,
                                                  Span<const PlumePortArgument> outputs,
                                                  PlumePortText description) noexcept {
    return PlumePortFunction{.name = name,
                             .inputs = {},
                             .outputs = outputs,
                             .specifiers = {},
                             .description = description,
                             .experimentalMessage = {},
                             .version = 0,
                             .targets = PlumePortTargets::Cpu,
                             .roles = 0,
                             .flags = PlumePortFunctionFlags::Member};
}

// 설명 글은 UE 원문이다(NiagaraDataInterfaceEmitterProperties.cpp).
constexpr PlumePortFunction EmitterPropertiesFunctions[] = {
    EmitterPropertiesRead(emitter_properties::GetLocalSpace, LocalSpaceOutputs,
                          {"Plume.EmitterPropertiesPort.GetLocalSpace",
                           "Returns if the emitter is using local space or world space."}),
    EmitterPropertiesRead(emitter_properties::GetBounds, BoundsOutputs,
                          {"Plume.EmitterPropertiesPort.GetBounds",
                           "Get local space bounds for the emitter, this is the bounds calculated "
                           "from the last frame, either dynamic or fixed bounds depending on what "
                           "is set."}),
    EmitterPropertiesRead(
        emitter_properties::GetFixedBounds, BoundsOutputs,
        {"Plume.EmitterPropertiesPort.GetFixedBounds",
         "Get the runtime set local space fixed bounds for the emitter.  If Valid "
         "is false then no runtime fixed bounds has been set, the emitter will be "
         "use the asset fixed bounds or dynamically generated bounds."}),
    PlumePortFunction{.name = emitter_properties::SetFixedBounds,
                      .inputs = SetFixedBoundsInputs,
                      .outputs = {},
                      .specifiers = {},
                      .description = {"Plume.EmitterPropertiesPort.SetFixedBounds",
                                      "Set the runtime local space fixed bounds for the emitter, "
                                      "this stomps any fixed bounds set from Blueprint.  If Valid "
                                      "is set to false the emitter will fallback to the asset "
                                      "bounds setup, i.e. fixed / dynamic / programmable."},
                      .experimentalMessage = {},
                      .version = 0,
                      .targets = PlumePortTargets::Cpu,
                      .roles = EmitterAndSystemRoles,
                      .flags = PlumePortFunctionFlags::Member |
                               PlumePortFunctionFlags::RequiresExecPin |
                               PlumePortFunctionFlags::RequiresSerial},
};

// 엔진 포트 class를 컴파일 시간에 검사하고 서술을 만든다(lease 검사 대신 — PUD271).
template <class Port>
constexpr PlumePortClassDesc
EngineDesc(StringView memberPinName, Span<const PlumePortFunction> functions,
           uint32 instanceDataSize = 0,
           PlumePortRuntimeFlags runtime = PlumePortRuntimeFlags::None) noexcept {
    static_assert(IsBaseOfV<PlumeDataPort, Port>, "an engine port derives from PlumeDataPort");
    static_assert(!IsAbstractV<Port>, "an engine port class is concrete");
    return PlumePortClassDesc{.objectType = TypeIdOf<Port>(),
                              .memberPinName = memberPinName,
                              .functions = functions,
                              .targets = PlumePortTargets::Cpu,
                              .upgrade = nullptr,
                              .instanceDataSize = instanceDataSize,
                              .runtime = runtime};
}

template <class Port>
constexpr PlumePortClassDesc CurveDesc(const CurvePortNames& names,
                                       Span<const PlumePortFunction> functions) noexcept {
    return EngineDesc<Port>(names.memberPin, functions);
}

// 서술과 등록 이름(포트 class 이름 = Plume 타입 이름 — 예약, 9.11.7절)이다.
struct EnginePort {
    PlumePortClassDesc desc;
    StringView type;
};

// 서술 테이블이다(상수 초기화 — 함수 지역 static·초기화 순서 없이 어느 스레드에서도
// 읽는다, 9.11.7절).
constexpr EnginePort EnginePortTable[] = {
    {CurveDesc<CurvePort>(plume_curve_ports::CurveNames, CurveFunctions),
     plume_curve_ports::CurveNames.type},
    {CurveDesc<Vector2CurvePort>(plume_curve_ports::Vector2Names, Vector2Functions),
     plume_curve_ports::Vector2Names.type},
    {CurveDesc<VectorCurvePort>(plume_curve_ports::VectorNames, VectorFunctions),
     plume_curve_ports::VectorNames.type},
    {CurveDesc<Vector4CurvePort>(plume_curve_ports::Vector4Names, Vector4Functions),
     plume_curve_ports::Vector4Names.type},
    {CurveDesc<ColorCurvePort>(plume_curve_ports::ColorNames, ColorFunctions),
     plume_curve_ports::ColorNames.type},
    {EngineDesc<CurlNoisePort>(plume_curl_noise_port::MemberPin, CurlNoiseFunctions),
     plume_curl_noise_port::Type},
    {EngineDesc<EmitterPropertiesPort>(emitter_properties::MemberPin, EmitterPropertiesFunctions,
                                       static_cast<uint32>(sizeof(PlumeEmitterPropertiesInstance))),
     emitter_properties::Type},
};

constexpr usize EnginePortCount = sizeof(EnginePortTable) / sizeof(EnginePortTable[0]);

} // namespace

Result<void> RegisterPlumeEnginePorts() noexcept {
    const EnginePort* ports = EnginePortTable;
    for (usize index = 0; index < EnginePortCount; ++index) {
        if (auto registered = RegisterEnginePort(ports[index].desc, ports[index].type);
            !registered) {
            return Result<void>::Failure(registered.Error());
        }
    }

    return Result<void>::Success();
}

bool IsPlumeEnginePortName(StringView name) noexcept {
    const EnginePort* ports = EnginePortTable;
    for (usize index = 0; index < EnginePortCount; ++index) {
        if (EqualsIgnoringAsciiCase(ports[index].type, name)) {
            return true;
        }
    }

    return false;
}

bool IsPlumeEnginePortClass(TypeId objectType) noexcept {
    const EnginePort* ports = EnginePortTable;
    for (usize index = 0; index < EnginePortCount; ++index) {
        if (ports[index].desc.objectType == objectType) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::detail
