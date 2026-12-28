#include <ScriptTerrain/ScriptTerrainBridge.h>

#include <Core/Error.h>
#include <Object/ObjectHandle.h>
#include <Object/TypeRegistry.h>
#include <ScriptRendering/ScriptRenderingBridge.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <World/Textures/RenderTargetRef.h>
#include <World/World.h>
#include "ScriptTerrainLog.h"

// 스크립트 지형 brush의 Sparks bridge 구현이다(Docs/Design/Terrain 18.8절).
namespace rocks {

namespace {

// 수신자를 받아 null일 수 있는 유지 자원을 준다.
constexpr StringView TargetDescriptor = "x>?<x>";

} // namespace

StringView ScriptTerrainBridge::NameOf(Function function) noexcept {
    return function == Function::Input ? StringView("TerrainBrush.Input")
                                       : StringView("TerrainBrush.Output");
}

ScriptTerrainBridge::ScriptTerrainBridge(ScriptRenderingBridge& rendering) noexcept
    : rendering_(&rendering) {
}

ScriptSessionExtension ScriptTerrainBridge::Extension() noexcept {
    return ScriptSessionExtension{ExtensionName, this, &ScriptTerrainBridge::Install};
}

Result<void> ScriptTerrainBridge::Install(void* context, ScriptSession& session,
                                          ScriptRuntime& runtime,
                                          StringBuilderBase& reason) noexcept {
    ScriptTerrainBridge& bridge = *static_cast<ScriptTerrainBridge*>(context);
    if (bridge.session_ != nullptr && bridge.session_ != &session) {
        reason.Append("the script terrain bridge already serves another script session");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 돌려주는 값은 렌더링 bridge의 것이다.
    if (bridge.rendering_->Session() != &session) {
        reason.Append("the script terrain bridge needs the script rendering bridge installed first "
                      "in the same session");
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    for (uint8 at = 0; at < static_cast<uint8>(Function::Count); ++at) {
        const auto function = static_cast<Function>(at);
        ScriptHostFunctionDesc desc;
        desc.owner = TypeIdOf<TerrainBrush>();
        desc.id =
            function == Function::Input ? ScriptBrushInputFunctionId : ScriptBrushOutputFunctionId;
        desc.name = NameOf(function);
        desc.context = &bridge;
        desc.bind = &ScriptTerrainBridge::Bind;
        desc.call = &ScriptTerrainBridge::Call;
        desc.access = ScriptAccess::World;
        if (auto defined = runtime.DefineHostFunction(desc); !defined) {
            reason.AppendFormat("the host function '{}' could not be defined ({})", desc.name,
                                ErrorCodeName(defined.Error()));
            return defined;
        }
    }

    bridge.session_ = &session;
    return Result<void>::Success();
}

Result<uint64> ScriptTerrainBridge::Bind(void*, StringView name, StringView descriptor,
                                         TypeId typeArgument, StringBuilderBase& reason) noexcept {
    // 파생 클래스로 부르면 앞 이름이 다르다. 주인과 ID는 링크가 이미 맞췄으므로 멤버만 본다.
    const bool isInput = name.EndsWith(".Input");
    if (!isInput && !name.EndsWith(".Output")) {
        reason.AppendFormat("the script terrain bridge has no host function named '{}'", name);
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (typeArgument != TypeId{} || descriptor != TargetDescriptor) {
        reason.AppendFormat("'{}' is declared as '{}', but the bridge implements '{}' "
                            "(): RenderTarget?",
                            name, descriptor, TargetDescriptor);
        return Result<uint64>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<uint64>::Success(
        static_cast<uint64>(isInput ? Function::Input : Function::Output));
}

sparks::VmFaultKind ScriptTerrainBridge::Call(void* context, uint64 value,
                                              sparks::VmHostCall& call) noexcept {
    ScriptTerrainBridge& bridge = *static_cast<ScriptTerrainBridge*>(context);
    World* const world = bridge.session_ != nullptr ? bridge.session_->BoundWorld() : nullptr;
    if (world == nullptr || value >= static_cast<uint64>(Function::Count) ||
        call.Refs().IsEmpty()) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 정했다
    }

    const auto function = static_cast<Function>(value);
    const ObjectHandle receiver = bridge.session_->Runtime()->Host().FromVm(call.Refs()[0]);
    RenderTargetRef target;
    auto read = world->With<TerrainBrush>(receiver, [&](TerrainBrush& brush) noexcept {
        target = function == Function::Input ? brush.InputTarget() : brush.OutputTarget();
    });
    call.Refs()[0] = 0;
    if (!read || target.IsNull()) {
        Log::Warning(LogScriptTerrain, "Sparks '{Function}' gave null: {Reason}", NameOf(function),
                     read ? StringView("it has a render target only while the editor calls "
                                       "ReceiveRenderLayer")
                          : StringView("the brush is no longer alive"));
        return sparks::VmFaultKind::None;
    }

    auto held = bridge.rendering_->HoldTarget(target);
    if (!held) {
        Log::Warning(LogScriptTerrain,
                     "Sparks '{Function}' gave null: the render target could not be used ({Error})",
                     NameOf(function), ErrorCodeName(held.Error()));
        return sparks::VmFaultKind::None;
    }

    call.Refs()[0] = held.Value();
    return sparks::VmFaultKind::None;
}

} // namespace rocks
