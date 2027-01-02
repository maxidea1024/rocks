#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

// 고정 스텝으로 움직이는 것을 화면에 그릴 자리다(Docs/Design/GameNetworking 9.24절). World를
// 모른다. 게임 코드는 NetSteppable::ViewRoot만 구현하면 되고 이것을 쓰지 않는다.
namespace rocks {

struct NetViewPlace {
    Vec3d location{};
    Quatd rotation = Quatd::Identity();

    friend bool operator==(const NetViewPlace& left, const NetViewPlace& right) noexcept {
        return left.location == right.location && left.rotation == right.rotation;
    }
};

// 바로잡은 예측을 그린 것이 어떻게 따라가는지다.
struct NetViewSettings {
    // 이만큼마다 남은 차이가 반으로 준다. 0이면 바로 놓는다.
    uint32 halfLifeMs = 50;
    // 이보다 멀면(cm) 바로 놓는다. 빠른 것은 0.25초에 가는 거리까지 따라간다.
    double teleportDistance = 300.0;
};

// 객체 하나의 그리는 자리다.
//
// 사용 예:
//   view.BeginStep(root);                            // 스텝마다 처음에. 다시 돌릴 때도 부른다
//   view.EndStep(root, true);                        // 고정 스텝마다 모두 옮긴 뒤
//   view.Correct(root, true, false, speed, settings); // 예측을 바로잡은 뒤
//   drawn = view.Show(root, alpha, elapsed, false, settings); // frame마다
class ROCKS_GAMEPLAY_API NetStepView {
public:
    // 이제 스텝이 시작한다. now는 아무것도 옮기기 앞의 자리다.
    void BeginStep(const NetViewPlace& now) noexcept {
        previous_ = now;
    }

    // 고정 스텝이 끝났다. isContinuous가 거짓이면 그 스텝에서 순간이동했으므로 앞 tick과
    // 잇지 않는다.
    void EndStep(const NetViewPlace& now, bool isContinuous) noexcept {
        previous_ = isContinuous ? previous_ : now;
        current_ = now;
    }

    // 예측을 바로잡아 now에 놓였다. 마지막으로 그린 자리에서 이어 가게 한다. hasRerun은 뒤의
    // tick을 다시 돌렸는지, hasTeleported는 그 마지막 스텝이 순간이동했는지, speed는 지금
    // 속도(cm/s)다.
    void Correct(const NetViewPlace& now, bool hasRerun, bool hasTeleported, double speed,
                 const NetViewSettings& settings) noexcept;

    // 이 frame에 그릴 자리다. alpha는 StepPlan::interpolationAlpha, elapsedSeconds는 앞의 Show부터
    // 지난 실제 시간이다. hasTeleported는 앞의 Show 뒤에 순간이동했는지다.
    NetViewPlace Show(const NetViewPlace& now, double alpha, double elapsedSeconds,
                      bool hasTeleported, const NetViewSettings& settings) noexcept;

    // now를 그대로 그린다. 남은 차이도 버린다.
    void Place(const NetViewPlace& now) noexcept;

private:
    NetViewPlace Between(double alpha) const noexcept;
    void Decay(double elapsedSeconds, const NetViewSettings& settings) noexcept;

    NetViewPlace previous_; // 마지막 스텝의 앞이다
    NetViewPlace current_;  // 그 뒤다
    NetViewPlace offset_;   // 그린 것이 아직 따라가지 못한 만큼이다
    NetViewPlace drawn_;
    double alpha_ = 0.0;
    bool hasDrawn_ = false;
};

} // namespace rocks
