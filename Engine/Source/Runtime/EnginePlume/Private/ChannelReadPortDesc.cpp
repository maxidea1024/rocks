#include "ChannelReadPortDesc.h"

#include "ChannelPortCookCheck.h"
#include "ChannelPortNames.h"
#include "ChannelReadPortInstanceData.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/ChannelReadPort.generated.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortSpecifier.h>
#include <Plume/PlumePortTargets.h>
#include <Plume/PlumeScriptRole.h>

// ChannelReadPort 서술이다(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.6·12.15.7절 — UE UNiagaraDataInterfaceDataChannelRead::GetFunctionsInternal의 차례·이름·설명
// 원문).
namespace rocks {

namespace {

namespace names = channel_port;

constexpr int32 ReadDefaultTrue[] = {1};
constexpr int32 DefaultZero[] = {0};
constexpr int32 SpawnDefaultOne[] = {1};
constexpr float SpawnDefaultOneFloat[] = {1.0f};
constexpr float SpawnDefaultZeroFloat[] = {0.0f};

constexpr uint32 SpawnRoleBit(PlumeScriptRole role) noexcept {
    return 1u << static_cast<uint32>(role);
}

// UE ENiagaraScriptUsageMask::Emitter | System, Particle이다.
constexpr uint32 SpawnCallRoles =
    SpawnRoleBit(PlumeScriptRole::EmitterSpawn) | SpawnRoleBit(PlumeScriptRole::EmitterUpdate) |
    SpawnRoleBit(PlumeScriptRole::SystemSpawn) | SpawnRoleBit(PlumeScriptRole::SystemUpdate);
constexpr uint32 SpawnDataRoles = SpawnRoleBit(PlumeScriptRole::ParticleSpawn) |
                                  SpawnRoleBit(PlumeScriptRole::ParticleSpawnInterpolated) |
                                  SpawnRoleBit(PlumeScriptRole::ParticleUpdate) |
                                  SpawnRoleBit(PlumeScriptRole::ParticleEvent) |
                                  SpawnRoleBit(PlumeScriptRole::ParticleSimulationStage) |
                                  SpawnRoleBit(PlumeScriptRole::ParticleGpuCompute);

constexpr PlumePortFunctionFlags SpawnCallFlags = PlumePortFunctionFlags::Member |
                                                  PlumePortFunctionFlags::RequiresExecPin |
                                                  PlumePortFunctionFlags::RequiresSerial;

constexpr PlumePortText EmitterIdText{
    "Plume.ChannelReadPort.EmitterIDDesc",
    "ID of the emitter we'd like to spawn into. This can be obtained from Engine.Emitter.ID."};
constexpr PlumePortText SpawnEnableText{
    "Plume.ChannelReadPort.SpawnEnableInputDesc",
    "Enable or disable this function call. If false, this call with have no effect."};
constexpr PlumePortText SpawnModeText{
    "Plume.ChannelReadPort.SpawnCondModeInputDesc",
    "Controls how this function will interact with other calls to spawn functions. Spawn counts "
    "for each NDC can be accumulated or overwritten."};

constexpr PlumePortArgument SpawnDataInputArgs[] = {
    {"Emitter ID", names::EmitterIdType, EmitterIdText, {}, {}},
    {"Spawned Particle Exec Index",
     "int",
     {"Plume.ChannelReadPort.GetNDCSpawnData_InExecIndexDesc",
      "The execution index of the spawned particle."},
     {},
     DefaultZero},
};

constexpr PlumePortArgument SpawnDataOutputArgs[] = {
    {"NDC Index",
     "int",
     {"Plume.ChannelReadPort.GetNDCSpawnData_OutNDCIndexDesc",
      "Index of the NDC item that spawned this particle. Can be used to read the NDC data and "
      "initialize the spawning particle with data from the NDC."},
     {},
     {}},
    {"NDC Spawn Index",
     "int",
     {"Plume.ChannelReadPort.GetNDCSpawnData_OutNDCSpawnIndexDesc",
      "The index of this particle in relation to all the particle spawned by the same NDC item. "
      "Similar to Exec Index but for particles spawned by the same NDC item."},
     {},
     {}},
    {"NDC Spawn Count",
     "int",
     {"Plume.ChannelReadPort.GetNDCSpawnData_OutNDCSpawnCountDesc",
      "The number of particles spawned by the same NDC item."},
     {},
     {}},
};

constexpr PlumePortArgument SpawnConditionalInputArgs[] = {
    {"Enable", "bool", SpawnEnableText, {}, ReadDefaultTrue},
    {"Emitter ID", names::EmitterIdType, EmitterIdText, {}, {}},
    {"Mode", names::SpawnModeType, SpawnModeText, {}, {}},
    {"Operator",
     names::ConditionalOperatorType,
     {"Plume.ChannelReadPort.SpawnCondOpInputDesc",
      "Compare the input against the Data Channel value:\n\n[Input] [Condition] [Data Channel "
      "Value]\n\nFor example:\nSpawn if [100] is [greater than] [Data Channel 'Height' "
      "Variable]"},
     {},
     {}},
    {"Min Spawn Count",
     "int",
     {"Plume.ChannelReadPort.MinSpawnCountInputDesc",
      "Minimum number of particles to spawn for each element in the Data Channel."},
     {},
     SpawnDefaultOne},
    {"Max Spawn Count",
     "int",
     {"Plume.ChannelReadPort.MaxSpawnCountInputDesc",
      "Maximum number of particles to spawn for each element in the Data Channel."},
     {},
     SpawnDefaultOne},
};

constexpr PlumePortArgument SpawnDirectInputArgs[] = {
    {"Enable", "bool", SpawnEnableText, {}, ReadDefaultTrue},
    {"Emitter ID", names::EmitterIdType, EmitterIdText, {}, {}},
    {"Mode", names::SpawnModeType, SpawnModeText, {}, {}},
    {"RandomScaleMin",
     "float",
     {"Plume.ChannelReadPort.SpawnDirectRandomScaleMinInputDesc",
      "Minimum value for an additional random scale applied to each NDC spawn count."},
     SpawnDefaultOneFloat,
     {}},
    {"RandomScaleMax",
     "float",
     {"Plume.ChannelReadPort.SpawnDirectRandomScaleMaxInputDesc",
      "Maximum value for an additional random scale applied to each NDC spawn count."},
     SpawnDefaultOneFloat,
     {}},
    {"ClampMin",
     "int",
     {"Plume.ChannelReadPort.SpawnDirectClampMinInputDesc",
      "Minimum Spawn Count to use after random scale is applied."},
     {},
     DefaultZero},
    {"ClampMax",
     "int",
     {"Plume.ChannelReadPort.SpawnDirectClampMaxInputDesc",
      "Maximum Spawn Count to use after random scale is applied. If < 0, No max clamp is "
      "applied."},
     {},
     SpawnDefaultOne},
};

constexpr PlumePortArgument ScaleSpawnCountInputArgs[] = {
    {"Enable", "bool", SpawnEnableText, {}, ReadDefaultTrue},
    {"Emitter ID", names::EmitterIdType, EmitterIdText, {}, {}},
    {"Mode",
     names::SpawnScaleModeType,
     {"Plume.ChannelReadPort.SpawnScaleModeInputDesc",
      "Control whether to override or combine this scale with previously set scales when calling "
      "this function multiple times."},
     {},
     {}},
    {"RandomScaleMin",
     "float",
     {"Plume.ChannelReadPort.ScaleSpawnCountRandomScaleMinInputDesc",
      "Minimum value for a random additional scale applied to each NDC spawn."},
     SpawnDefaultOneFloat,
     {}},
    {"RandomScaleMax",
     "float",
     {"Plume.ChannelReadPort.ScaleSpawnCountRandomScaleMaxInputDesc",
      "Maximum value for a random additional scale applied to each NDC spawn."},
     SpawnDefaultOneFloat,
     {}},
    {"ClampMin",
     "float",
     {"Plume.ChannelReadPort.ScaleSpawnCountClampMinInputDesc",
      "A minimum value for the scale value. If < 0 then no minimum is applied to the final "
      "scale."},
     SpawnDefaultZeroFloat,
     {}},
    {"ClampMax",
     "float",
     {"Plume.ChannelReadPort.ScaleSpawnCountClampMaxInputDesc",
      "A maximum value for the scale value. If < 0 then no maximum is applied to the final "
      "scale."},
     SpawnDefaultOneFloat,
     {}},
};

// SpawnDirect·ScaleSpawnCount의 specifier다(값은 채널 변수 이름과 Plume 타입 이름).
constexpr PlumePortSpecifier SpawnVarSpecifiers[] = {
    {names::VarNameKey, {}},
    {names::VarTypeKey, {}},
};

constexpr PlumePortText SuccessText{"Plume.ChannelReadPort.ConsumeSuccessOutputDesc",
                                    "True if all reads succeeded."};

constexpr PlumePortArgument ReadNumOutputArgs[] = {
    {"Num", "int", {}, {}, {}},
};

constexpr PlumePortArgument ReadInputArgs[] = {
    {"Index",
     "int",
     {"Plume.ChannelReadPort.ConsumeIndexInputDesc", "The index to read."},
     {},
     DefaultZero},
};

constexpr PlumePortArgument ReadOutputArgs[] = {
    {"Success", "bool", SuccessText, {}, {}},
};

constexpr PlumePortArgument ConsumeInputArgs[] = {
    {"Consume",
     "bool",
     {"Plume.ChannelReadPort.ConsumeInputDesc",
      "True if this instance (particle/emitter etc) should consume data from the Data Channel in "
      "this call."},
     {},
     ReadDefaultTrue},
};

constexpr PlumePortArgument ConsumeOutputArgs[] = {
    {"Success", "bool", SuccessText, {}, {}},
    {"Index",
     "int",
     {"Plume.ChannelReadPort.ConsumeIndexOutputDesc",
      "The index we actually read from. If reading failed this can be -1. This allows subsequent "
      "reads of the Data Channel at this index."},
     {},
     {}},
};

constexpr PlumePortFunction ChannelReadPortFunctions[] = {
    {.name = names::Num,
     .inputs = {},
     .outputs = ReadNumOutputArgs,
     .specifiers = {},
     .description = {"Plume.ChannelReadPort.NumFunctionDescription",
                     "Returns the current number of elements in the Data Channel being read."},
     .experimentalMessage = {},
     .version = names::FunctionVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member | PlumePortFunctionFlags::Read,
     .variadicTypes = {}},
    {.name = names::Read,
     .inputs = ReadInputArgs,
     .outputs = ReadOutputArgs,
     .specifiers = {},
     .description = {"Plume.ChannelReadPort.ReadFunctionDescription",
                     "Reads Data Channel data at a specific index. Any values we read that are not "
                     "in the Data Channel data are set to their default values. Returns success if "
                     "there was a valid Data Channel entry to read from at the given index."},
     .experimentalMessage = {},
     .version = names::FunctionVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member | PlumePortFunctionFlags::Read |
              PlumePortFunctionFlags::VariadicOutputs,
     .variadicTypes = names::VariadicTypes},
    {.name = names::Consume,
     .inputs = ConsumeInputArgs,
     .outputs = ConsumeOutputArgs,
     .specifiers = {},
     .description = {"Plume.ChannelReadPort.ConsumeFunctionDescription",
                     "Consumes an item from the Data Channel and reads the specified values. Any "
                     "values we read that are not in the Data Channel data are set to their "
                     "default values. Returns success if an entry was available to be consumed in "
                     "the Data Channel."},
     .experimentalMessage = {},
     .version = names::FunctionVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresSerial |
              PlumePortFunctionFlags::Read | PlumePortFunctionFlags::VariadicOutputs,
     .variadicTypes = names::VariadicTypes},
    {.name = names::GetNDCSpawnData,
     .inputs = SpawnDataInputArgs,
     .outputs = SpawnDataOutputArgs,
     .specifiers = {},
     .description = {"Plume.ChannelReadPort.GetNDCSpawnInfoFunctionDescription",
                     "Returns data in relation the the NDC item that spawned this particle. Only "
                     "valid for particles spawned from NDC and only on the frame in which they're "
                     "spawned."},
     .experimentalMessage = {},
     .version = names::FunctionVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = SpawnDataRoles,
     .flags = PlumePortFunctionFlags::Member | PlumePortFunctionFlags::Read,
     .variadicTypes = {}},
    {.name = names::SpawnConditional,
     .inputs = SpawnConditionalInputArgs,
     .outputs = {},
     .specifiers = {},
     .description =
         {"Plume.ChannelReadPort.SpawnCustomFunctionDescription",
          "Will Spawn particles into the given Emitter between Min and Max counts for every "
          "element in the Data Channel.\nCan take optional additional parameters as conditions on "
          "spawning. The data passed into the function will be compared against the contents of "
          "each Data Channel element.\nFor example, you could spawn only for NDC items that match "
          "a particular value of an enum.\nFor compound data types that contain multiple "
          "component floats or ints, comparisons are done on a per component basis.\nFor example "
          "if you add a Vector condition parameter it will be compared against each component of "
          "the corresponding Vector in the Data Channel.\nResult = (Param.X == ChannelValue.X) "
          "&& (Param.Y == ChannelValue.Y) && (Param.Z == ChannelValue.Z)"},
     .experimentalMessage = {},
     .version = names::SpawnConditionalVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = SpawnCallRoles,
     .flags = SpawnCallFlags | PlumePortFunctionFlags::VariadicInputs,
     .variadicTypes = names::VariadicTypes},
    {.name = names::SpawnDirect,
     .inputs = SpawnDirectInputArgs,
     .outputs = {},
     .specifiers = SpawnVarSpecifiers,
     .description = {"Plume.ChannelReadPort.SpawnDirectFunctionDescription",
                     "Spawns particles into a given emitter for each entry in the Data Channel. "
                     "Spawn count is determined directly from a value in the Data Channel. "
                     "Additional per NDC item random scale and a clamp is available."},
     .experimentalMessage = {},
     .version = names::FunctionVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = SpawnCallRoles,
     .flags = SpawnCallFlags,
     .variadicTypes = {}},
    {.name = names::ScaleSpawnCount,
     .inputs = ScaleSpawnCountInputArgs,
     .outputs = {},
     .specifiers = SpawnVarSpecifiers,
     .description = {"Plume.ChannelReadPort.ScaleSpawnCountFunctionDescription",
                     "Applies a scaling value for each NDC Item spawn count based on a variable "
                     "in the NDC data. Optional additional random scale and clamp operations to "
                     "the value read from each NDC entry."},
     .experimentalMessage = {},
     .version = names::FunctionVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = SpawnCallRoles,
     .flags = SpawnCallFlags,
     .variadicTypes = {}},
};

// 앞 tick이 읽을 묶음을 정한다. 강제 채널이면 tick 그룹을 묶는다(12.15.8절). 생성 함수가 센 수를
// 이미터 생성 항목으로 낸다(12.15.7절).
constexpr PlumePortClassDesc ChannelReadDesc{
    .objectType = TypeIdOf<ChannelReadPort>(),
    .memberPinName = names::ReadMemberPin,
    .functions = ChannelReadPortFunctions,
    .targets = PlumePortTargets::Cpu,
    .upgrade = nullptr,
    .instanceDataSize = static_cast<uint32>(sizeof(ChannelReadPortInstanceData)),
    .runtime = PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::TickGroups |
               PlumePortRuntimeFlags::SpawnRequests,
    .classFlags = PlumePortClassFlags::None,
    .issueKinds = {},
    .collectIssues = nullptr,
    .gpu = nullptr,
    .cookCheck = &ChannelPortCookCheck};

} // namespace

const PlumePortClassDesc& ChannelReadPortDesc() noexcept {
    return ChannelReadDesc;
}

} // namespace rocks
