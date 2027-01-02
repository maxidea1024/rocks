#include "PlumeArrayPortIssues.h"
#include "PlumeArrayPortNames.h"
#include "PlumeArrayPortRuntime.h"
#include "PlumeArrayPortSignatures.h"
#include "PlumeCurlNoisePortNames.h"
#include "PlumeCurvePortIssues.h"
#include "PlumeCurvePortNames.h"
#include "PlumeEmitterBindingPortIssues.h"
#include "PlumeEmitterPropertiesInstance.h"
#include "PlumeEmitterPropertiesPortNames.h"
#include "PlumeEnginePorts.h"
#include "PlumeExportInstanceData.h"
#include "PlumeExportPortNames.h"
#include "PlumeParticleReadInstance.h"
#include "PlumeParticleReadPortNames.h"
#include "PlumeRendererInfoPortIssues.h"
#include "PlumeRendererInfoPortNames.h"

#include <Base/Compiler.h>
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
#include <Plume/ParticleReadPort.generated.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortRoles.h>
#include <Plume/PlumePortSpecifier.h>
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
                             .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
                             .roles = 0,
                             .flags = PlumePortFunctionFlags::Member,
                             .variadicTypes = {}};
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
                      .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
                      .roles = 0,
                      .flags = PlumePortFunctionFlags::Member,
                      .variadicTypes = {}},
};

// GPU 서술이다(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md 8.28.3절).
// 커브 다섯은 include 하나를 함께 쓴다(Vector4·Color는 같은 HLSL 함수 — 성분 넷).
constexpr StringView CurveGpuInclude = "/Engine/Private/Plume/Ports/PlumeCurvePort.rsh";
constexpr uint16 CurveGpuWords = 4;
constexpr PlumePortGpuFunction CurveGpuFunctions[] = {
    {plume_curve_ports::CurveNames.function, "PlumeCurvePort_Sample1"}};
constexpr PlumePortGpuFunction Vector2GpuFunctions[] = {
    {plume_curve_ports::Vector2Names.function, "PlumeCurvePort_Sample2"}};
constexpr PlumePortGpuFunction VectorGpuFunctions[] = {
    {plume_curve_ports::VectorNames.function, "PlumeCurvePort_Sample3"}};
constexpr PlumePortGpuFunction ColorGpuFunctions[] = {
    {plume_curve_ports::ColorNames.function, "PlumeCurvePort_Sample4"}};
constexpr PlumePortGpuDesc CurveGpu{CurveGpuInclude, CurveGpuWords, CurveGpuFunctions};
constexpr PlumePortGpuDesc Vector2Gpu{CurveGpuInclude, CurveGpuWords, Vector2GpuFunctions};
constexpr PlumePortGpuDesc VectorGpu{CurveGpuInclude, CurveGpuWords, VectorGpuFunctions};
constexpr PlumePortGpuDesc ColorGpu{CurveGpuInclude, CurveGpuWords, ColorGpuFunctions};

constexpr PlumePortGpuFunction CurlNoiseGpuFunctions[] = {
    {plume_curl_noise_port::SampleNoiseField, "PlumeCurlNoisePort_SampleNoiseField"}};
constexpr PlumePortGpuDesc CurlNoiseGpu{"/Engine/Private/Plume/Ports/PlumeCurlNoisePort.rsh", 3,
                                        CurlNoiseGpuFunctions};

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
                             .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
                             .roles = 0,
                             .flags = PlumePortFunctionFlags::Member,
                             .variadicTypes = {}};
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
                               PlumePortFunctionFlags::RequiresSerial,
                      .variadicTypes = {}},
};

