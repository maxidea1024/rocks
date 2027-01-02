#include <PlumeMousePositionSample/MousePositionPortRegistration.h>

#include "MousePositionInstance.h"
#include "MousePositionPortDesc.h"
#include "MousePositionPortNames.h"

#include <Core/Text/StringView.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEngineModulePorts.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortGpuFunction.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortTargets.h>
#include <PlumeMousePositionSample/MousePositionPort.generated.h>

// MousePositionPort 서술과 등록이다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.4절). 대상은 CPU·GPU다(GPU 함수는 PU9g2 — 08.29.3절,
// UE도 둘 다). 설명 글은 UE 원문이다(NiagaraDataInterfaceMousePosition.cpp GetFunctionsInternal).
namespace rocks {

namespace {

namespace mouse_desc = mouse_position_port;

constexpr PlumePortArgument MouseInputArgs[] = {
    {mouse_desc::NormalizedInput, "bool", {}, {}, {}},
};

constexpr PlumePortArgument MouseOutputArgs[] = {
    {mouse_desc::PosXOutput,
     "float",
     {"Plume.MousePositionPort.PosX",
      "Returns the x coordinates in pixels or 0-1 range if normalized"},
     {},
     {}},
    {mouse_desc::PosYOutput,
     "float",
     {"Plume.MousePositionPort.PosY",
      "Returns the y coordinates in pixels or 0-1 range if normalized"},
     {},
     {}},
};

constexpr PlumePortFunction MousePortFunctions[] = {
    PlumePortFunction{.name = mouse_desc::GetMousePosition,
                      .inputs = MouseInputArgs,
                      .outputs = MouseOutputArgs,
                      .specifiers = {},
                      .description = {"Plume.MousePositionPort.GetMousePosition",
                                      "Returns the mouse position in screen space."},
                      .experimentalMessage = {},
                      .version = mouse_desc::FunctionVersion,
                      .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
                      .roles = 0,
                      .flags = PlumePortFunctionFlags::Member,
                      .variadicTypes = {}},
};

constexpr PlumePortGpuFunction MouseGpuFunctions[] = {
    {mouse_desc::GetMousePosition, mouse_desc::GpuGetMousePosition}};
constexpr PlumePortGpuDesc MouseGpu{mouse_desc::GpuInclude, mouse_desc::GpuWords,
                                    MouseGpuFunctions};

// UE는 AllowAnyVariable | AllowParameter로 등록한다(User 매개변수가 될 수 있다 — classFlags 없음).
constexpr PlumePortClassDesc MouseDesc{.objectType = TypeIdOf<MousePositionPort>(),
                                       .memberPinName = mouse_desc::MemberPin,
                                       .functions = MousePortFunctions,
                                       .targets = PlumePortTargets::Cpu | PlumePortTargets::Gpu,
                                       .upgrade = nullptr,
                                       .instanceDataSize =
                                           static_cast<uint32>(sizeof(MousePositionInstance)),
                                       .runtime = PlumePortRuntimeFlags::PreTick,
                                       .classFlags = PlumePortClassFlags::None,
                                       .issueKinds = {},
                                       .collectIssues = nullptr,
                                       .gpu = &MouseGpu};

} // namespace

const PlumePortClassDesc& MousePositionPortDesc() noexcept {
    return MouseDesc;
}

Result<PlumeTypeId> RegisterPlumeMousePositionPort() noexcept {
    return RegisterPlumeEngineModulePort<MousePositionPort>(MouseDesc, mouse_desc::Type);
}

} // namespace rocks
