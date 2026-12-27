#include "PlumeArrayPortNames.h"
#include "PlumeArrayPortRuntime.h"
#include "PlumeArrayPortSignatures.h"
#include "PlumeCurlNoisePortNames.h"
#include "PlumeCurvePortNames.h"
#include "PlumeEmitterPropertiesInstance.h"
#include "PlumeEmitterPropertiesPortNames.h"
#include "PlumeEnginePorts.h"
#include "PlumeExportInstanceData.h"
#include "PlumeExportPortNames.h"
#include "PlumeRendererInfoPortNames.h"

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
#include <Plume/ExportPort.generated.h>
#include <Plume/MeshRendererInfoPort.generated.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortRoles.h>
#include <Plume/SpriteRendererInfoPort.generated.h>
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

namespace export_port = plume_export_port;

constexpr PlumePortArgument ExportInputs[] = {
    {"Store Data",
     "bool",
     {"Plume.ExportPort.StoreData", "Only rows with Store Data set are exported"},
     {},
     {}},
    {"Position", "vec3", {"Plume.ExportPort.Position", "Particle position"}, {}, {}},
    {"Size", "float", {"Plume.ExportPort.Size", "Particle size"}, {}, {}},
    {"Velocity", "vec3", {"Plume.ExportPort.Velocity", "Particle velocity"}, {}, {}},
};

constexpr PlumePortArgument StoreOutputs[] = {
    {"Success",
     "bool",
     {"Plume.ExportPort.Success", "True if the particle data was stored"},
     {},
     {}},
};

constexpr PlumePortArgument ExportOutputs[] = {
    {"WasExported",
     "bool",
     {"Plume.ExportPort.WasExported", "True if the particle data was stored"},
     {},
     {}},
};

// 두 함수의 설명은 UE에서 같은 key다(ExportDataFunctionDescription — 9.15.1절).
constexpr PlumePortText ExportDataText{
    "Plume.ExportPort.ExportData",
    "This function takes the particle data and stores it to be exported to the registered "
    "callback handler after the simulation has ticked."};

constexpr PlumePortFunction ExportFunctions[] = {
    PlumePortFunction{.name = export_port::StoreParticleData,
                      .inputs = ExportInputs,
                      .outputs = StoreOutputs,
                      .specifiers = {},
                      .description = ExportDataText,
                      .experimentalMessage = {},
                      .version = 0,
                      .targets = PlumePortTargets::Cpu,
                      .roles = 0,
                      .flags = PlumePortFunctionFlags::Member |
                               PlumePortFunctionFlags::RequiresSerial |
                               PlumePortFunctionFlags::SoftDeprecated},
    PlumePortFunction{.name = export_port::ExportParticleData,
                      .inputs = ExportInputs,
                      .outputs = ExportOutputs,
                      .specifiers = {},
                      .description = ExportDataText,
                      .experimentalMessage = {},
                      .version = 0,
                      .targets = PlumePortTargets::Cpu,
                      .roles = 0,
                      .flags = PlumePortFunctionFlags::Member |
                               PlumePortFunctionFlags::RequiresSerial |
                               PlumePortFunctionFlags::RequiresExecPin},
};

namespace renderer_info = plume_renderer_info_port;

constexpr PlumePortText SubUvBlendText{"Plume.RendererInfoPort.BlendEnabled",
                                       "True if sub image blending is enabled on the renderer"};
constexpr PlumePortText SubUvSizeText{"Plume.RendererInfoPort.SubImageSize",
                                      "Sub image columns and rows of the renderer"};

constexpr PlumePortArgument SubUvOutputs[] = {
    {"BlendEnabled", "bool", SubUvBlendText, {}, {}},
    {"SubImageSize", "vec2", SubUvSizeText, {}, {}},
};

constexpr PlumePortArgument SpriteValidOutputs[] = {
    {"IsValid",
     "bool",
     {"Plume.SpriteRendererInfoPort.IsValid", "True if a sprite renderer is selected"},
     {},
     {}},
};

constexpr PlumePortArgument SpriteSourceModeOutputs[] = {
    {"SourceMode",
     PlumeRendererSourceModeTypeName,
     {"Plume.SpriteRendererInfoPort.SourceMode", "Source mode of the sprite renderer"},
     {},
     {}},
};

