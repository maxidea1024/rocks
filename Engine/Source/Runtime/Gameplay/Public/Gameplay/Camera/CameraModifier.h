#pragma once

#include <Core/Math/Rotator.h>
#include <Gameplay/GameplayTypes.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class CameraDirector;
struct CameraView;
struct PostProcessSettings;
class World;

// CameraDirector의 view를 고치는 단계다(UE UCameraModifier, Docs/Design/EngineRuntime 37.4절).
// CameraDirector가 소유한다(AddCameraModifier가 넘겨받고 RemoveCameraModifier·Director 끝에서
// 파괴한다 — ERD98). priority가 작을수록 먼저 적용되고, OnModifyCamera가 참이면 뒤 modifier를
// 건너뛴다. alpha는 켜질 때 alphaInTime, 꺼질 때 alphaOutTime 동안 0↔1을 가지만 결과를 섞지는
// 않는다 — alpha를 쓰는 것은 파생 클래스 몫이다(UE와 같다).
//
// 사용 예(파생 — 시야 좁히기):
//   class ZoomModifier final : public CameraModifier {
//   protected:
//       bool OnModifyCamera(double, CameraView& view) noexcept override {
//           view.fov -= 30.0 * Alpha();
//           return false;
//       }
//   };
//   auto zoom = director.AddNewCameraModifier<ZoomModifier>(allocator);
//
// 소멸자에서 World를 부르지 않는다(Director가 끝날 때 파괴될 수 있다). 스레드: World의 게임 스레드
// 전용이다.
class ROCKS_GAMEPLAY_API CameraModifier {
public:
    static constexpr uint8 DefaultPriority = 127;

    CameraModifier() noexcept = default;
    CameraModifier(const CameraModifier&) = delete;
    CameraModifier& operator=(const CameraModifier&) = delete;
    virtual ~CameraModifier() noexcept = default;

    // 0–255, 작을수록 먼저다. 추가 전에 정한다(추가 뒤 바꿔도 순서는 다시 정하지 않는다 — UE).
    uint8 Priority() const noexcept {
        return priority_;
    }

    void SetPriority(uint8 priority) noexcept {
        priority_ = priority;
    }

    // 참이면 같은 priority의 modifier가 이미 있을 때 추가를 거부한다(UE bExclusive).
    bool Exclusive() const noexcept {
        return exclusive_;
    }

    void SetExclusive(bool exclusive) noexcept {
        exclusive_ = exclusive;
    }

    // 켜질 때·꺼질 때 alpha가 0↔1을 가는 초다(0 이하면 바로). 음수·비유한은 0으로 둔다.
    double AlphaInTime() const noexcept {
        return alphaInTime_;
    }

    double AlphaOutTime() const noexcept {
        return alphaOutTime_;
    }

    void SetAlphaInTime(double seconds) noexcept;
    void SetAlphaOutTime(double seconds) noexcept;

    // 현재 가중치다(0–1, 새 modifier는 0에서 시작한다).
    double Alpha() const noexcept {
        return alpha_;
    }

    // 꺼졌는지(적용·시점 처리에서 빠진다)·꺼짐 대기인지다.
    bool IsDisabled() const noexcept {
        return disabled_;
    }

    bool IsPendingDisable() const noexcept {
        return pendingDisable_;
    }

    // 끈다(UE DisableModifier). immediate면 바로 꺼지고 alpha는 그 값 그대로 남는다. 아니면 꺼짐
    // 대기 — alpha가 0이 되면 꺼진다.
    void DisableModifier(bool immediate = false) noexcept;
    void EnableModifier() noexcept;
    void ToggleModifier() noexcept;

    // 소유 CameraDirector의 핸들이다(추가 전에는 null 핸들). 본체는
    // GetWorld()->With<CameraDirector>로 빌려 쓴다 — modifier는 Director의 native 목록에 값으로
    // 담겨 Object 포인터를 들 수 없다(RMC2205).
    //
    // 사용 예:
    //   GetWorld()->With<CameraDirector>(Director(), [&](CameraDirector& director) noexcept {
    //       director.SetViewTarget(target);
    //   });
    ObjectHandle Director() const noexcept {
        return director_;
    }

