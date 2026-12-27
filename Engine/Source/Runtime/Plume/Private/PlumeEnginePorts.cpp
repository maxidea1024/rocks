#include "PlumeArrayPortNames.h"
#include "PlumeArrayPortRuntime.h"
#include "PlumeArrayPortSignatures.h"
#include "PlumeCurlNoisePortNames.h"
#include "PlumeCurvePortNames.h"
#include "PlumeEmitterPropertiesInstance.h"
#include "PlumeEmitterPropertiesPortNames.h"
#include "PlumeEnginePorts.h"

#include <Base/TypeTraits.h>
#include <Core/Text/StringView.h>
#include <Plume/FloatArrayPort.generated.h>
#include <Plume/Vector2ArrayPort.generated.h>
#include <Plume/VectorArrayPort.generated.h>
#include <Plume/PositionArrayPort.generated.h>
#include <Plume/Vector4ArrayPort.generated.h>
#include <Plume/ColorArrayPort.generated.h>
#include <Plume/QuatArrayPort.generated.h>
#include <Plume/MatrixArrayPort.generated.h>
#include <Plume/Int32ArrayPort.generated.h>
#include <Plume/UInt8ArrayPort.generated.h>
#include <Plume/BoolArrayPort.generated.h>
#include <Plume/IdArrayPort.generated.h>
#include <Plume/ColorCurvePort.generated.h>
#include <Plume/PlumeArrayPortTraits.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortRuntimeFlags.h>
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

// 엔진 포트는 모두 값만 바꾼 override를 그 근원만 다시 만들어 반영한다(PUD290 — 9.13.5절).
constexpr PlumePortRuntimeFlags RefreshInPlace = PlumePortRuntimeFlags::RefreshInPlace;

namespace array_names = plume_array_port;
namespace array_signatures = detail::plume_array_signatures;

// 판 0 배열 함수의 옛 이름과 새 이름이다(UE UpgradeFunctionCall NodeRenames).
struct ArrayRename {
    StringView from;
    StringView to;
};

constexpr ArrayRename ArrayRenames[] = {
    {"GetNum", array_names::Length},
    {"GetValue", array_names::Get},
    {"Reset", array_names::Clear},
    {"SetNum", array_names::Resize},
    {"SetValue", array_names::SetArrayElem},
    {"PushValue", array_names::Add},
    {"PopValue", array_names::RemoveLastElem},
};

// 판 0에 있던 새 이름이다(원자 셋은 판 1에 생겨 뺀다 — 갱신 함수는 class를 모른다, 9.13.4절).
constexpr StringView ArrayCurrentNames[] = {
    array_names::Length,        array_names::IsValidIndex,
    array_names::LastIndex,     array_names::Get,
    array_names::Clear,         array_names::Resize,
    array_names::ResizeAndFill, array_names::SetArrayElem,
    array_names::Add,           array_names::RemoveLastElem,
};

// 배열 포트 열둘의 판 올림이다(9.13.4절 — UE UpgradeFunctionCall). 판 0 노드의 옛 이름은 새
// 이름으로, 새 이름(대소문자 무시)은 정규 철자로 올린다. SkipSet은 새 서명으로 핀을 다시 만들 때
// 생긴다.
Result<bool> UpgradeArrayCall(StringView function, uint32 from,
                              PlumePortCallUpgrade& edit) noexcept {
    if (from >= array_names::FunctionVersion) {
        return Result<bool>::Success(false);
    }

    for (const ArrayRename& rename : ArrayRenames) {
        if (EqualsIgnoringAsciiCase(rename.from, function)) {
            edit.renamedTo = rename.to;
            return Result<bool>::Success(true);
        }
    }

    for (const StringView name : ArrayCurrentNames) {
        if (EqualsIgnoringAsciiCase(name, function)) {
            edit.renamedTo = name == function ? StringView() : name;
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

template <typename Element>
constexpr uint32 ArrayInstanceSize() noexcept {
    static_assert(alignof(detail::PlumeArrayPortInstance<Element>) <= 16,
                  "port instance data is 16 byte aligned");
    return static_cast<uint32>(sizeof(detail::PlumeArrayPortInstance<Element>));
}

// 엔진 포트 class를 컴파일 시간에 검사하고 서술을 만든다(lease 검사 대신 — PUD271).
template <class Port>
constexpr PlumePortClassDesc
EngineDesc(StringView memberPinName, Span<const PlumePortFunction> functions,
           uint32 instanceDataSize = 0, PlumePortRuntimeFlags runtime = RefreshInPlace,
           PlumePortUpgradeFunction upgrade = nullptr) noexcept {
    static_assert(IsBaseOfV<PlumeDataPort, Port>, "an engine port derives from PlumeDataPort");
    static_assert(!IsAbstractV<Port>, "an engine port class is concrete");
    return PlumePortClassDesc{.objectType = TypeIdOf<Port>(),
                              .memberPinName = memberPinName,
                              .functions = functions,
                              .targets = PlumePortTargets::Cpu,
                              .upgrade = upgrade,
                              .instanceDataSize = instanceDataSize,
                              .runtime = runtime};
}

template <class Port>
constexpr PlumePortClassDesc CurveDesc(const CurvePortNames& names,
                                       Span<const PlumePortFunction> functions) noexcept {
    return EngineDesc<Port>(names.memberPin, functions);
}

template <class Port>
constexpr PlumePortClassDesc ArrayDesc(Span<const PlumePortFunction> functions) noexcept {
    using Element = typename PlumeArrayPortTraits<Port>::Element;
    return EngineDesc<Port>(array_names::MemberPin, functions, ArrayInstanceSize<Element>(),
                            RefreshInPlace, &UpgradeArrayCall);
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
    {ArrayDesc<FloatArrayPort>(
         array_signatures::ArraySignatures<array_signatures::FloatValue>::Functions()),
     array_names::FloatType},
    {ArrayDesc<Vector2ArrayPort>(
         array_signatures::ArraySignatures<array_signatures::Vector2Value>::Functions()),
     array_names::Vector2Type},
    {ArrayDesc<VectorArrayPort>(
         array_signatures::ArraySignatures<array_signatures::VectorValue>::Functions()),
     array_names::VectorType},
    {ArrayDesc<PositionArrayPort>(
         array_signatures::ArraySignatures<array_signatures::PositionValue>::Functions()),
     array_names::PositionType},
    {ArrayDesc<Vector4ArrayPort>(
         array_signatures::ArraySignatures<array_signatures::Vector4Value>::Functions()),
     array_names::Vector4Type},
    {ArrayDesc<ColorArrayPort>(
         array_signatures::ArraySignatures<array_signatures::ColorValue>::Functions()),
     array_names::ColorType},
    {ArrayDesc<QuatArrayPort>(
         array_signatures::ArraySignatures<array_signatures::QuatValue>::Functions()),
     array_names::QuatType},
    {ArrayDesc<MatrixArrayPort>(
         array_signatures::ArraySignatures<array_signatures::MatrixValue>::Functions()),
     array_names::MatrixType},
    {ArrayDesc<Int32ArrayPort>(array_signatures::Int32Functions), array_names::Int32Type},
    {ArrayDesc<UInt8ArrayPort>(
         array_signatures::ArraySignatures<array_signatures::IntValue>::Functions()),
     array_names::UInt8Type},
    {ArrayDesc<BoolArrayPort>(
         array_signatures::ArraySignatures<array_signatures::BoolValue>::Functions()),
     array_names::BoolType},
    {ArrayDesc<IdArrayPort>(
         array_signatures::ArraySignatures<array_signatures::IdValue>::Functions()),
     array_names::IdType},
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