// 이미터 속성 GPU 서술이다(08.31.1절 — 읽기 셋, SetFixedBounds는 UE에서도 CPU만).
constexpr PlumePortGpuFunction EmitterPropertiesGpuFunctions[] = {
    {emitter_properties::GetLocalSpace, "PlumeEmitterPropertiesPort_GetLocalSpace"},
    {emitter_properties::GetBounds, "PlumeEmitterPropertiesPort_GetBounds"},
    {emitter_properties::GetFixedBounds, "PlumeEmitterPropertiesPort_GetFixedBounds"},
};
constexpr PlumePortGpuDesc EmitterPropertiesGpu{
    emitter_properties::GpuInclude, emitter_properties::GpuWords, EmitterPropertiesGpuFunctions};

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
                               PlumePortFunctionFlags::SoftDeprecated,
                      .variadicTypes = {}},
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
                               PlumePortFunctionFlags::RequiresExecPin,
                      .variadicTypes = {}},
};

namespace particle_read_names = plume_particle_read_port;

constexpr PlumePortText ParticleReadValidText{"Plume.ParticleReadPort.Valid",
                                              "True if the value was read"};
constexpr PlumePortText ParticleReadValueText{"Plume.ParticleReadPort.Value",
                                              "Attribute value of the particle"};
constexpr PlumePortText ParticleReadIdText{"Plume.ParticleReadPort.ParticleID",
                                           "Persistent ID of the particle to read"};
constexpr PlumePortText ParticleReadIndexText{"Plume.ParticleReadPort.ParticleIndex",
                                              "Index of the particle to read"};

constexpr PlumePortArgument ParticleReadLocalSpaceOutputs[] = {
    {"IsLocalSpace",
     "bool",
     {"Plume.ParticleReadPort.IsLocalSpace", "True if the emitter simulates in local space"},
     {},
     {}},
};

constexpr PlumePortArgument ParticleReadNumSpawnedOutputs[] = {
    {"Num Spawned",
     "int",
     {"Plume.ParticleReadPort.NumSpawned", "Number of particles spawned this frame"},
     {},
     {}},
};

constexpr PlumePortArgument ParticleReadSpawnIndexInputs[] = {
    {"Spawn Index",
     "int",
     {"Plume.ParticleReadPort.SpawnIndex", "Index into the particles spawned this frame"},
     {},
     {}},
};

constexpr PlumePortArgument ParticleReadSpawnedIdOutputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"ID", "id", {"Plume.ParticleReadPort.ID", "Persistent ID of the spawned particle"}, {}, {}},
};

constexpr PlumePortArgument ParticleReadNumParticlesOutputs[] = {
    {"Num Particles",
     "int",
     {"Plume.ParticleReadPort.NumParticles", "Number of particles in the buffer"},
     {},
     {}},
};

constexpr PlumePortArgument ParticleReadIdInputs[] = {
    {"Particle ID", "id", ParticleReadIdText, {}, {}},
};

constexpr PlumePortArgument ParticleReadIndexOutputs[] = {
    {"Index",
     "int",
     {"Plume.ParticleReadPort.Index", "Index of the particle, or -1 if not valid"},
     {},
     {}},
};

constexpr PlumePortArgument ParticleReadIdTableInputs[] = {
    {"ID Table Index",
     "int",
     {"Plume.ParticleReadPort.IDTableIndex", "Index into the ID to index table"},
     {},
     {}},
};

constexpr PlumePortArgument ParticleReadTableOutputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"Particle Index",
     "int",
     {"Plume.ParticleReadPort.TableParticleIndex", "Particle index stored in the ID table"},
     {},
     {}},
};

constexpr PlumePortArgument ParticleReadIndexInputs[] = {
    {"Particle Index", "int", ParticleReadIndexText, {}, {}},
};

