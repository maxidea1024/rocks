#include "ChannelWritePortDesc.h"

#include "ChannelPortCookCheck.h"
#include "ChannelPortNames.h"
#include "ChannelWritePortInstanceData.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/ChannelWritePort.generated.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortTargets.h>

// ChannelWritePort 서술이다(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.5절 — UE UNiagaraDataInterfaceDataChannelWrite::GetFunctionsInternal의 차례·이름·설명
// 원문). 대상은 CPU다(GPU는 PUO63 뒤).
namespace rocks {

namespace {

namespace names = channel_port;

constexpr int32 WriteDefaultTrue[] = {1};

constexpr PlumePortArgument WriteNumOutputArgs[] = {
    {"Num", "int", {}, {}, {}},
};

constexpr PlumePortArgument WriteInputArgs[] = {
    {"Emit",
     "bool",
     {"Plume.ChannelWritePort.ExecuteWriteFlagTooltip",
      "If true then the write is executed, if false then this call is ignored and no write "
      "occurs."},
     {},
     WriteDefaultTrue},
    {"Index", "int", {}, {}, {}},
};

constexpr PlumePortArgument AppendInputArgs[] = {
    {"Emit",
     "bool",
     {"Plume.ChannelWritePort.ExecuteAppendFlagTooltip",
      "If true then the append is executed, if false then this call is skipped and no append "
      "occurs."},
     {},
     WriteDefaultTrue},
};

constexpr PlumePortArgument SuccessOutputArgs[] = {
    {"Success", "bool", {}, {}, {}},
};

// Write·Append는 인스턴스 데이터를 쓰므로 직렬이다(9.10.5절 — PUD592).
constexpr PlumePortFunctionFlags WriteFlags =
    PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresExecPin |
    PlumePortFunctionFlags::RequiresSerial | PlumePortFunctionFlags::Write |
    PlumePortFunctionFlags::VariadicInputs;

constexpr PlumePortFunction ChannelWritePortFunctions[] = {
    {.name = names::Num,
     .inputs = {},
     .outputs = WriteNumOutputArgs,
     .specifiers = {},
     .description = {"Plume.ChannelWritePort.NumFunctionDescription",
                     "Returns the number of instances allocated for writing into the Data Channel "
                     "from this interface. Writes at an index beyond this will fail."},
     .experimentalMessage = {},
     .version = names::FunctionVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = PlumePortFunctionFlags::Member | PlumePortFunctionFlags::Read,
     .variadicTypes = {}},
    {.name = names::Write,
     .inputs = WriteInputArgs,
     .outputs = SuccessOutputArgs,
     .specifiers = {},
     .description = {"Plume.ChannelWritePort.WriteFunctionDescription",
                     "Writes data into the Data Channel at a specific index.  Values in the "
                     "DataChannel that are not written here are set to their defaults. Returns "
                     "success if the index was valid and data was written into the Data Channel."},
     .experimentalMessage = {},
     .version = names::FunctionVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = WriteFlags,
     .variadicTypes = names::VariadicTypes},
    {.name = names::Append,
     .inputs = AppendInputArgs,
     .outputs = SuccessOutputArgs,
     .specifiers = {},
     .description = {"Plume.ChannelWritePort.AppendFunctionDescription",
                     "Appends a new DataChannel to the end of the DataChannel array and writes the "
                     "specified values. Values in the DataChannel that are not written here are "
                     "set to their defaults. Returns success if an DataChannel was successfully "
                     "pushed."},
     .experimentalMessage = {},
     .version = names::FunctionVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = WriteFlags,
     .variadicTypes = names::VariadicTypes},
};

// 앞 tick이 자리를 잡고 뒤 tick이 채널로 낸다. 강제 채널이면 tick 그룹을 묶는다(12.15.8절).
constexpr PlumePortClassDesc ChannelWriteDesc{
    .objectType = TypeIdOf<ChannelWritePort>(),
    .memberPinName = names::WriteMemberPin,
    .functions = ChannelWritePortFunctions,
    .targets = PlumePortTargets::Cpu,
    .upgrade = nullptr,
    .instanceDataSize = static_cast<uint32>(sizeof(ChannelWritePortInstanceData)),
    .runtime = PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::PostTick |
               PlumePortRuntimeFlags::TickGroups,
    .classFlags = PlumePortClassFlags::None,
    .issueKinds = {},
    .collectIssues = nullptr,
    .gpu = nullptr,
    .cookCheck = &ChannelPortCookCheck};

} // namespace

const PlumePortClassDesc& ChannelWritePortDesc() noexcept {
    return ChannelWriteDesc;
}

} // namespace rocks
