#pragma once

#include "FlyCamera.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Input/InputState.h>
#include <Object/ObjectHandle.h>
#include <World/Streaming/IStreamingSourceProvider.h>

namespace rocks {

class LineBatcher;
class World;

namespace detail {

// 플레이어 하나의 자유 카메라다(Docs/Design/GameplayDebugger 5.2절). 켜져 있는 동안
// PlayerController의 CameraDirector에 화면용 시점을 넣고, 플레이어의 입력을 대신 받고, 카메라
// 자리에 스트리밍 소스를 낸다. 끄면 모두 되돌린다. World가 끝나기 전에 Stop을 부른다.
class DebuggerCamera final : public IStreamingSourceProvider {
public:
    DebuggerCamera() noexcept = default;
    ~DebuggerCamera() = default;

    DebuggerCamera(const DebuggerCamera&) = delete;
    DebuggerCamera& operator=(const DebuggerCamera&) = delete;

    bool IsOn() const noexcept {
        return isOn_;
    }

    const FlyCamera& Camera() const noexcept {
        return camera_;
    }

    // 게임 카메라의 자리에서 켠다. 켜져 있으면 아무 일도 없다. 오류: 게임 카메라가 아직
    // 없음(NotReady), 할당 실패(OutOfMemory).
    Result<void> Start(World& world, ObjectHandle controller) noexcept;
    void Stop(World& world, ObjectHandle controller) noexcept;
    // 플레이어가 controller를 떠난다. 카메라는 켜진 채 다음 PlayerController로 옮겨 간다.
    void Leave(World& world, ObjectHandle controller) noexcept;

    // 플레이어의 입력을 읽고 게임에 줄 사본을 비운다. 꺼진 뒤에는 그때 누르고 있던 것만 숨긴다.
    void ReadInput(input::InputState& input, uint32 gamepad) noexcept;
    // 읽어 둔 조작으로 움직인다. target은 디버거의 대상이고 없으면 null이다.
    void Tick(World& world, ObjectHandle controller, ObjectHandle target,
              double unscaledDeltaSeconds) noexcept;
    // 켜져 있으면 게임 카메라의 시야를 그린다.
    void DrawGameCamera(World& world, ObjectHandle controller, LineBatcher& out) const noexcept;

    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override;
    ObjectHandle StreamingSourceOwner() const noexcept override;

    // 플레이어의 화면이 이 카메라를 본다(UE DebugCameraController도 PlayerController다).
    bool IsPlayerView() const noexcept override {
        return true;
    }

private:
    enum class OrbitRequest : uint8 {
        None,
        Target,
        ViewedPoint
    };

    void ToggleOrbit(World& world, ObjectHandle target, OrbitRequest request) noexcept;
    void Show(World& world, ObjectHandle controller) const noexcept;

    FlyCamera camera_;
    // 마지막 ReadInput의 조작이다. Tick이 쓰고 비운다.
    FlyCameraInput move_;
    OrbitRequest orbitRequest_ = OrbitRequest::None;
    // 켜져 있는 동안의 마지막 입력이다. 끈 뒤 누르고 있던 것을 숨기는 데 쓴다.
    input::InputState held_;
    // 게임이 아직 누르고 있던 것의 뗌을 받지 않았다.
    bool mustReleaseHeld_ = false;
    bool isOn_ = false;
    // 도는 중심이 디버거의 대상을 따라간다.
    bool followsTarget_ = false;
};

} // namespace detail
} // namespace rocks
