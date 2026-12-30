#pragma once

#include <Core/Math/Vector4.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Materials/MaterialBrush.h>
#include <UiWidget/Animation/WidgetAnimation.h>
#include <UiWidget/Animation/WidgetAnimationEvent.h>
#include <UiWidget/Core/WidgetTransform.h>

namespace rocks::ui {

class UserWidget;
class UserWidgetAnimationSet;
class WidgetAnimationScheduler;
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
    // 재생의 사용자 tag다(UE UserTag — Docs/Design/UiToolkit/53-Ut6Completion/53.06-Uh2Design.ko.md
    // 53.6.1절 5항). 사건 결합은 tag가 None이거나 이 값과 같을 때 불린다.
    Name userTag{};
    Delegate<void()> onStarted{};
    Delegate<void(WidgetAnimationEnd)> onEnded{};
};

// 재생 한 번의 제어 핸들이다. 호출자가 핸들을 놓아도 UserWidget이 종료까지 소유한다.
// 재생은 Application마다 하나인 일괄 평가기가 프레임마다 함께 진행·평가한다(53.6.1절 1항 — UE
// UUMGSequenceTickManager). 시간은 애니메이션의 시계(WidgetAnimation::Clock)로 흐른다. 재생
// 위젯이 트리 밖이거나 보이지 않는 프레임은 진행하지 않는다.
// 머티리얼 채널은 대상 위젯의 AnimatedMaterial()에 값을 넣는다(Docs/Design/UiToolkit 41.13절):
// 위젯에 동적 머티리얼이 없으면 재생 시작이 NotReady, 파라미터가 없으면 NotFound, 종류가 다르면
// TypeMismatch, 이름 pool이 다르면 WrongContext다. 재생 중 위젯이 brush를 바꾸면 새 brush에서
// 파라미터를 다시 찾는다.
// 속성 채널(여백·색)은 대상 위젯이나 그 slot의 속성 테이블 항목에 (대상, 속성)마다 프레임당 한 번
// 쓴다(Docs/Design/UiToolkit/53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.2절): 테이블에 없으면 재생
// 시작이 NotFound, slot 트랙인데 slot이 없으면 NotFound, 여백·색 종류가 다르면 TypeMismatch다.
// 보이기 채널은 평가 값을 반올림해 SetVisibility로 넣는다. 재생 위젯 자신을 숨기면 그 재생은 다시
// 보일 때까지 진행하지 않는다(UE와 같다).
// 이벤트 키는 진행이 지난 구간의 키마다 재생 위젯의 함수를 한 번 부른다(Docs/Design/UiToolkit/
// 53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.3절 — 앞으로 (이전, 지금], 뒤로 [지금, 이전), 첫
// 평가와 seek 뒤 첫 평가는 시작 시각 포함). 순서는 평가 → Started → 키 → Finished다. 함수가 없거나
// 규칙(멤버, 매개변수·반환 값 없음)을 어기면 재생 시작이 NotFound·InvalidArgument다. Seek·Stop·
// Pause는 키를 내지 않는다.
class ROCKS_UIWIDGET_API UserWidgetAnimation final {
public:
    explicit UserWidgetAnimation(Allocator& allocator) noexcept;
    WidgetAnimationStatus Status() const noexcept;
    float CurrentTime() const noexcept;
    bool IsReversed() const noexcept;
    Result<void> Pause() noexcept;
    Result<void> Resume() noexcept;
    // 멈추고 onEnded(Stopped)와 Finished 결합을 부른다(UE Stop).
    void Stop() noexcept;
    Result<void> Reverse() noexcept;
    Result<void> Seek(float seconds) noexcept;
    Result<void> SetSpeed(float speed) noexcept;
    // 고정 시간 시뮬레이션도 같은 시간 경계·보간·종료 경로를 사용할 수 있다(시계와 무관하게
    // deltaSeconds만큼 진행하고 바로 평가·종료한다).
    Result<void> Advance(double deltaSeconds) noexcept;
    // 재생의 사용자 tag다(WidgetAnimationPlayback::userTag — 바꾸면 그 뒤 사건부터 쓴다).
    Name UserTag() const noexcept;
    void SetUserTag(Name tag) noexcept;

private:
    friend class UserWidget;
    friend class WidgetAnimationScheduler;
    // 일괄 평가기 진행 단계의 결과다.
    enum class Step : uint8 {
        // 이번 프레임에 진행하지 않았다(일시 정지·트리 밖·보이지 않음·간격 0).
        Idle,
        // 시작 전 첫 평가다(평가 뒤 Begin).
        First,
        Moved,
        Finished
    };
    struct Target {
        ObjectHandle handle{};
        WidgetTransform original{}, next{};
        float originalOpacity = 1, nextOpacity = 1;
        uint8 mask = 0;
        // 보이기 채널이 있는지와 그 처음·다음 값이다(53.6.2절 3항).
        bool visibility = false;
        Visibility originalVisibility = Visibility::Visible;
        Visibility nextVisibility = Visibility::Visible;
    };
    struct Channel {
        explicit Channel(Allocator& allocator) noexcept : curve(allocator) {
        }

        usize target = 0;
        // 머티리얼 채널의 materials_ 번호다.
        usize material = 0;
        // 속성 채널의 properties_ 번호다.
        usize propertyRecord = 0;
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
    // 한 진행이 지난 키 구간이다(Docs/Design/UiToolkit/53-Ut6Completion/53.06-Uh2Design.ko.md
    // 53.6.3절 2항 — 초 단위 [low, high]와 양 끝 포함 여부, 지난 방향).
    struct EventWindow {
        double low = 0;
        double high = 0;
        bool lowInclusive = true;
        bool highInclusive = true;
        bool forward = true;
    };

    // 한 진행이 기록하는 구간의 최대 수다(처음 구간과 마지막 구간).
    static constexpr usize MaxEventWindows = 2;
    // 값 칸 넷인 속성(여백·색)의 칸 수다.
    static constexpr uint32 PropertyComponents = 4;
    // (값 객체, 속성)마다 하나인 속성 기록이다(53.6.2절 2항 — 같은 속성의 칸 넷은 쓰기 한 번).
    // owner는 대상 위젯이거나 그 slot이다. read·write는 속성 테이블 접근자다.
    struct PropertyTarget {
        ObjectHandle owner{};
        Name name{};
        Result<Vec4> (*read)(ObjectRegistry&, ObjectHandle) noexcept = nullptr;
        Result<void> (*write)(ObjectRegistry&, ObjectHandle, Vec4) noexcept = nullptr;
        // 애니메이션하는 값 칸이다(0–3).
        uint8 mask = 0;
        float original[PropertyComponents]{};
        float next[PropertyComponents]{};
    };
    Result<void> Bind(ObjectRegistry& objects, Application& app, UserWidget& owner,
                      const WidgetAnimation& clip, WidgetAnimationPlayback&& options,
                      const SharedPtr<UserWidgetAnimation>& self) noexcept;
    // 시계 소스를 잡는다(Real이 아니고 소스가 없으면 NotReady와 Warning — 53.6.1절 4항).
    Result<void> BindClock(WidgetAnimationClock clock) noexcept;
    // 이번 프레임의 시계 간격이다(Real은 realDelta). 소스가 빠지면 NotReady다.
    Result<double> ClockDelta(double realDelta) noexcept;
    // 재생 위젯이 appRoot 아래에 있고 보이는지다(UE IsVisible).
    bool CanAdvance(const Element& appRoot) const noexcept;
    // 시간만 delta만큼 옮긴다(평가하지 않는다).
    Result<Step> Progress(double delta) noexcept;
    // 콜백 없이 끝낸다(해체·Application 종료 — restoreState면 되돌린다, 53.6.1절 3항).
    void Cancel() noexcept;
    // 사건 결합을 부른다(재생 목록의 결합 중 이 애니메이션·사건·tag에 맞는 것).
    void Notify(WidgetAnimationEvent event) noexcept;
    // from에서 to로 지난 구간을 기록한다(forward는 지난 방향, 양 끝 포함 여부). 방향 플래그가 꺼진
    // 방향은 기록하지 않는다(기록했는지를 돌려준다).
    bool RecordEventWindow(double from, double to, bool forward, bool includeFrom,
                           bool includeTo) noexcept;
    // 기록한 구간의 키 함수를 시간 순(뒤로는 역순)으로 부른다(평가·Started 뒤, Finished 앞 —
    // 53.6.3절 5항). 시작 전 재생은 내지 않고, 재생이 끝나면 남은 키는 버린다. 호출 실패는
    // Warning이다. 키 함수가 재생 제어(Seek·Reverse·Pause·Resume)를 바꿨으면 false다(끝나는
    // 프레임이면 부르는 쪽이 Finished를 내지 않고 다음 프레임에 새 상태로 이어 간다).
    bool FireEvents() noexcept;
    // 머티리얼 채널을 기록에 잇는다((대상, 파라미터)마다 기록 하나 — 기록 번호를 돌려준다).
    Result<usize> BindMaterial(ObjectRegistry& objects, usize targetIndex,
                               const WidgetAnimationTrack& track) noexcept;
    // 속성 채널을 기록에 잇는다((값 객체, 속성)마다 기록 하나 — 기록 번호를 돌려준다). 오류:
    // 테이블에 없음·slot 없음 NotFound, 여백·색 종류 다름 TypeMismatch, 같은 칸 AlreadyExists.
    Result<usize> BindProperty(ObjectRegistry& objects, usize targetIndex,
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
    // record가 애니메이션하는 칸은 values, 나머지 칸은 current인 값이다.
    static Vec4 MergedPropertyValue(const PropertyTarget& record, Vec4 current,
                                    const float (&values)[PropertyComponents]) noexcept;
    // 처음 값을 그 brush에 되돌린다(Destroyed는 Warning — 값은 인스턴스에 들어갔다).
    Result<void> RestoreMaterial(const MaterialTarget& record, MaterialBrush& brush) noexcept;
    void Begin() noexcept;
    void End(WidgetAnimationEnd reason) noexcept;
    // 상태를 끝내고 자원을 놓는다(콜백은 부르는 쪽이 정한다). restore면 값을 되돌린다.
    bool Finish(bool restore) noexcept;

    Array<Target> targets_;
    Array<Channel> channels_;
    Array<MaterialTarget> materials_;
    Array<PropertyTarget> properties_;
    // 재생 시작 때 복사한 이벤트 키다(시간 오름차순).
    Array<WidgetAnimationEventKey> events_;
    EventWindow windows_[MaxEventWindows]{};
    usize windowCount_ = 0;
    // 키 함수를 부를 재생 위젯이다.
    ObjectHandle owner_{};
    ObjectRegistry* objects_ = nullptr;
    WeakPtr<Application*> app_;
    WeakPtr<Element> root_;
    WeakPtr<UserWidgetAnimation> self_;
    WeakPtr<UserWidgetAnimationSet> set_;
    WeakPtr<WidgetAnimationScheduler> scheduler_;
    WidgetAnimationPlayback options_;
    // 애니메이션 stable ID다(사건 결합을 찾는다).
    Guid animation_{};
    UiClock clock_ = UiClock::Real;
    SharedPtr<UiClockSource> clockSource_;
    // 시계 소스에서 지난번 읽은 초다(clockRead_가 거짓이면 다음 읽기가 기준만 잡는다).
    double clockLast_ = 0;
    bool clockRead_ = false;
    bool clockWarned_ = false;
    WidgetAnimationStatus status_ = WidgetAnimationStatus::Queued;
    double time_ = 0;
    double duration_ = 0;
    uint64 remainingLegs_ = 0;
    bool reversed_ = false;
    bool started_ = false;
    bool applying_ = false;
    bool applied_ = false;
    bool stopRequested_ = false;
    bool eventsForward_ = true;
    bool eventsBackward_ = true;
    // 다음 구간이 시작 시각을 포함하는지다(첫 평가와 seek 뒤 첫 평가 — 53.6.3절 2항).
    bool includeNextStart_ = true;
    // 재생 제어(Seek·Reverse·Pause·Resume)가 바뀔 때마다 는다(키 함수가 끝나는 프레임을 바꿨는지
    // 본다).
    uint32 control_ = 0;
};

} // namespace rocks::ui
