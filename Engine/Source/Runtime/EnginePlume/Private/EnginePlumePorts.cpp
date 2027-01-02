#include "CameraPortInstanceData.h"
#include "CameraPortNames.h"
#include "ChannelPortNames.h"
#include "ChannelReadPortDesc.h"
#include "ChannelWritePortDesc.h"
#include "PlumeChannelSpawnMode.h"
#include "PlumeChannelSpawnScaleMode.h"
#include "PlumeConditionalOperator.h"
#include "CollisionQueryPortDesc.h"
#include "CollisionQueryPortNames.h"
#include "DebugDrawPortDesc.h"
#include "DebugDrawPortNames.h"
#include "SkeletalMeshPortDesc.h"
#include "SkeletalMeshPortNames.h"
#include "StaticMeshPortDesc.h"
#include "StaticMeshPortNames.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/CameraPort.generated.h>
#include <EnginePlume/ChannelReadPort.generated.h>
#include <EnginePlume/ChannelWritePort.generated.h>
#include <EnginePlume/CollisionQueryPort.generated.h>
#include <EnginePlume/DebugDrawPort.generated.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <EnginePlume/PlumeSplitScreenType.h>
#include <EnginePlume/SkeletalMeshPort.generated.h>
#include <EnginePlume/StaticMeshPort.generated.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEngineModulePorts.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortTargets.h>
#include <Plume/PlumeTypeRegistry.h>