constexpr PlumePortArgument ParticleReadIntOutputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"Value", "int", ParticleReadValueText, {}, {}}};
constexpr PlumePortArgument ParticleReadBoolOutputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"Value", "bool", ParticleReadValueText, {}, {}}};
constexpr PlumePortArgument ParticleReadFloatOutputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"Value", "float", ParticleReadValueText, {}, {}}};
constexpr PlumePortArgument ParticleReadVec2Outputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"Value", "vec2", ParticleReadValueText, {}, {}}};
constexpr PlumePortArgument ParticleReadVec3Outputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"Value", "vec3", ParticleReadValueText, {}, {}}};
constexpr PlumePortArgument ParticleReadPositionOutputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"Value", "position", ParticleReadValueText, {}, {}}};
constexpr PlumePortArgument ParticleReadVec4Outputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"Value", "vec4", ParticleReadValueText, {}, {}}};
constexpr PlumePortArgument ParticleReadColorOutputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"Value", "color", ParticleReadValueText, {}, {}}};
constexpr PlumePortArgument ParticleReadQuatOutputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"Value", "quat", ParticleReadValueText, {}, {}}};
constexpr PlumePortArgument ParticleReadIdOutputs[] = {
    {"Valid", "bool", ParticleReadValidText, {}, {}},
    {"Value", "id", ParticleReadValueText, {}, {}}};

// 속성 함수 20개의 specifier다(UE FunctionSpecifiers "Attribute" — 기본 빈 값).
constexpr PlumePortSpecifier ParticleReadAttributeSpecifiers[] = {
    {particle_read_names::AttributeSpecifier, {}},
};

constexpr PlumePortFunction ParticleReadFunction(StringView name,
                                                 Span<const PlumePortArgument> inputs,
                                                 Span<const PlumePortArgument> outputs,
                                                 Span<const PlumePortSpecifier> specifiers,
                                                 PlumePortText description) noexcept {
    return PlumePortFunction{.name = name,
                             .inputs = inputs,
                             .outputs = outputs,
                             .specifiers = specifiers,
                             .description = description,
                             .experimentalMessage = {},
                             .version = particle_read_names::FunctionVersion,
                             .targets = PlumePortTargets::Cpu,
                             .roles = 0,
                             .flags = PlumePortFunctionFlags::Member,
                             .variadicTypes = {}};
}

constexpr PlumePortFunction ParticleReadById(StringView name, Span<const PlumePortArgument> outputs,
                                             PlumePortText description) noexcept {
    return ParticleReadFunction(name, ParticleReadIdInputs, outputs,
                                ParticleReadAttributeSpecifiers, description);
}

constexpr PlumePortFunction ParticleReadByIndex(StringView name,
                                                Span<const PlumePortArgument> outputs,
                                                PlumePortText description) noexcept {
    return ParticleReadFunction(name, ParticleReadIndexInputs, outputs,
                                ParticleReadAttributeSpecifiers, description);
}

