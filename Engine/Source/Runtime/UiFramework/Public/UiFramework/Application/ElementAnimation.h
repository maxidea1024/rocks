#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::ui {

class Element;

// 요소 하나의 한 번짜리 애니메이션 시간이다(UE FCurveSequence::Play). 프레임마다 지난 비율(0–1)을
// 알리고, 완화 곡선과 무엇을 바꿀지는 받는 쪽이 정한다. 요소가 자기 멤버로 가진다.
//
// 시작한 프레임과 그 다음 프레임의 시간은 세지 않는다. 애니메이션을 부른 일이 오래 걸렸으면(예:
// Tryout 시작) 그 시간이 다음 프레임의 간격으로 오고, 세면 앞부분이 보이지 않는다.
//
// 사용 예:
//   Fader::Fader(Allocator& allocator) noexcept
//       : Element(allocator),
//         fade_(Delegate<void(float)>::CreateLambda([this](float ratio) noexcept {
//             (void)SetRenderOpacity(1.0f - math::EaseOutAlpha(ratio, 3.0f));
//         })) {}
//   ... (void)fade_.Play(*this, 1.5);
//
// 스레드: 요소와 같은 UI 스레드 전용이다.
class ROCKS_UIFRAMEWORK_API ElementAnimation final {
public:
    // step은 프레임마다 지난 비율을 받는다. 마지막 값은 정확히 1이고, 그때는 이미 끝난 상태라 그
    // 안에서 다시 Play해도 된다.
    explicit ElementAnimation(Delegate<void(float)>&& step) noexcept;
    ~ElementAnimation() noexcept = default;

    ElementAnimation(const ElementAnimation&) = delete;
    ElementAnimation& operator=(const ElementAnimation&) = delete;

    // seconds 동안의 애니메이션을 처음부터 시작한다. 도는 것이 있으면 바꾼다. owner는 이 객체를
    // 가진 요소다. 오류: seconds가 양의 유한수가 아니면 InvalidArgument, owner가 화면 트리에
    // 없거나 루트면 NotReady, 할당 실패 OutOfMemory. 실패하면 앞의 것을 그대로 둔다.
    Result<void> Play(Element& owner, double seconds) noexcept;

    // 지금 비율에서 멈춘다. step은 더 불리지 않는다.
    void Stop() noexcept;

    bool IsPlaying() const noexcept {
        return static_cast<bool>(timer_);
    }

private:
    void Advance(double delta) noexcept;

    Delegate<void(float)> step_;
    SharedPtr<UiTimer> timer_;
    double seconds_ = 0.0;
    double elapsed_ = 0.0;
    // 아직 세지 않을 프레임 수다.
    uint32 uncounted_ = 0;
};

} // namespace rocks::ui
