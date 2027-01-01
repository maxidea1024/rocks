#include "MousePositionPortRuntime.h"

#include "MousePositionInstance.h"
#include "MousePositionPortNames.h"
#include "PlumeMousePositionLog.h"

#include <Base/PlacementNew.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Platform/Memory.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <World/World.h>

// MousePositionPort 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.4절 — UE UNiagaraDataInterfaceMousePosition
// PerInstanceTick·GetMousePositionVM).
namespace rocks {

namespace {

namespace mouse_names = mouse_position_port;

constexpr uint32 MouseNormalizedInput = 0;
constexpr uint32 MousePosXOutput = 0;
constexpr uint32 MousePosYOutput = 1;

// 성분 하나의 정규화 값이다(UE MousePos / ScreenSize — 크기가 0 이하면 0, PUD415).
float MouseNormalized(float pixel, int32 size) noexcept {
    return size > 0 ? pixel / static_cast<float>(size) : 0.0f;
}

// UE GetMousePositionVM: Normalized(행마다)면 화면 크기로 나눈 값, 아니면 픽셀이다.
ErrorCode GetMousePositionRows(const PlumeVmExternalContext& context) noexcept {
    const MousePositionInstance& state =
        *static_cast<const MousePositionInstance*>(context.UserData());
    const float normalX = MouseNormalized(state.mouse.x, state.viewportSize.x);
    const float normalY = MouseNormalized(state.mouse.y, state.viewportSize.y);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const bool normalized = context.InputInt(MouseNormalizedInput, row) != 0;
        context.SetOutputFloat(MousePosXOutput, row, normalized ? normalX : state.mouse.x);
        context.SetOutputFloat(MousePosYOutput, row, normalized ? normalY : state.mouse.y);
    }

    return ErrorCode::None;
}

// 첫 로컬 PlayerController(등록 차례, Player와 이은 것 — CameraPort ReadPlayerCamera와 같은 규칙)의
// 커서와 화면 크기를 읽는다. 없으면 state를 그대로 둔다.
void ReadFirstLocalController(World& world, MousePositionInstance& state) noexcept {
    const GameplayWorldSubsystem* gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return;
    }

    for (const ObjectHandle controller : gameplay->Controllers()) {
        // AI Controller는 With<PlayerController>가 실패해 건너뛴다.
        auto read =
            world.With<PlayerController>(controller, [&](PlayerController& player) noexcept {
                if (!player.IsLocalController() || player.PlayerHandle().IsNull()) {
                    return false;
                }

                // UE 차례 그대로다(커서 → 크기). 커서를 모르면 값이 0으로 남는다.
                (void)player.GetMousePosition(state.mouse.x, state.mouse.y);
                player.GetViewportSize(state.viewportSize.x, state.viewportSize.y);
                return true;
            });
        if (read && read.Value()) {
            return;
        }
    }
}

} // namespace

Result<void>
MousePositionPortRuntime::InitInstance(void* data,
                                       const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    ConstructAt<MousePositionInstance>(data);
    return Result<void>::Success();
}

void MousePositionPortRuntime::DestroyInstance(
    void* data, const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    // MousePositionInstance는 trivially destructible이라 소멸자를 부를 일이 없다.
    static_assert(IsTriviallyDestructibleV<MousePositionInstance>);
    (void)data;
}

bool MousePositionPortRuntime::TickInstance(void* data, const PlumePortInstanceContext& context,
                                            float deltaSeconds) const noexcept {
    (void)deltaSeconds;
    MousePositionInstance& state = *static_cast<MousePositionInstance*>(data);
    state = MousePositionInstance{};
    const PlumeWorldSubsystem* plume = context.instance != nullptr
                                           ? PlumeWorldSubsystem::FromInstance(*context.instance)
                                           : nullptr;
    World* world = plume != nullptr ? plume->GetWorld() : nullptr;
    if (world != nullptr) {
        ReadFirstLocalController(*world, state);
    }

    return false;
}

Result<PlumeVmBoundExternal> MousePositionPortRuntime::Bind(const PlumePortBindInfo& info,
                                                            void* data) const noexcept {
    if (data == nullptr || info.functionVersion != mouse_names::FunctionVersion ||
        !info.specifiers.IsEmpty() || info.function != mouse_names::GetMousePosition ||
        info.inputCount != mouse_names::GetMousePositionInputs ||
        info.outputCount != mouse_names::GetMousePositionOutputs) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    return Result<PlumeVmBoundExternal>::Success(PlumeVmBoundExternal{&GetMousePositionRows, data});
}

Result<void> MousePositionPortRuntime::WriteGpuWords(const void* instanceData, Span<uint32> words,
                                                     Array<uint32>& data) const noexcept {
    (void)data;
    if (instanceData == nullptr) {
        Log::Error(LogPlumeMousePosition, "Plume mouse position port has no instance data for "
                                          "GPU words");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (words.Size() != mouse_names::GpuWords) {
        Log::Error(LogPlumeMousePosition,
                   "Plume mouse position port got {Count} GPU words instead of {Words}",
                   words.Size(), mouse_names::GpuWords);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // VM 함수와 같은 계산이라 bit가 같다(PUD490 — UE는 셰이더에서 나눈다).
    const MousePositionInstance& state = *static_cast<const MousePositionInstance*>(instanceData);
    words[mouse_names::GpuPixelWord] = platform::BitCast<uint32>(state.mouse.x);
    words[mouse_names::GpuPixelWord + 1] = platform::BitCast<uint32>(state.mouse.y);
    words[mouse_names::GpuNormalizedWord] =
        platform::BitCast<uint32>(MouseNormalized(state.mouse.x, state.viewportSize.x));
    words[mouse_names::GpuNormalizedWord + 1] =
        platform::BitCast<uint32>(MouseNormalized(state.mouse.y, state.viewportSize.y));
    return Result<void>::Success();
}

} // namespace rocks