// 설명 글은 UE 원문이다(NiagaraDataInterfaceParticleRead.cpp). Get Num Spawned Particles 끝
// 문장만 CPU 실제 동작으로 바꿨다(PUD317 — 9.16.2절). 차례는 UE GetFunctionsInternal 차례다.
constexpr PlumePortFunction ParticleReadFunctions[] = {
    ParticleReadFunction(particle_read_names::GetLocalSpace, {}, ParticleReadLocalSpaceOutputs, {},
                         {"Plume.ParticleReadPort.GetLocalSpace",
                          "Returns if the emitter is using local space or world space."}),
    ParticleReadFunction(particle_read_names::GetNumSpawnedParticles, {},
                         ParticleReadNumSpawnedOutputs, {},
                         {"Plume.ParticleReadPort.GetNumSpawnedParticles",
                          "Returns the current number of spawned particles this frame.  On CPU "
                          "emitters this is the number actually spawned this frame."}),
    ParticleReadFunction(particle_read_names::GetIdAtSpawnIndex, ParticleReadSpawnIndexInputs,
                         ParticleReadSpawnedIdOutputs, {},
                         {"Plume.ParticleReadPort.GetIDAtSpawnIndex",
                          "Returns the Niagara ID for the particle spawned at Index."}),
    ParticleReadFunction(particle_read_names::GetNumParticles, {}, ParticleReadNumParticlesOutputs,
                         {},
                         {"Plume.ParticleReadPort.GetNumParticles",
                          "Returns the current number of particles in the buffer.  Note: When "
                          "reading from self this will be the previous frames data."}),
    ParticleReadFunction(particle_read_names::GetParticleIndex, ParticleReadIdInputs,
                         ParticleReadIndexOutputs, {},
                         {"Plume.ParticleReadPort.GetParticleIndex",
                          "Returns the particle index from the NiagaraID or -1 if not valid."}),
    ParticleReadFunction(particle_read_names::GetParticleIndexFromIdTable,
                         ParticleReadIdTableInputs, ParticleReadTableOutputs, {},
                         {"Plume.ParticleReadPort.GetParticleIndexFromIDTable",
                          "Returns the particle index from the ID table, or -1 if that index or "
                          "particle is not valid.\nThe ID to Index table is guaranteed to give a "
                          "stable particle index over a range should the source emitter only "
                          "ever spawn and not kill particles."}),
    ParticleReadById(particle_read_names::GetIntById, ParticleReadIntOutputs,
                     {"Plume.ParticleReadPort.GetIntByID",
                      "Returns an Int value from a particle by NiagaraID.  Note: When reading "
                      "from self this will be the previous frames data."}),
    ParticleReadById(particle_read_names::GetBoolById, ParticleReadBoolOutputs,
                     {"Plume.ParticleReadPort.GetBoolByID",
                      "Returns a Bool value from a particle by NiagaraID.  Note: When reading "
                      "from self this will be the previous frames data."}),
    ParticleReadById(particle_read_names::GetFloatById, ParticleReadFloatOutputs,
                     {"Plume.ParticleReadPort.GetFloatByID",
                      "Returns a Float value from a particle by NiagaraID.  Note: When reading "
                      "from self this will be the previous frames data."}),
    ParticleReadById(particle_read_names::GetVector2DById, ParticleReadVec2Outputs,
                     {"Plume.ParticleReadPort.GetVector2DByID",
                      "Returns a Vector2 value from a particle by NiagaraID.  Note: When reading "
                      "from self this will be the previous frames data."}),
    ParticleReadById(particle_read_names::GetVectorById, ParticleReadVec3Outputs,
                     {"Plume.ParticleReadPort.GetVectorByID",
                      "Returns a Vector3 value from a particle by NiagaraID.  Note: When reading "
                      "from self this will be the previous frames data."}),
    ParticleReadById(particle_read_names::GetPositionById, ParticleReadPositionOutputs,
                     {"Plume.ParticleReadPort.GetPositionByID",
                      "Returns a Position value from a particle by NiagaraID.  Note: When "
                      "reading from self this will be the previous frames data."}),
    ParticleReadById(particle_read_names::GetVector4ById, ParticleReadVec4Outputs,
                     {"Plume.ParticleReadPort.GetVector4ByID",
                      "Returns a Vector4 value from a particle by NiagaraID.  Note: When reading "
                      "from self this will be the previous frames data."}),
    ParticleReadById(particle_read_names::GetColorById, ParticleReadColorOutputs,
                     {"Plume.ParticleReadPort.GetColorByID",
                      "Returns a Color value from a particle by NiagaraID.  Note: When reading "
                      "from self this will be the previous frames data."}),
    ParticleReadById(particle_read_names::GetQuaternionById, ParticleReadQuatOutputs,
                     {"Plume.ParticleReadPort.GetQuaternionByID",
                      "Returns a Quat value from a particle by NiagaraID.  Note: When reading "
                      "from self this will be the previous frames data."}),
    ParticleReadById(particle_read_names::GetIdById, ParticleReadIdOutputs,
                     {"Plume.ParticleReadPort.GetIDByID",
                      "Returns a NiagaraID value from a particle by NiagaraID.  Note: When "
                      "reading from self this will be the previous frames data."}),
    ParticleReadByIndex(particle_read_names::GetIntByIndex, ParticleReadIntOutputs,
                        {"Plume.ParticleReadPort.GetIntByIndex",
                         "Returns an Int value from a particle by index.  Note: When reading "
                         "from self this will be the previous frames data."}),
    ParticleReadByIndex(particle_read_names::GetBoolByIndex, ParticleReadBoolOutputs,
                        {"Plume.ParticleReadPort.GetBoolByIndex",
                         "Returns a Bool value from a particle by index.  Note: When reading "
                         "from self this will be the previous frames data."}),
    ParticleReadByIndex(particle_read_names::GetFloatByIndex, ParticleReadFloatOutputs,
                        {"Plume.ParticleReadPort.GetFloatByIndex",
                         "Returns a Float value from a particle by index.  Note: When reading "
                         "from self this will be the previous frames data."}),
    ParticleReadByIndex(particle_read_names::GetVector2DByIndex, ParticleReadVec2Outputs,
                        {"Plume.ParticleReadPort.GetVector2DByIndex",
                         "Returns a Vector2 value from a particle by index.  Note: When reading "
                         "from self this will be the previous frames data."}),
    ParticleReadByIndex(particle_read_names::GetVectorByIndex, ParticleReadVec3Outputs,
                        {"Plume.ParticleReadPort.GetVectorByIndex",
                         "Returns a Vector3 value from a particle by index.  Note: When reading "
                         "from self this will be the previous frames data."}),
    ParticleReadByIndex(particle_read_names::GetVector4ByIndex, ParticleReadVec4Outputs,
                        {"Plume.ParticleReadPort.GetVector4ByIndex",
                         "Returns a Vector4 value from a particle by index.  Note: When reading "
                         "from self this will be the previous frames data."}),
    ParticleReadByIndex(particle_read_names::GetPositionByIndex, ParticleReadPositionOutputs,
                        {"Plume.ParticleReadPort.GetPositionByIndex",
                         "Returns a position value from a particle by index.  Note: When reading "
                         "from self this will be the previous frames data."}),
    ParticleReadByIndex(particle_read_names::GetColorByIndex, ParticleReadColorOutputs,
                        {"Plume.ParticleReadPort.GetColorByIndex",
                         "Returns a Color value from a particle by index.  Note: When reading "
                         "from self this will be the previous frames data."}),
    ParticleReadByIndex(particle_read_names::GetQuaternionByIndex, ParticleReadQuatOutputs,
                        {"Plume.ParticleReadPort.GetQuaternionByIndex",
                         "Returns a Quat value from a particle by index.  Note: When reading "
                         "from self this will be the previous frames data."}),
    ParticleReadByIndex(particle_read_names::GetIdByIndex, ParticleReadIdOutputs,
                        {"Plume.ParticleReadPort.GetIDByIndex",
                         "Returns a NiagaraID value from a particle by index.  Note: When reading "
                         "from self this will be the previous frames data."}),
};