// EnginePlume 포트 서술과 등록이다(Docs/Design/Plume/09-DataPorts/09.17-Pu8gEngineObjectPorts.ko.md
// 9.17.2절, 09.18-Pu8g1CameraPort.ko.md 9.18.1·9.18.2절, 09.19-Pu8g2DebugDrawPort.ko.md 9.19.1절).
// 대상은 모두 CPU다(GPU 함수는 PU9). Camera 설명 글은 UE 원문이다(NiagaraDataInterfaceCamera.cpp
// GetFunctionsInternal). DebugDraw 서술은 DebugDrawPortDesc.cpp에 있다.
namespace rocks {

namespace {

namespace camera_desc = camera_port;

// 채널 읽기 포트 생성 함수 enum이다(UE 이름·차례 — 12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.7절).
constexpr PlumeEnumValue ChannelSpawnModeValues[] = {
    {"Override", static_cast<int32>(PlumeChannelSpawnMode::Override)},
    {"Accumulate", static_cast<int32>(PlumeChannelSpawnMode::Accumulate)},
    {"None", static_cast<int32>(PlumeChannelSpawnMode::None)},
};

constexpr PlumeEnumValue ChannelSpawnScaleModeValues[] = {
    {"Override", static_cast<int32>(PlumeChannelSpawnScaleMode::Override)},
    {"Scale", static_cast<int32>(PlumeChannelSpawnScaleMode::Scale)},
};

constexpr PlumeEnumValue ConditionalOperatorValues[] = {
    {"Equals", static_cast<int32>(PlumeConditionalOperator::Equals)},
    {"NotEqual", static_cast<int32>(PlumeConditionalOperator::NotEqual)},
    {"LessThan", static_cast<int32>(PlumeConditionalOperator::LessThan)},
    {"LessThanOrEqual", static_cast<int32>(PlumeConditionalOperator::LessThanOrEqual)},
    {"GreaterThan", static_cast<int32>(PlumeConditionalOperator::GreaterThan)},
    {"GreaterThanOrEqual", static_cast<int32>(PlumeConditionalOperator::GreaterThanOrEqual)},
};

constexpr PlumeEnumValue CameraSplitScreenValues[] = {
    {"None", static_cast<int32>(PlumeSplitScreenType::None)},
    {"TwoPlayerHorizontal", static_cast<int32>(PlumeSplitScreenType::TwoPlayerHorizontal)},
    {"TwoPlayerVertical", static_cast<int32>(PlumeSplitScreenType::TwoPlayerVertical)},
    {"ThreePlayerFavorTop", static_cast<int32>(PlumeSplitScreenType::ThreePlayerFavorTop)},
    {"ThreePlayerFavorBottom", static_cast<int32>(PlumeSplitScreenType::ThreePlayerFavorBottom)},
    {"ThreePlayerVertical", static_cast<int32>(PlumeSplitScreenType::ThreePlayerVertical)},
    {"ThreePlayerHorizontal", static_cast<int32>(PlumeSplitScreenType::ThreePlayerHorizontal)},
    {"ThreePlayerGrid", static_cast<int32>(PlumeSplitScreenType::ThreePlayerGrid)},
    {"FourPlayerGrid", static_cast<int32>(PlumeSplitScreenType::FourPlayerGrid)},
    {"FourPlayerVertical", static_cast<int32>(PlumeSplitScreenType::FourPlayerVertical)},
    {"FourPlayerHorizontal", static_cast<int32>(PlumeSplitScreenType::FourPlayerHorizontal)},
};

constexpr PlumePortArgument CameraFovOutputArgs[] = {
    {"Field Of View Angle",
     "float",
     {"Plume.CameraPort.FieldOfViewAngle", "Return the camera's field of view in degrees."},
     {},
     {}},
};

constexpr PlumePortArgument CameraPropertyOutputArgs[] = {
    {"Camera Position World",
     "position",
     {"Plume.CameraPort.CameraPositionWorld", "The camera position in world space."},
     {},
     {}},
    {"Forward Vector World",
     "vec3",
     {"Plume.CameraPort.ForwardVectorWorld",
      "The world space direction that the camera is pointing."},
     {},
     {}},
    {"Up Vector World",
     "vec3",
     {"Plume.CameraPort.UpVectorWorld", "The camera's up direction in world space."},
     {},
     {}},
    {"Right Vector World",
     "vec3",
     {"Plume.CameraPort.RightVectorWorld", "The camera's right direction in world space."},
     {},
     {}},
    {"Viewport Size",
     "vec2",
     {"Plume.CameraPort.ViewportSize", "The viewport size in pixels (width, height)."},
     {},
     {}},
    {"Near Clip Plane",
     "float",
     {"Plume.CameraPort.NearClipPlane", "The near clip plane distance."},
     {},
     {}},
};

constexpr PlumePortArgument CameraQueryInputArgs[] = {
    {"Particle ID", "id", {}, {}, {}},
    {"Max Valid Results",
     "int",
     {"Plume.CameraPort.MaxValidResults",
      "The max number of particles closest to the camera that this function should return true "
      "for.\nFor example, if there are 30 particles and Max Valid Results is set to 10, then this "
      "functions returns true for the 10 closest particles."},
     {},
     {}},
};

constexpr PlumePortArgument CameraQueryOutputArgs[] = {
    {"Is Closest",
     "bool",
     {"Plume.CameraPort.IsClosest",
      "Returns true if the given particle ID is one of the closest n particles based on last "
      "frame's calculation."},
     {},
     {}},
};

constexpr PlumePortArgument CameraDistanceInputArgs[] = {
    {"Particle ID", "id", {}, {}, {}},
    {"Particle Position World", "position", {}, {}, {}},
};

constexpr PlumePortArgument CameraSplitOutputArgs[] = {
    {"Current Splitscreen Mode",
     camera_desc::SplitScreenTypeName,
     {"Plume.CameraPort.SplitscreenMode",
      "The splitscreen mode as ESplitScreenType value. A value of 0 means there is no splitscreen "
      "active."},
     {},
     {}},
};

constexpr PlumePortFunction CameraFunction(StringView name, Span<const PlumePortArgument> inputs,
                                           Span<const PlumePortArgument> outputs,
                                           PlumePortText description,
                                           PlumePortFunctionFlags flags) noexcept {
    return PlumePortFunction{.name = name,
                             .inputs = inputs,
                             .outputs = outputs,
                             .specifiers = {},
                             .description = description,
                             .experimentalMessage = {},
                             .version = camera_desc::FunctionVersion,
                             .targets = PlumePortTargets::Cpu,
                             .roles = 0,
                             .flags = flags,
                             .variadicTypes = {}};
}

// UE GetFunctionsInternal 차례에서 CPU 결합이 있는 것만 고른 차례다(9.18.2절).
constexpr PlumePortFunction CameraPortFunctions[] = {
    CameraFunction(camera_desc::GetFieldOfView, {}, CameraFovOutputArgs,
                   {"Plume.CameraPort.GetFieldOfView",
                    "This function returns the field of view angle (in degrees) for the active "
                    "camera. For gpu particles this returns the x axis fov."},
                   PlumePortFunctionFlags::Member),
    CameraFunction(camera_desc::GetCameraProperties, {}, CameraPropertyOutputArgs,
                   {"Plume.CameraPort.GetCameraProperties",
                    "This function returns the position of the currently active camera."},
                   PlumePortFunctionFlags::Member),
    CameraFunction(camera_desc::QueryClosestParticles, CameraQueryInputArgs, CameraQueryOutputArgs,
                   {"Plume.CameraPort.QueryClosestParticles",
                    "This function checks the previously calculated distance of each particle and "
                    "then returns true for the closest particles and false for the other "
                    "ones.\nThis function needs to be paired with CalculateParticleDistancesCPU to "
                    "work correctly."},
                   PlumePortFunctionFlags::Member),
    CameraFunction(camera_desc::CalculateParticleDistances, CameraDistanceInputArgs, {},
                   {"Plume.CameraPort.CalculateParticleDistances",
                    "This function compares the particle position against the camera position and "
                    "stores the result to be queried in the next frame.\nThe results can then be "
                    "queried with QueryClosestParticlesCPU."},
                   PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresExecPin |
                       PlumePortFunctionFlags::RequiresSerial),
    CameraFunction(camera_desc::GetSplitscreenInfo, {}, CameraSplitOutputArgs,
                   {"Plume.CameraPort.GetSplitscreenInfo",
                    "This function returns the currently active splitscreen mode as "
                    "ESplitScreenType value."},
                   PlumePortFunctionFlags::Member),
};

// UE UpgradeFunctionCall(388–434): 판이 최신이 아니면 같은 이름의 최신 서명으로 바꾼다. 다섯 이름은
// 판 6보다 낮으면 참이다(핀은 새 서술로 다시 맞추고 간선은 이름으로 남는다 — 이름은 바꾸지 않는다).
Result<bool> UpgradeCameraCall(StringView function, uint32 from,
                               PlumePortCallUpgrade& edit) noexcept {
    (void)edit;
    if (from >= camera_desc::FunctionVersion) {
        return Result<bool>::Success(false);
    }

    for (const PlumePortFunction& known : CameraPortFunctions) {
        if (known.name == function) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

constexpr PlumePortClassDesc CameraDesc{
    .objectType = TypeIdOf<CameraPort>(),
    .memberPinName = camera_desc::MemberPin,
    .functions = CameraPortFunctions,
    .targets = PlumePortTargets::Cpu,
    .upgrade = &UpgradeCameraCall,
    .instanceDataSize = static_cast<uint32>(sizeof(CameraPortInstanceData)),
    .runtime = PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::TickGroups |
               PlumePortRuntimeFlags::RefreshInPlace,
    .classFlags = PlumePortClassFlags::None,
    .issueKinds = {},
    .collectIssues = nullptr};

} // namespace

Result<void> RegisterEnginePlumePorts() noexcept {
    // 서술 인자 타입이 등록되어 있어야 하므로 enum을 먼저 올린다(9.17.2절 "enum").
    if (auto registered = PlumeTypeRegistry::RegisterEnum(
            camera_desc::SplitScreenTypeName, Span<const PlumeEnumValue>(CameraSplitScreenValues));
        !registered) {
        return Result<void>::Failure(registered.Error());
    }

    if (auto registered = RegisterPlumeEngineModulePort<CameraPort>(CameraDesc, camera_desc::Type);
        !registered) {
        return Result<void>::Failure(registered.Error());
    }

    // 좌표 공간·축 enum(PlumeCoordinateSpace·PlumeOrientationAxis)은 Plume 라이브러리 enum이라 엔진
    // 타입 등록이 먼저 올렸다(9.19.9절).
    if (auto registered = RegisterPlumeEngineModulePort<DebugDrawPort>(DebugDrawPortDesc(),
                                                                       debug_draw_port::Type);
        !registered) {
        return Result<void>::Failure(registered.Error());
    }

    // 인자 struct(PlumeRandInfo·PlumeMeshTriCoordinate)는 Plume 엔진 struct라 먼저 올라
    // 있다(9.20.8절).
    if (auto registered = RegisterPlumeEngineModulePort<StaticMeshPort>(StaticMeshPortDesc(),
                                                                        static_mesh_port::Type);
        !registered) {
        return Result<void>::Failure(registered.Error());
    }

    // 같은 인자 struct를 쓴다(9.21.3절).
    if (auto registered = RegisterPlumeEngineModulePort<SkeletalMeshPort>(SkeletalMeshPortDesc(),
                                                                          skeletal_mesh_port::Type);
        !registered) {
        return Result<void>::Failure(registered.Error());
    }

    // 채널 enum(PlumeCollisionChannel — 9.22.3절)을 서술보다 먼저 올린다.
    if (auto registered = PlumeTypeRegistry::RegisterEnum(collision_query_port::ChannelTypeName,
                                                          CollisionQueryChannelValues());
        !registered) {
        return Result<void>::Failure(registered.Error());
    }

    if (auto registered = RegisterPlumeEngineModulePort<CollisionQueryPort>(
            CollisionQueryPortDesc(), collision_query_port::Type);
        !registered) {
        return Result<void>::Failure(registered.Error());
    }

    // 효과 채널 포트(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
    // 12.15.5–12.15.7절)다. 가변 핀 타입은 내장 타입이다. 생성 함수 enum을 서술보다 먼저 올린다.
    const struct {
        StringView name;
        Span<const PlumeEnumValue> values;
    } channelEnums[] = {
        {channel_port::SpawnModeType, ChannelSpawnModeValues},
        {channel_port::SpawnScaleModeType, ChannelSpawnScaleModeValues},
        {channel_port::ConditionalOperatorType, ConditionalOperatorValues},
    };
    for (const auto& channelEnum : channelEnums) {
        if (auto registered = PlumeTypeRegistry::RegisterEnum(channelEnum.name, channelEnum.values);
            !registered) {
            return Result<void>::Failure(registered.Error());
        }
    }

    if (auto registered = RegisterPlumeEngineModulePort<ChannelWritePort>(ChannelWritePortDesc(),
                                                                          channel_port::WriteType);
        !registered) {
        return Result<void>::Failure(registered.Error());
    }

    if (auto registered = RegisterPlumeEngineModulePort<ChannelReadPort>(ChannelReadPortDesc(),
                                                                         channel_port::ReadType);
        !registered) {
        return Result<void>::Failure(registered.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks
