#pragma once

#include <UiFramework/Application/Application.h>
#include <UiFramework/Materials/MaterialBrush.h>
#include <UiWidget/Animation/WidgetAnimation.h>
#include <UiWidget/Core/WidgetTransform.h>

namespace rocks::ui {

class UserWidget;
class UserWidgetAnimationSet;
class Widget;
enum class WidgetAnimationMode : uint8 {
    Forward,
    Reverse,
    PingPong
};
enum class WidgetAnimationEnd : uint8 {
    Finished,
    Stopped,
    Failed
};
enum class WidgetAnimationStatus : uint8 {
    Queued,
    Playing,
    Paused,
    Ended
};

struct WidgetAnimationPlayback {
    WidgetAnimationMode mode = WidgetAnimationMode::Forward;
    // 시작 방향의 끝점으로부터 잰 초다. 0회는 무한 반복이고 왕복에서는 한 왕복이 한 회다.
    float startAt = 0;
    uint32 loops = 1;
    float speed = 1;
    bool restoreState = false;
    Delegate<void()> onStarted{};
    Delegate<void(WidgetAnimationEnd)> onEnded{};
};

// 재생 한 번의 제어 핸들이다. 호출자가 핸들을 놓아도 UserWidget이 종료까지 소유한다.
// 재생 중인 프레임에서만 곡선을 평가하며 일시 정지 또는 종료하면 프레임 예약을 해제한다.
// 머티리얼 채널은 대상 위젯의 AnimatedMaterial()에 값을 넣는다(Docs/Design/UiToolkit 41.13절):
// 위젯에 동적 머티리얼이 없으면 재생 시작이 NotReady, 파라미터가 없으면 NotFound, 종류가 다르면
// TypeMismatch, 이름 pool이 다르면 WrongContext다. 재생 중 위젯이 brush를 바꾸면 새 brush에서
// 파라미터를 다시 찾는다.
class ROCKS_UIWIDGET_API UserWidgetAnimation final {
public:
    explicit UserWidgetAnimation(Allocator& allocator) noexcept;
    WidgetAnimationStatus Status() const noexcept;
    float CurrentTime() const noexcept;
    bool IsReversed() const noexcept;
    Result<void> Pause() noexcept;
    Result<void> Resume() noexcept;
    void Stop() noexcept;
    Result<void> Reverse() noexcept;
    Result<void> Seek(float seconds) noexcept;
    Result<void> SetSpeed(float speed) noexcept;
    // 고정 시간 시뮬레이션도 같은 시간 경계·보간·종료 경로를 사용할 수 있다.
    Result<void> Advance(double deltaSeconds) noexcept;

private:
    friend class UserWidget;
    struct Target {
        ObjectHandle handle{};
        WidgetTransform original{}, next{};
        float originalOpacity = 1, nextOpacity = 1;
        uint8 mask = 0;
    };
    struct Channel {
        explicit Channel(Allocator& allocator) noexcept : curve(allocator) {
        }

        usize target = 0;
        // 머티리얼 채널의 materials_ 번호다.
        usize material = 0;
        WidgetAnimationChannel property = WidgetAnimationChannel::Opacity;
        TangentCurve curve;
    };
    // (대상 위젯, 파라미터)마다 하나인 머티리얼 기록이다(41.13절 4항 — 같은 파라미터의 R·G·B·A
    // 채널은 설정 한 번).
    struct MaterialTarget {
        usize target = 0;
        Name parameter{};
        // 마지막으로 값을 넣은 brush다(정체 비교 — weak라 같은 주소의 새 brush와 헷갈리지 않는다).
        WeakPtr<MaterialBrush> brush;
        uint32 slot = 0;
        // 애니메이션하는 값 칸이다(Scalar 0, Vector R·G·B·A 0–3).
        uint8 mask = 0;
        bool vector = false;
        // 처음 값을 잡았는지다(첫 적용·brush 교체 때 잡는다).
        bool captured = false;
        double original[material::MaterialParameterComponents]{};
        float next[material::MaterialParameterComponents]{};
    };
    Result<void> Bind(ObjectRegistry& objects, Application& app, UserWidget& owner,
                      const WidgetAnimation& clip, WidgetAnimationPlayback&& options,
                      const SharedPtr<UserWidgetAnimation>& self) noexcept;
    Result<void> Schedule() noexcept;
    // 머티리얼 채널을 기록에 잇는다((대상, 파라미터)마다 기록 하나 — 기록 번호를 돌려준다).
    Result<usize> BindMaterial(ObjectRegistry& objects, usize targetIndex,
                               const WidgetAnimationTrack& track) noexcept;
    Result<void> Apply(bool restore) noexcept;
    Result<void> Sample(bool restore) noexcept;
    // 끝까지 가는 되돌리기다(41.13절 5항 — 첫 오류를 돌려준다).
    Result<void> Restore() noexcept;
    // 기록의 brush를 위젯의 지금 머티리얼에 맞추고 처음 값을 잡는다.
    Result<void> ResolveMaterial(MaterialTarget& record, Widget& widget) noexcept;
    // values의 mask 칸을 brush에 넣는다(벡터는 나머지 칸을 지금 값 그대로 둔다).
    static Result<void>
    WriteMaterial(const MaterialTarget& record, MaterialBrush& brush,
                  const float (&values)[material::MaterialParameterComponents]) noexcept;
    // 처음 값을 그 brush에 되돌린다(Destroyed는 Warning — 값은 인스턴스에 들어갔다).
    Result<void> RestoreMaterial(const MaterialTarget& record, MaterialBrush& brush) noexcept;
    void Begin() noexcept;
    void End(WidgetAnimationEnd reason) noexcept;
    void OnFrame(double delta) noexcept;

    Array<Target> targets_;
    Array<Channel> channels_;
    Array<MaterialTarget> materials_;
    ObjectRegistry* objects_ = nullptr;
    WeakPtr<Application*> app_;
    WeakPtr<Element> root_;
    WeakPtr<UserWidgetAnimation> self_;
    WeakPtr<UserWidgetAnimationSet> set_;
    SharedPtr<UiTimer> timer_;
    WidgetAnimationPlayback options_;
    WidgetAnimationStatus status_ = WidgetAnimationStatus::Queued;
    double time_ = 0;
    double duration_ = 0;
    uint64 remainingLegs_ = 0;
    bool reversed_ = false;
    bool started_ = false;
    bool applying_ = false;
    bool applied_ = false;
    bool stopRequested_ = false;
};

} // namespace rocks::ui