static_assert(sizeof(ParticleReadFunctions) / sizeof(ParticleReadFunctions[0]) ==
                  particle_read_names::FunctionCount,
              "the ParticleRead description lists every function");

// ParticleRead 판 올림이다(9.16.2절 — UE UpgradeFunctionCall). 판 0의 "Get Spawned ID At Index"는
// "Get ID At Spawn Index"로 바꾸고, 다른 함수는 판만 올린다(핀·specifier는 그대로).
Result<bool> UpgradeParticleReadCall(StringView function, uint32 from,
                                     PlumePortCallUpgrade& edit) noexcept {
    if (from >= particle_read_names::FunctionVersion) {
        return Result<bool>::Success(false);
    }

    if (function == particle_read_names::LegacyGetSpawnedIdAtIndex) {
        edit.renamedTo = particle_read_names::GetIdAtSpawnIndex;
    }

    return Result<bool>::Success(true);
}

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
                             .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
                             .roles = 0,
                             .flags = PlumePortFunctionFlags::Member,
                             .variadicTypes = {}};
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

// 렌더러 정보 GPU 서술이다(08.29.2절 — HLSL 이름은 PlumeRendererInfoPort_<UE 함수 이름>,
// GetSubUVDetails는 두 class가 같은 함수).
constexpr PlumePortGpuFunction SpriteRendererInfoGpuFunctions[] = {
    {renderer_info::IsValid, "PlumeRendererInfoPort_IsValid"},
    {renderer_info::GetSourceMode, "PlumeRendererInfoPort_GetSourceMode"},
    {renderer_info::GetAlignment, "PlumeRendererInfoPort_GetAlignment"},
    {renderer_info::GetFacingMode, "PlumeRendererInfoPort_GetFacingMode"},
    {renderer_info::GetSubUVDetails, "PlumeRendererInfoPort_GetSubUVDetails"},
};
constexpr PlumePortGpuFunction MeshRendererInfoGpuFunctions[] = {
    {renderer_info::GetNumMeshes, "PlumeRendererInfoPort_GetNumMeshes"},
    {renderer_info::GetMeshLocalBounds, "PlumeRendererInfoPort_GetMeshLocalBounds"},
    {renderer_info::GetSubUVDetails, "PlumeRendererInfoPort_GetSubUVDetails"},
};
constexpr PlumePortGpuDesc SpriteRendererInfoGpu{
    renderer_info::GpuInclude, renderer_info::SpriteGpuWords, SpriteRendererInfoGpuFunctions};