constexpr PlumePortArgument SpriteAlignmentOutputs[] = {
    {"Alignment",
     PlumeSpriteAlignmentTypeName,
     {"Plume.SpriteRendererInfoPort.Alignment", "Alignment of the sprite renderer"},
     {},
     {}},
};

constexpr PlumePortArgument SpriteFacingOutputs[] = {
    {"FacingMode",
     PlumeSpriteFacingTypeName,
     {"Plume.SpriteRendererInfoPort.FacingMode", "Facing mode of the sprite renderer"},
     {},
     {}},
};

constexpr PlumePortFunction RendererInfoRead(StringView name, Span<const PlumePortArgument> inputs,
                                             Span<const PlumePortArgument> outputs,
                                             PlumePortText description, uint32 version) noexcept {
    return PlumePortFunction{.name = name,
                             .inputs = inputs,
                             .outputs = outputs,
                             .specifiers = {},
                             .description = description,
                             .experimentalMessage = {},
                             .version = version,
                             .targets = PlumePortTargets::Cpu,
                             .roles = 0,
                             .flags = PlumePortFunctionFlags::Member};
}

// 설명 글은 UE에 없어 Rocks가 쓴 영어다(UE 서명에 Description이 없다).
constexpr PlumePortFunction SpriteRendererInfoFunctions[] = {
    RendererInfoRead(renderer_info::IsValid, {}, SpriteValidOutputs,
                     {"Plume.SpriteRendererInfoPort.IsValidFunction",
                      "Returns true if a sprite renderer is selected"},
                     renderer_info::SpriteFunctionVersion),
    RendererInfoRead(renderer_info::GetSourceMode, {}, SpriteSourceModeOutputs,
                     {"Plume.SpriteRendererInfoPort.GetSourceMode",
                      "Returns the source mode of the sprite renderer"},
                     renderer_info::SpriteFunctionVersion),
    RendererInfoRead(renderer_info::GetAlignment, {}, SpriteAlignmentOutputs,
                     {"Plume.SpriteRendererInfoPort.GetAlignment",
                      "Returns the alignment of the sprite renderer"},
                     renderer_info::SpriteFunctionVersion),
    RendererInfoRead(renderer_info::GetFacingMode, {}, SpriteFacingOutputs,
                     {"Plume.SpriteRendererInfoPort.GetFacingMode",
                      "Returns the facing mode of the sprite renderer"},
                     renderer_info::SpriteFunctionVersion),
    RendererInfoRead(renderer_info::GetSubUVDetails, {}, SubUvOutputs,
                     {"Plume.SpriteRendererInfoPort.GetSubUVDetails",
                      "Returns the sub image settings of the sprite renderer"},
                     renderer_info::SpriteFunctionVersion),
};

constexpr PlumePortArgument MeshCountOutputs[] = {
    {"OutNumMeshes",
     "int",
     {"Plume.MeshRendererInfoPort.OutNumMeshes", "Number of meshes on the mesh renderer"},
     {},
     {}},
};

constexpr PlumePortArgument MeshBoundsInputs[] = {
    {"MeshIndex",
     "int",
     {"Plume.MeshRendererInfoPort.MeshIndex", "Mesh index, clamped to the valid range"},
     {},
     {}},
};

constexpr PlumePortArgument MeshBoundsOutputs[] = {
    {"OutMinBounds",
     "vec3",
     {"Plume.MeshRendererInfoPort.OutMinBounds", "Local minimum of the mesh bounds"},
     {},
     {}},
    {"OutMaxBounds",
     "vec3",
     {"Plume.MeshRendererInfoPort.OutMaxBounds", "Local maximum of the mesh bounds"},
     {},
     {}},
    {"OutSize", "vec3", {"Plume.MeshRendererInfoPort.OutSize", "Size of the mesh bounds"}, {}, {}},
};

