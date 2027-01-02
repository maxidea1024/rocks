#include "CollisionQueryPortDesc.h"

#include "CollisionQueryPortInstanceData.h"
#include "CollisionQueryPortNames.h"

#include <Collision/CollisionTypes.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/CollisionQueryPort.generated.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortCallUpgrade.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortFunctionFlags.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortTargets.h>

// CollisionQueryPort 서술이다(Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md
// 9.22.1–9.22.3절 — UE UNiagaraDataInterfaceCollisionQuery::GetFunctionsInternal의 CPU 함수 차례·
// 이름·설명 원문). 대상은 CPU다(GPU 함수는 PU9).
namespace rocks {

namespace {

namespace collision_names = collision_query_port;

// UE ECollisionChannel 0–63과 같은 값·차례다(8–63은 UE UMETA(Hidden)).
constexpr PlumeEnumValue CollisionChannelValues[] = {
    {"WorldStatic", static_cast<int32>(CollisionChannel::WorldStatic), false},
    {"WorldDynamic", static_cast<int32>(CollisionChannel::WorldDynamic), false},
    {"Pawn", static_cast<int32>(CollisionChannel::Pawn), false},
    {"Visibility", static_cast<int32>(CollisionChannel::Visibility), false},
    {"Camera", static_cast<int32>(CollisionChannel::Camera), false},
    {"PhysicsBody", static_cast<int32>(CollisionChannel::PhysicsBody), false},
    {"Vehicle", static_cast<int32>(CollisionChannel::Vehicle), false},
    {"Destructible", static_cast<int32>(CollisionChannel::Destructible), false},
    {"EngineTraceChannel1", static_cast<int32>(CollisionChannel::EngineTraceChannel1), true},
    {"EngineTraceChannel2", static_cast<int32>(CollisionChannel::EngineTraceChannel2), true},
    {"EngineTraceChannel3", static_cast<int32>(CollisionChannel::EngineTraceChannel3), true},
    {"EngineTraceChannel4", static_cast<int32>(CollisionChannel::EngineTraceChannel4), true},
    {"EngineTraceChannel5", static_cast<int32>(CollisionChannel::EngineTraceChannel5), true},
    {"EngineTraceChannel6", static_cast<int32>(CollisionChannel::EngineTraceChannel6), true},
    {"GameTraceChannel1", static_cast<int32>(CollisionChannel::GameTraceChannel1), true},
    {"GameTraceChannel2", static_cast<int32>(CollisionChannel::GameTraceChannel2), true},
    {"GameTraceChannel3", static_cast<int32>(CollisionChannel::GameTraceChannel3), true},
    {"GameTraceChannel4", static_cast<int32>(CollisionChannel::GameTraceChannel4), true},
    {"GameTraceChannel5", static_cast<int32>(CollisionChannel::GameTraceChannel5), true},
    {"GameTraceChannel6", static_cast<int32>(CollisionChannel::GameTraceChannel6), true},
    {"GameTraceChannel7", static_cast<int32>(CollisionChannel::GameTraceChannel7), true},
    {"GameTraceChannel8", static_cast<int32>(CollisionChannel::GameTraceChannel8), true},
    {"GameTraceChannel9", static_cast<int32>(CollisionChannel::GameTraceChannel9), true},
    {"GameTraceChannel10", static_cast<int32>(CollisionChannel::GameTraceChannel10), true},
    {"GameTraceChannel11", static_cast<int32>(CollisionChannel::GameTraceChannel11), true},
    {"GameTraceChannel12", static_cast<int32>(CollisionChannel::GameTraceChannel12), true},
    {"GameTraceChannel13", static_cast<int32>(CollisionChannel::GameTraceChannel13), true},
    {"GameTraceChannel14", static_cast<int32>(CollisionChannel::GameTraceChannel14), true},
    {"GameTraceChannel15", static_cast<int32>(CollisionChannel::GameTraceChannel15), true},
    {"GameTraceChannel16", static_cast<int32>(CollisionChannel::GameTraceChannel16), true},
    {"GameTraceChannel17", static_cast<int32>(CollisionChannel::GameTraceChannel17), true},
    {"GameTraceChannel18", static_cast<int32>(CollisionChannel::GameTraceChannel18), true},
    {"GameTraceChannel19", static_cast<int32>(CollisionChannel::GameTraceChannel19), true},
    {"GameTraceChannel20", static_cast<int32>(CollisionChannel::GameTraceChannel20), true},
    {"GameTraceChannel21", static_cast<int32>(CollisionChannel::GameTraceChannel21), true},
    {"GameTraceChannel22", static_cast<int32>(CollisionChannel::GameTraceChannel22), true},
    {"GameTraceChannel23", static_cast<int32>(CollisionChannel::GameTraceChannel23), true},
    {"GameTraceChannel24", static_cast<int32>(CollisionChannel::GameTraceChannel24), true},
    {"GameTraceChannel25", static_cast<int32>(CollisionChannel::GameTraceChannel25), true},
    {"GameTraceChannel26", static_cast<int32>(CollisionChannel::GameTraceChannel26), true},
    {"GameTraceChannel27", static_cast<int32>(CollisionChannel::GameTraceChannel27), true},
    {"GameTraceChannel28", static_cast<int32>(CollisionChannel::GameTraceChannel28), true},
    {"GameTraceChannel29", static_cast<int32>(CollisionChannel::GameTraceChannel29), true},
    {"GameTraceChannel30", static_cast<int32>(CollisionChannel::GameTraceChannel30), true},
    {"GameTraceChannel31", static_cast<int32>(CollisionChannel::GameTraceChannel31), true},
    {"GameTraceChannel32", static_cast<int32>(CollisionChannel::GameTraceChannel32), true},
    {"GameTraceChannel33", static_cast<int32>(CollisionChannel::GameTraceChannel33), true},
    {"GameTraceChannel34", static_cast<int32>(CollisionChannel::GameTraceChannel34), true},
    {"GameTraceChannel35", static_cast<int32>(CollisionChannel::GameTraceChannel35), true},
    {"GameTraceChannel36", static_cast<int32>(CollisionChannel::GameTraceChannel36), true},
    {"GameTraceChannel37", static_cast<int32>(CollisionChannel::GameTraceChannel37), true},
    {"GameTraceChannel38", static_cast<int32>(CollisionChannel::GameTraceChannel38), true},
    {"GameTraceChannel39", static_cast<int32>(CollisionChannel::GameTraceChannel39), true},
    {"GameTraceChannel40", static_cast<int32>(CollisionChannel::GameTraceChannel40), true},
    {"GameTraceChannel41", static_cast<int32>(CollisionChannel::GameTraceChannel41), true},
    {"GameTraceChannel42", static_cast<int32>(CollisionChannel::GameTraceChannel42), true},
    {"GameTraceChannel43", static_cast<int32>(CollisionChannel::GameTraceChannel43), true},
    {"GameTraceChannel44", static_cast<int32>(CollisionChannel::GameTraceChannel44), true},
    {"GameTraceChannel45", static_cast<int32>(CollisionChannel::GameTraceChannel45), true},
    {"GameTraceChannel46", static_cast<int32>(CollisionChannel::GameTraceChannel46), true},
    {"GameTraceChannel47", static_cast<int32>(CollisionChannel::GameTraceChannel47), true},
    {"GameTraceChannel48", static_cast<int32>(CollisionChannel::GameTraceChannel48), true},
    {"GameTraceChannel49", static_cast<int32>(CollisionChannel::GameTraceChannel49), true},
    {"GameTraceChannel50", static_cast<int32>(CollisionChannel::GameTraceChannel50), true},
};

static_assert(sizeof(CollisionChannelValues) / sizeof(CollisionChannelValues[0]) ==
                  CollisionChannelCount,
              "every collision channel has a Plume enum value");

// 설명 글은 UE 원문이다(LOCTEXT 원문 그대로 — 9.22.2절).
constexpr PlumePortText TraceStartWorldText{"Plume.CollisionQueryPort.TraceStartWorld",
                                            "Ray starting point in world space"};
constexpr PlumePortText TraceEndWorldText{"Plume.CollisionQueryPort.TraceEndWorld",
                                          "Ray end point in world space"};
constexpr PlumePortText TraceChannelText{
    "Plume.CollisionQueryPort.TraceChannel",
    "The trace channel to collide against. Trace channels can be configured in the project "
    "settings."};
constexpr PlumePortText SkipTraceText{
    "Plume.CollisionQueryPort.SkipTrace",
    "If true then the trace will be skipped completely.\nThis can be used as a performance "
    "optimization, as branch nodes in the graph still execute every path."};
constexpr PlumePortText TraceComplexText{"Plume.CollisionQueryPort.TraceComplex",
                                         "If true then the trace will hit complex collision."};
constexpr PlumePortText CollisionValidText{
    "Plume.CollisionQueryPort.CollisionValid",
    "Returns true if the trace was not skipped and the trace was blocked by some world geometry."};
constexpr PlumePortText IsTraceInsideMeshText{
    "Plume.CollisionQueryPort.IsTraceInsideMesh",
    "If true then the trace started in penetration, i.e. with an initial blocking overlap."};
constexpr PlumePortText CollisionPosWorldText{
    "Plume.CollisionQueryPort.CollisionPosWorld",
    "If the collision is valid, this returns the location of the blocking hit."};
constexpr PlumePortText CollisionNormalText{
    "Plume.CollisionQueryPort.CollisionNormal",
    "If the collision is valid, this returns the normal at the position of the blocking hit."};
constexpr PlumePortText CollisionMaterialFrictionText{
    "Plume.CollisionQueryPort.CollisionMaterialFriction",
    "Friction value of surface, controls how easily things can slide on this surface (0 is "
    "frictionless, higher values increase the amount of friction)."};
constexpr PlumePortText CollisionMaterialRestitutionText{
    "Plume.CollisionQueryPort.CollisionMaterialRestitution",
    "Restitution or 'bounciness' of this surface, between 0 (no bounce) and 1 (outgoing velocity "
    "is same as incoming)"};
constexpr PlumePortText CollisionMaterialIndexText{
    "Plume.CollisionQueryPort.CollisionMaterialIndex",
    "Returns the index of the surface as defined in the ProjectSettings/Physics/PhysicalSurface "
    "section"};

constexpr PlumePortArgument SyncInputArgs[] = {
    {"TraceStartWorld", "position", TraceStartWorldText, {}, {}},
    {"TraceEndWorld", "position", TraceEndWorldText, {}, {}},
    {"TraceChannel", collision_names::ChannelTypeName, TraceChannelText, {}, {}},
    {"SkipTrace", "bool", SkipTraceText, {}, {}},
    {"TraceComplex", "bool", TraceComplexText, {}, {}},
};

constexpr PlumePortArgument SyncOutputArgs[] = {
    {"CollisionValid", "bool", CollisionValidText, {}, {}},
    {"IsTraceInsideMesh", "bool", IsTraceInsideMeshText, {}, {}},
    {"CollisionPosWorld", "position", CollisionPosWorldText, {}, {}},
    {"CollisionNormal", "vec3", CollisionNormalText, {}, {}},
    {"CollisionMaterialFriction", "float", CollisionMaterialFrictionText, {}, {}},
    {"CollisionMaterialRestitution", "float", CollisionMaterialRestitutionText, {}, {}},
    {"CollisionMaterialIndex", "int", CollisionMaterialIndexText, {}, {}},
};

constexpr PlumePortArgument AsyncInputArgs[] = {
    {"PreviousFrameQueryID",
     "int",
     {"Plume.CollisionQueryPort.PreviousFrameQueryID",
      "The query ID returned from the last frame's async trace call.\nRegardless if it is a valid "
      "ID or not this function call with issue a new async line trace, but it will only return "
      "results with a valid ID."},
     {},
     {}},
    {"TraceStartWorld", "position", TraceStartWorldText, {}, {}},
    {"TraceEndWorld", "position", TraceEndWorldText, {}, {}},
    {"TraceChannel", collision_names::ChannelTypeName, TraceChannelText, {}, {}},
    {"SkipTrace", "bool", SkipTraceText, {}, {}},
    {"TraceComplex", "bool", TraceComplexText, {}, {}},
};

constexpr PlumePortArgument AsyncOutputArgs[] = {
    {"NextFrameQueryID",
     "int",
     {"Plume.CollisionQueryPort.NextFrameQueryID",
      "The query ID to save and use as input to this function in the next frame."},
     {},
     {}},
    {"CollisionValid", "bool", CollisionValidText, {}, {}},
    {"IsTraceInsideMesh", "bool", IsTraceInsideMeshText, {}, {}},
    {"CollisionPosWorld", "position", CollisionPosWorldText, {}, {}},
    {"CollisionNormal", "vec3", CollisionNormalText, {}, {}},
    {"CollisionMaterialFriction", "float", CollisionMaterialFrictionText, {}, {}},
    {"CollisionMaterialRestitution", "float", CollisionMaterialRestitutionText, {}, {}},
    {"CollisionMaterialIndex", "int", CollisionMaterialIndexText, {}, {}},
};

// 두 함수 모두 행 차례로 쌓거나 World를 질의하므로 한 스레드로 묶는다(9.22.2절 PUD398 — UE 정적
// critical section). UE 서명에 exec 핀·실험 표시는 없다.
constexpr PlumePortFunctionFlags CollisionQueryFlags =
    PlumePortFunctionFlags::Member | PlumePortFunctionFlags::RequiresSerial;

constexpr PlumePortFunction CollisionQueryPortFunctions[] = {
    {.name = collision_names::SyncTrace,
     .inputs = SyncInputArgs,
     .outputs = SyncOutputArgs,
     .specifiers = {},
     .description = {"Plume.CollisionQueryPort.PerformCollisionQuerySyncCPU",
                     "Traces a ray against the world using a specific channel and return the "
                     "first blocking hit."},
     .experimentalMessage = {},
     .version = collision_names::FunctionVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = CollisionQueryFlags,
     .variadicTypes = {}},
    {.name = collision_names::AsyncTrace,
     .inputs = AsyncInputArgs,
     .outputs = AsyncOutputArgs,
     .specifiers = {},
     .description = {"Plume.CollisionQueryPort.PerformCollisionQueryAsyncCPU",
                     "Traces a ray against the world using a specific channel and return the "
                     "first blocking hit the next frame.\nNote that this is the ASYNC version of "
                     "the trace function, meaning it will not returns the result right away, but "
                     "with one frame latency."},
     .experimentalMessage = {},
     .version = collision_names::FunctionVersion,
     .targets = PlumePortTargets::Cpu,
     .roles = 0,
     .flags = CollisionQueryFlags,
     .variadicTypes = {}},
};

// UE UpgradeFunctionCall(441–458): 판이 6보다 낮은 두 이름은 참이다. 핀은 새 서술로 다시 맞추고
// 기존 간선·값은 이름이 같은 핀에 남는다(9.22.2절 판 올리기). 이름은 바꾸지 않는다.
Result<bool> UpgradeCollisionQueryCall(StringView function, uint32 from,
                                       PlumePortCallUpgrade& edit) noexcept {
    (void)edit;
    if (from >= collision_names::FunctionVersion) {
        return Result<bool>::Success(false);
    }

    for (const PlumePortFunction& known : CollisionQueryPortFunctions) {
        if (known.name == function) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// 앞 tick·뒤 tick·프레임 끝이 비동기 질의를 돌리고 바꾼다(9.22.5절). 칸이 없어 값만 바꾸는 갱신이
// 없다.
constexpr PlumePortClassDesc CollisionQueryDesc{
    .objectType = TypeIdOf<CollisionQueryPort>(),
    .memberPinName = collision_names::MemberPin,
    .functions = CollisionQueryPortFunctions,
    .targets = PlumePortTargets::Cpu,
    .upgrade = &UpgradeCollisionQueryCall,
    .instanceDataSize = static_cast<uint32>(sizeof(CollisionQueryPortInstanceData)),
    .runtime = PlumePortRuntimeFlags::PreTick | PlumePortRuntimeFlags::PostTick |
               PlumePortRuntimeFlags::FrameEnd,
    .classFlags = PlumePortClassFlags::None,
    .issueKinds = {},
    .collectIssues = nullptr};

} // namespace

const PlumePortClassDesc& CollisionQueryPortDesc() noexcept {
    return CollisionQueryDesc;
}

Span<const PlumeEnumValue> CollisionQueryChannelValues() noexcept {
    return Span<const PlumeEnumValue>(CollisionChannelValues);
}

} // namespace rocks
