#pragma once

#include "LevelCheck.h"
#include "PlumeSpritesScene.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Object/ObjectHandle.h>

namespace sandbox {

// plume-sprites 레벨(`/Game/Maps/PlumeSprites`)의 레벨 검사다(Docs/Design/Plume/10-Renderers/
// 10.20-Pu6eSandboxScene.ko.md 10.20.4절). 소스 쇼케이스 plume-sprites와 쿠킹 Sandbox
// `--level-check=plume-sprites`가 같은 객체를 구동한다.
//
// 단계(프레임은 `--fixed-frame-delta`로 센다 — 실시간 시계를 보지 않는다):
// 1. 찾기(첫 프레임): 게임 World의 PlumeWorldSubsystem·PlumeSceneSubsystem, 시스템 넷의 효과
//    컴포넌트(시스템 AssetId로), 카메라 A·B(태그). 하나라도 없으면 Error로 실패다.
// 2. 준비 gate: 자동 활성 효과가 모두 활성이고, 지난 입자 build의 묶음 수가 자동 활성 시스템의
//    Sprite 렌더러 수 이상이고, 소스에 쿠킹할 일이 없고, 화면 카메라가 A인 첫 프레임이 R이다.
// 3. 정지: R + 120 프레임에 카메라 A로 slot 0(깊이 정렬·렌더러 순서의 A 화면도 이것)을 남긴다.
// 4. 반대편: 카메라 B로 옮겨 가라앉으면 slot 1을 남긴다.
// 5. 카메라 이동: 카메라 A로 돌아와 slot 2를 남기고, 60 프레임 동안 +Y로 200 cm 옮긴 뒤 slot 3을
//    남긴다.
// 6. 많은 입자: PS_SpriteMany를 활성하고 30 프레임 뒤 slot 4를 남기면 끝이다.
//
// 카메라를 바꾸면 화면 카메라(ScreenHost::SceneCamera — 마지막으로 넘긴 프레임)가 목표에 닿은 뒤
// 가라앉는 프레임(시간 누적이 그 카메라로 다시 쌓이는 수)을 더 기다려 남긴다. Finish가 다섯 장을
// 판정한다(PlumeSpritesJudge.h). capturePath가 있으면 slot 1–4를 그 이름 뒤에 `-opposite`·
// `-move-before`·`-move-after`·`-many`를 붙여 PNG로 쓴다(slot 0은 호스트가 capturePath에 쓴다).
//
// 아직 하지 않는 것: CPU 정렬 결과 덤프(PUD453 — Renderer PUR24 뒤), 기준 영상 비교(PUD455 —
// 첫 WARP 캡처를 눈으로 확인한 뒤).
class PlumeSpritesLevelCheck final : public LevelCheck {
public:
    // capturePath는 null이거나 이 객체보다 오래 사는 경로다.
    PlumeSpritesLevelCheck(rocks::Allocator& allocator, const char* capturePath) noexcept;

    bool Update(const SourceShowcaseFrame& frame) noexcept override;
    void LeaveWorld() noexcept override;
    bool Finish(const screen::ScreenRenderer& renderer) noexcept override;

private:
    enum class Stage : rocks::uint8 {
        Find,
        Ready,
        Still,
        Opposite,
        MoveStart,
        Moving,
        Many,
        Done,
        Failed,
    };

    // 화면 slot이다(차례가 단계 차례).
    static constexpr rocks::uint32 StillSlot = 0;
    static constexpr rocks::uint32 OppositeSlot = 1;
    static constexpr rocks::uint32 MoveBeforeSlot = 2;
    static constexpr rocks::uint32 MoveAfterSlot = 3;
    static constexpr rocks::uint32 ManySlot = 4;
    static constexpr rocks::uint32 ShotCount = 5;
    // 남기지 않는 프레임이 쓰는 slot이다.
    static constexpr rocks::uint32 ScratchSlot = ShotCount;

    // 단계 하나를 실패로 끝낸다(Error 한 줄). 늘 참(실행을 끝낸다)이다.
    bool Fail(const char* what) noexcept;
    // 단계에 들어가는 일(카메라 바꾸기·PS_SpriteMany 활성)을 한다. 실행을 끝내면 참이다.
    bool Enter(const SourceShowcaseFrame& frame) noexcept;
    // 첫 프레임: subsystem·효과·카메라를 찾는다.
    bool Find(const SourceShowcaseFrame& frame) noexcept;
    // 준비 gate가 이 프레임에 참인가다. 거짓이면 waiting_에 까닭을 둔다.
    bool IsReady(const SourceShowcaseFrame& frame) noexcept;
    // player의 시점을 camera(Actor)로 바꾼다.
    bool LookThrough(const SourceShowcaseFrame& frame, rocks::ObjectHandle camera) noexcept;
    // 화면 카메라가 target에 닿아 가라앉았는가다(닿은 뒤 프레임을 센다).
    bool IsSettledAt(const SourceShowcaseFrame& frame, const rocks::Vec3d& target) noexcept;
    // 이 프레임을 slot에 남기고 그 카메라를 기억한다.
    void Capture(const SourceShowcaseFrame& frame, rocks::uint32 slot) noexcept;
    // 카메라 A를 이동 단계의 step 번째 자리(0–PlumeSpritesMoveFrames)로 옮긴다.
    bool MoveCameraA(const SourceShowcaseFrame& frame, rocks::uint32 step) noexcept;
    // slot 1–4를 capturePath 이름 뒤에 말을 붙여 쓴다.
    bool WriteShots(const screen::ScreenRenderer& renderer) const noexcept;

    rocks::Allocator& allocator_;
    const char* capturePath_ = nullptr;
    Stage stage_ = Stage::Find;
    bool captureRequested_ = false;
    // 지금 단계에 들어가는 일을 아직 하지 않았다(Enter).
    bool entering_ = false;
    rocks::ObjectHandle effects_[PlumeSpritesSystemCount];
    rocks::ObjectHandle cameraA_;
    rocks::ObjectHandle cameraB_;
    // 카메라 A의 CameraComponent(이동 단계가 옮긴다)다.
    rocks::ObjectHandle cameraAComponent_;
    rocks::uint32 readyBatches_ = 0;
    // 준비 프레임 R과 단계 기준 프레임(SourceShowcaseFrame::number)이다.
    rocks::uint64 readyFrame_ = 0;
    rocks::uint64 stageFrame_ = 0;
    rocks::uint32 moveStep_ = 0;
    // 많은 입자 단계에서 그 효과의 묶음이 생겼는가다(생긴 프레임이 stageFrame_).
    bool manyBuilt_ = false;
    // 화면 카메라가 목표에 닿은 뒤 지난 프레임 수다.
    rocks::uint32 settled_ = 0;
    // 준비 gate·많은 입자 단계가 아직 기다리는 까닭이다(Finish가 남긴다).
    const char* waiting_ = "the first frame did not come";
    rocks::CameraView cameras_[ShotCount];
    bool captured_[ShotCount] = {};
};

} // namespace sandbox