// GetNumMeshes·GetMeshLocalBounds 설명은 UE 원문이다(NiagaraDataInterfaceMeshRendererInfo.cpp).
constexpr PlumePortFunction MeshRendererInfoFunctions[] = {
    RendererInfoRead(renderer_info::GetNumMeshes, {}, MeshCountOutputs,
                     {"Plume.MeshRendererInfoPort.GetNumMeshes",
                      "Retrieves the number of meshes on the mesh renderer by index, or -1 if the "
                      "index is invalid."},
                     renderer_info::MeshFunctionVersion),
    RendererInfoRead(renderer_info::GetMeshLocalBounds, MeshBoundsInputs, MeshBoundsOutputs,
                     {"Plume.MeshRendererInfoPort.GetMeshLocalBounds",
                      "Retrieves the local bounds of the specified mesh's vertices."},
                     renderer_info::MeshFunctionVersion),
    RendererInfoRead(renderer_info::GetSubUVDetails, {}, SubUvOutputs,
                     {"Plume.MeshRendererInfoPort.GetSubUVDetails",
                      "Returns the sub image settings of the mesh renderer"},
                     renderer_info::MeshFunctionVersion),
};

// mesh 렌더러 정보 포트 판 올림이다(9.14.5절 — UE UpgradeFunctionCall). 세 함수 모두 판 1로 올리고
// 이름은 그대로다. GetMeshLocalBounds의 OutSize 핀은 새 서술로 핀을 다시 맞출 때 생긴다. UE는
// GetMeshLocalBounds일 때만 참을 돌려주지만 거짓이면 노드가 NoUpgrade로 남으므로 셋 모두 참이다.
Result<bool> UpgradeMeshRendererInfoCall(StringView function, uint32 from,
                                         PlumePortCallUpgrade& edit) noexcept {
    (void)edit;
    if (from >= renderer_info::MeshFunctionVersion) {
        return Result<bool>::Success(false);
    }

    const bool known = function == renderer_info::GetNumMeshes ||
                       function == renderer_info::GetMeshLocalBounds ||
                       function == renderer_info::GetSubUVDetails;
    return Result<bool>::Success(known);
}

// 엔진 포트는 모두 값만 바꾼 override를 그 근원만 다시 만들어 반영한다(PUD290 — 9.13.5절).
constexpr PlumePortRuntimeFlags RefreshInPlace = PlumePortRuntimeFlags::RefreshInPlace;
// 인스턴스 데이터가 없는 포트의 instanceDataSize다(렌더러 정보 포트 — 9.14.3절).
constexpr uint32 NoInstanceData = 0;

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
           PlumePortUpgradeFunction upgrade = nullptr,
           PlumePortClassFlags classFlags = PlumePortClassFlags::None) noexcept {
    static_assert(IsBaseOfV<PlumeDataPort, Port>, "an engine port derives from PlumeDataPort");
    static_assert(!IsAbstractV<Port>, "an engine port class is concrete");
    return PlumePortClassDesc{.objectType = TypeIdOf<Port>(),
                              .memberPinName = memberPinName,
                              .functions = functions,
                              .targets = PlumePortTargets::Cpu,
                              .upgrade = upgrade,
                              .instanceDataSize = instanceDataSize,
                              .runtime = runtime,
                              .classFlags = classFlags};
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
    {EngineDesc<ExportPort>(export_port::MemberPin, ExportFunctions,
                            static_cast<uint32>(sizeof(PlumeExportInstanceData)),
                            PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::PostTick |
                                RefreshInPlace,
                            nullptr, PlumePortClassFlags::ReadsOwnerEmitterAttributes),
     export_port::Type},
    {EngineDesc<SpriteRendererInfoPort>(renderer_info::SpriteMemberPin, SpriteRendererInfoFunctions,
                                        NoInstanceData, RefreshInPlace, nullptr,
                                        PlumePortClassFlags::NoUserParameter |
                                            PlumePortClassFlags::NoSystemParameter),
     renderer_info::SpriteType},
    {EngineDesc<MeshRendererInfoPort>(renderer_info::MeshMemberPin, MeshRendererInfoFunctions,
                                      NoInstanceData, RefreshInPlace, &UpgradeMeshRendererInfoCall,
                                      PlumePortClassFlags::NoUserParameter),
     renderer_info::MeshType},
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