constexpr PlumePortGpuDesc MeshRendererInfoGpu{
    renderer_info::GpuInclude, renderer_info::MeshGpuWords, MeshRendererInfoGpuFunctions};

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
                              .classFlags = classFlags,
                              .issueKinds = {},
                              .collectIssues = nullptr};
}

// GPU 서술을 단다(8.28.1절 — class 대상에 Gpu bit를 더한다).
constexpr PlumePortClassDesc WithGpu(PlumePortClassDesc desc,
                                     const PlumePortGpuDesc& gpu) noexcept {
    desc.targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu;
    desc.gpu = &gpu;
    return desc;
}

// 편집기 문제 종류 테이블과 수집 함수를 단다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.2절 — 편집 데이터가 없는 빌드는 비워 둔다).
template <usize Count>
constexpr PlumePortClassDesc WithIssues(PlumePortClassDesc desc,
                                        const PlumePortIssueKindDesc (&kinds)[Count],
                                        PlumePortIssueFunction collect) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    desc.issueKinds = Span<const PlumePortIssueKindDesc>(kinds, Count);
    desc.collectIssues = collect;
#else
    (void)kinds;
    (void)collect;
#endif
    return desc;
}

#if ROCKS_WITH_EDITOR_DATA
constexpr PlumePortIssueFunction CurveIssues = &detail::CollectCurvePortIssues;
constexpr PlumePortIssueFunction RendererInfoIssues = &detail::CollectRendererInfoPortIssues;
constexpr PlumePortIssueFunction EmitterPropertiesIssues =
    &detail::CollectEmitterPropertiesPortIssues;
constexpr PlumePortIssueFunction ParticleReadIssues = &detail::CollectParticleReadPortIssues;
#else
constexpr PlumePortIssueFunction CurveIssues = nullptr;
constexpr PlumePortIssueFunction RendererInfoIssues = nullptr;
constexpr PlumePortIssueFunction EmitterPropertiesIssues = nullptr;
constexpr PlumePortIssueFunction ParticleReadIssues = nullptr;
#endif

template <class Port>
constexpr PlumePortClassDesc CurveDesc(const CurvePortNames& names,
                                       Span<const PlumePortFunction> functions,
                                       const PlumePortGpuDesc& gpu) noexcept {
    return WithIssues(WithGpu(EngineDesc<Port>(names.memberPin, functions), gpu),
                      detail::CurveIssueKinds, CurveIssues);
}

