#pragma once

#include <Abilities/AbilityTask.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Function.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Curves/TangentCurve.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 몸 Actor를 정한 시간에 한 곳으로 옮긴다(UE UAbilityTask_MoveToLocation — Docs/Design/Abilities
// 7.2절). 옮기는 동안 벽을 보지 않고, 끝에서는 Actor::TeleportTo로 놓는다. 몸이 Character면 옮기는
// 동안 이동 모드가 Custom이고, 어떻게 끝나든 그때도 Custom이면 함수를 부르기 전에 Falling으로
// 돌아간다. 한 몸을 둘이 함께 옮기면 서로 자리를 덮어쓴다. 이어서 옮기려면 함수 안에서 시작한다.
//
// 사용 예(0.3초에 걸쳐 뛰어든다):
//   (void)MoveToLocationTask::Start(*this, {.location = landing, .seconds = 0.3},
//                                   [this](bool arrived) noexcept {
//                                       if (arrived) { Strike(); }
//                                       (void)End();
//                                   });
class ROCKS_ABILITIES_API MoveToLocationTask final : public AbilityTask {
public:
    // 축마다 하나씩 줄 때의 커브 수다.
    static constexpr usize AxisCurveCount = 3;

    // arrived는 끝에 놓았는지다. 막힌 자리면 가까운 빈자리다. 빈자리가 없거나, 몸이 그동안
    // 사라졌거나 바뀌었거나, 옮길 수 없으면 거짓이다.
    using Callback = Function<void(bool arrived)>;

    struct Options {
        // 갈 곳이다(cm).
        Vec3d location{};
        // 걸리는 게임 시간이다. AbilityMinimumSeconds보다 짧으면 그만큼으로 한다.
        double seconds = 0.0;
        // 시간의 비(0–1)를 옮긴 비로 바꾼다. 비면 고르게, 하나면 세 축에 같이, AxisCurveCount개면
        // X·Y·Z에 하나씩 쓴다. Start 안에서 베낀다.
        Span<const TangentCurve> curves{};
    };

    // 오류: 유한하지 않은 자리, 음수나 유한하지 않은 seconds, 다른 수의 curves면 InvalidArgument,
    // 몸이 없으면 NotFound, 나머지는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<MoveToLocationTask>> Start(Ability& ability, const Options& options,
                                                       Call&& function) noexcept {
        return StartNew<MoveToLocationTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    MoveToLocationTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "MoveToLocationTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void Activate() noexcept override;
    void OnTimer() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;

    // 시간의 비 fraction에 있을 자리다.
    Vec3d LocationAt(double fraction) const noexcept;
    void Finish(bool arrived) noexcept;
    // 이동 모드를 돌려놓는다.
    void ReleaseMovement(World& world) noexcept;

    Callback callback_;
    // curves는 Prepare가 베낀 뒤 비운다.
    Options options_;
    Array<TangentCurve> curves_;
    ObjectHandle avatar_{};
    Vec3d start_{};
    double startTime_ = 0.0;
    // 이동 모드를 바꿔 두었다.
    bool holdsMovement_ = false;
};

} // namespace rocks