    // 소유 CameraDirector의 World다(추가 전에는 null). Director보다 오래 산다.
    World* GetWorld() const noexcept {
        return world_;
    }

    // Director의 ViewTarget()이다(전환 중이면 도착 대상 — 추가 전에는 null 핸들).
    ObjectHandle ViewTarget() const noexcept;

    // view를 고친다(UE ModifyCamera): alpha 갱신 → OnModifyCamera → OnModifyPostProcess(가중치가
    // 0보다 크면 Director에 Base 층으로 더한다) → 꺼짐 대기이고 alpha ≤ 0이면 꺼짐. 참이면 뒤
    // modifier를 건너뛴다. 재정의하면 alpha 갱신도 맡는다.
    virtual bool ModifyCamera(double deltaSeconds, CameraView& view) noexcept;

    // 시점 회전 처리다(UE ProcessViewRotation — 37.5절). viewTarget은 지금(나가는) 대상이다.
    // 참이면 뒤 modifier를 건너뛴다. 기본은 거짓.
    virtual bool ProcessViewRotation(ObjectHandle viewTarget, double deltaSeconds,
                                     Rotator<double>& rotation,
                                     Rotator<double>& deltaRotation) noexcept;

protected:
    // 사용자 hook: view를 고친다. 참이면 뒤 modifier를 건너뛴다.
    virtual bool OnModifyCamera(double deltaSeconds, CameraView& view) noexcept;

    // 사용자 hook: 이번 프레임의 후처리 층을 낸다(UE ModifyPostProcess — 37.4.1절). settings에서 쓸
    // 필드의 표지를 켜고 weight에 가중치를 넣는다. 0(처음 값)이면 층이 없다. 카메라 설정 위에
    // 덮으려면 대신 CameraDirector::AddPostProcessLayer를 Override로 부른다.
    //
    // 사용 예(서서히 흑백으로):
    //   void OnModifyPostProcess(double, float& weight, PostProcessSettings& settings) noexcept
    //       override {
    //       settings.overrideColorSaturation = true;
    //       settings.colorSaturation = Vec4d(0.0, 0.0, 0.0, 1.0);
    //       weight = static_cast<float>(Alpha());
    //   }
    virtual void OnModifyPostProcess(double deltaSeconds, float& weight,
                                     PostProcessSettings& settings) noexcept;

    // 사용자 hook: Director에 추가된 뒤(UE AddedToCamera).
    virtual void OnAdded() noexcept {
    }

    // 목표 alpha다(UE GetTargetAlpha — 꺼짐 대기면 0, 아니면 1).
    virtual double TargetAlpha() const noexcept;

    // 이 modifier의 함수가 지금 실행 중(호출 스택에 있음)인지다. 참이면 Director가 제거해도 파괴를
    // 그것이 끝난 뒤로 미룬다(다음 정리 때 — 37.8.4절). 기본은 거짓이다(Director 순회 중 제거는
    // 따로 미룬다). 사용자 코드를 부르는 공개 함수를 가진 modifier(예: shake modifier)가 고친다.
    virtual bool IsInUse() const noexcept {
        return false;
    }

    // alpha를 목표로 옮긴다(UE UpdateAlpha).
    void UpdateAlpha(double deltaSeconds) noexcept;

private:
    friend class CameraDirector;

    void Attach(CameraDirector& director) noexcept;

    ObjectHandle director_;
    World* world_ = nullptr;
    double alphaInTime_ = 0.0;
    double alphaOutTime_ = 0.0;
    double alpha_ = 0.0;
    uint8 priority_ = DefaultPriority;
    bool exclusive_ = false;
    bool disabled_ = false;
    bool pendingDisable_ = false;
};

} // namespace rocks