// 배열 GPU 서술이다(08.30.1절 — 읽기 넷, Get은 원소 성분 수마다 HLSL 함수 하나).
constexpr PlumePortGpuFunction ArrayGpuFunctions1[] = {
    {array_names::Length, "PlumeArrayPort_Length"},
    {array_names::IsValidIndex, "PlumeArrayPort_IsValidIndex"},
    {array_names::LastIndex, "PlumeArrayPort_LastIndex"},
    {array_names::Get, "PlumeArrayPort_Get1"},
};
constexpr PlumePortGpuDesc ArrayGpu1{array_names::GpuInclude, array_names::GpuWords,
                                     ArrayGpuFunctions1};
constexpr PlumePortGpuFunction ArrayGpuFunctions2[] = {
    {array_names::Length, "PlumeArrayPort_Length"},
    {array_names::IsValidIndex, "PlumeArrayPort_IsValidIndex"},
    {array_names::LastIndex, "PlumeArrayPort_LastIndex"},
    {array_names::Get, "PlumeArrayPort_Get2"},
};
constexpr PlumePortGpuDesc ArrayGpu2{array_names::GpuInclude, array_names::GpuWords,
                                     ArrayGpuFunctions2};
constexpr PlumePortGpuFunction ArrayGpuFunctions3[] = {
    {array_names::Length, "PlumeArrayPort_Length"},
    {array_names::IsValidIndex, "PlumeArrayPort_IsValidIndex"},
    {array_names::LastIndex, "PlumeArrayPort_LastIndex"},
    {array_names::Get, "PlumeArrayPort_Get3"},
};
constexpr PlumePortGpuDesc ArrayGpu3{array_names::GpuInclude, array_names::GpuWords,
                                     ArrayGpuFunctions3};
constexpr PlumePortGpuFunction ArrayGpuFunctions4[] = {
    {array_names::Length, "PlumeArrayPort_Length"},
    {array_names::IsValidIndex, "PlumeArrayPort_IsValidIndex"},
    {array_names::LastIndex, "PlumeArrayPort_LastIndex"},
    {array_names::Get, "PlumeArrayPort_Get4"},
};
constexpr PlumePortGpuDesc ArrayGpu4{array_names::GpuInclude, array_names::GpuWords,
                                     ArrayGpuFunctions4};
constexpr PlumePortGpuFunction ArrayGpuFunctions16[] = {
    {array_names::Length, "PlumeArrayPort_Length"},
    {array_names::IsValidIndex, "PlumeArrayPort_IsValidIndex"},
    {array_names::LastIndex, "PlumeArrayPort_LastIndex"},
    {array_names::Get, "PlumeArrayPort_Get16"},
};
constexpr PlumePortGpuDesc ArrayGpu16{array_names::GpuInclude, array_names::GpuWords,
                                      ArrayGpuFunctions16};

// 원소 성분 수 Components의 배열 GPU 서술이다.
template <uint32 Components>
constexpr const PlumePortGpuDesc& ArrayGpuFor() noexcept {
    static_assert(Components == 1 || Components == 2 || Components == 3 || Components == 4 ||
                      Components == 16,
                  "an array element has 1, 2, 3, 4 or 16 components");
    if constexpr (Components == 1) {
        return ArrayGpu1;
    } else if constexpr (Components == 2) {
        return ArrayGpu2;
    } else if constexpr (Components == 3) {
        return ArrayGpu3;
    } else if constexpr (Components == 4) {
        return ArrayGpu4;
    } else {
        return ArrayGpu16;
    }
}

template <class Port>
constexpr PlumePortClassDesc ArrayDesc(Span<const PlumePortFunction> functions) noexcept {
    using Element = typename PlumeArrayPortTraits<Port>::Element;
#if ROCKS_WITH_EDITOR_DATA
    constexpr PlumePortIssueFunction collect = &detail::CollectArrayPortIssues<Port>;
#else
    constexpr PlumePortIssueFunction collect = nullptr;
#endif
    return WithIssues(
        WithGpu(EngineDesc<Port>(array_names::MemberPin, functions, ArrayInstanceSize<Element>(),
                                 RefreshInPlace, &UpgradeArrayCall),
                ArrayGpuFor<detail::PlumeArrayElement<Element>::Components>()),
        detail::ArrayIssueKinds, collect);
}

