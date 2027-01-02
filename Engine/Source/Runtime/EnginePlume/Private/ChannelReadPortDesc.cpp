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
#include <Plume/PlumePortTargets.h>

// ChannelReadPort 서술이다(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.6절 — UE UNiagaraDataInterfaceDataChannelRead::GetFunctionsInternal의 차례·이름·설명 원문).
// 생성 함수(GetNDCSpawnData·SpawnConditional·SpawnDirect·ScaleSpawnCount)는 12.15.7절이 더한다.
namespace rocks {

namespace {

namespace names = channel_port;

constexpr int32 ReadDefaultTrue[] = {1};
constexpr int32 DefaultZero[] = {0};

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
};

// 앞 tick이 읽을 묶음을 정한다. 강제 채널이면 tick 그룹을 묶는다(12.15.8절).
constexpr PlumePortClassDesc ChannelReadDesc{
    .objectType = TypeIdOf<ChannelReadPort>(),
    .memberPinName = names::ReadMemberPin,
    .functions = ChannelReadPortFunctions,
    .targets = PlumePortTargets::Cpu,
    .upgrade = nullptr,
    .instanceDataSize = static_cast<uint32>(sizeof(ChannelReadPortInstanceData)),
    .runtime = PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::TickGroups,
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