// 서술과 등록 이름(포트 class 이름 = Plume 타입 이름 — 예약, 9.11.7절)이다.
struct EnginePort {
    PlumePortClassDesc desc;
    StringView type;
};

// 서술 테이블이다(상수 초기화 — 함수 지역 static·초기화 순서 없이 어느 스레드에서도
// 읽는다, 9.11.7절).
constexpr EnginePort EnginePortTable[] = {
    {CurveDesc<CurvePort>(plume_curve_ports::CurveNames, CurveFunctions, CurveGpu),
     plume_curve_ports::CurveNames.type},
    {CurveDesc<Vector2CurvePort>(plume_curve_ports::Vector2Names, Vector2Functions, Vector2Gpu),
     plume_curve_ports::Vector2Names.type},
    {CurveDesc<VectorCurvePort>(plume_curve_ports::VectorNames, VectorFunctions, VectorGpu),
     plume_curve_ports::VectorNames.type},
    {CurveDesc<Vector4CurvePort>(plume_curve_ports::Vector4Names, Vector4Functions, ColorGpu),
     plume_curve_ports::Vector4Names.type},
    {CurveDesc<ColorCurvePort>(plume_curve_ports::ColorNames, ColorFunctions, ColorGpu),
     plume_curve_ports::ColorNames.type},
    {WithGpu(EngineDesc<CurlNoisePort>(plume_curl_noise_port::MemberPin, CurlNoiseFunctions),
             CurlNoiseGpu),
     plume_curl_noise_port::Type},
    {WithIssues(WithGpu(EngineDesc<EmitterPropertiesPort>(
                            emitter_properties::MemberPin, EmitterPropertiesFunctions,
                            static_cast<uint32>(sizeof(PlumeEmitterPropertiesInstance))),
                        EmitterPropertiesGpu),
                detail::EmitterPropertiesIssueKinds, EmitterPropertiesIssues),
     emitter_properties::Type},
    {EngineDesc<ExportPort>(export_port::MemberPin, ExportFunctions,
                            static_cast<uint32>(sizeof(PlumeExportInstanceData)),
                            PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::PostTick |
                                RefreshInPlace,
                            nullptr, PlumePortClassFlags::ReadsOwnerEmitterAttributes),
     export_port::Type},
    {WithIssues(EngineDesc<ParticleReadPort>(particle_read_names::MemberPin, ParticleReadFunctions,
                                             static_cast<uint32>(sizeof(PlumeParticleReadInstance)),
                                             PlumePortRuntimeFlags::None, &UpgradeParticleReadCall,
                                             PlumePortClassFlags::NoUserParameter),
                detail::ParticleReadIssueKinds, ParticleReadIssues),
     particle_read_names::Type},
    {WithIssues(
         WithGpu(EngineDesc<SpriteRendererInfoPort>(
                     renderer_info::SpriteMemberPin, SpriteRendererInfoFunctions, NoInstanceData,
                     RefreshInPlace, nullptr,
                     PlumePortClassFlags::NoUserParameter | PlumePortClassFlags::NoSystemParameter),
                 SpriteRendererInfoGpu),
         detail::SpriteRendererInfoIssueKinds, RendererInfoIssues),
     renderer_info::SpriteType},
    {WithIssues(WithGpu(EngineDesc<MeshRendererInfoPort>(
                            renderer_info::MeshMemberPin, MeshRendererInfoFunctions, NoInstanceData,
                            RefreshInPlace, &UpgradeMeshRendererInfoCall,
                            PlumePortClassFlags::NoUserParameter),
                        MeshRendererInfoGpu),
                detail::MeshRendererInfoIssueKinds, RendererInfoIssues),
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
