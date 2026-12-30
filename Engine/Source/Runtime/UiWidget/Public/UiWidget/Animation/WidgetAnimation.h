#pragma once

#include <Object/ObjectRegistry.h>
#include <UiWidget/Animation/WidgetAnimationClock.h>
#include <UiWidget/Animation/WidgetAnimationEventKey.h>
#include <UiWidget/Animation/WidgetAnimationTrack.h>

namespace rocks::ui {

// 여러 위젯의 불투명도·렌더 변환·머티리얼 파라미터·여백·색·보이기 곡선과 이벤트 키를 담는
// 직렬화 가능한 애니메이션이다.
// 같은 정의를 여러 UserWidget에서 재생할 수 있다. 재생 시 곡선을 복사하므로 편집 중인
// 정의를 바꿔도 이미 실행 중인 인스턴스의 시간과 바인딩은 유지된다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API WidgetAnimation final : public Object {
    ROCKS_GENERATED_BODY()
public:
    explicit WidgetAnimation(Allocator& allocator) noexcept;
    Result<void> SetDuration(float seconds) noexcept;
    float Duration() const noexcept;
    // 시간을 재는 시계다(53.6.1절 4항 — 기본 Real). 범위 밖 값은 InvalidArgument다. 재생 중인
    // 인스턴스는 시작 때 잡은 시계를 그대로 쓴다.
    Result<void> SetClock(WidgetAnimationClock clock) noexcept;
    WidgetAnimationClock Clock() const noexcept;
    Guid StableId() const noexcept;
    // 변환·불투명도·보이기 채널 트랙을 두거나 곡선을 바꾼다. 오류: 머티리얼·속성 채널·범위 밖·빈
    // 곡선 InvalidArgument, 보이기 키가 Constant 보간이 아니거나 WidgetVisibility 정수가 아니면
    // InvalidArgument(53.6.2절 3항).
    Result<void> SetTrack(Guid target, WidgetAnimationChannel channel,
                          const TangentCurve& curve) noexcept;
    // 대상 위젯 동적 머티리얼의 파라미터 트랙을 두거나 곡선을 바꾼다(Docs/Design/UiToolkit 41.13절
    // — 정체는 target·channel·parameter). parameter는 이 애니메이션 Registry pool의 토큰이다.
    // 오류: 머티리얼 채널이 아니거나 이름 None·빈 곡선 InvalidArgument, 같은 대상·파라미터에
    // Scalar와 Vector 채널을 섞으면 TypeMismatch.
    //
    // 사용 예:
    //   (void)clip.SetMaterialTrack(imageId, WidgetAnimationChannel::MaterialScalar, glowName,
    //   curve);
    Result<void> SetMaterialTrack(Guid target, WidgetAnimationChannel channel, Name parameter,
                                  const TangentCurve& curve) noexcept;
    // 위젯(slot이면 그 slot)의 여백·색 속성 칸 트랙을 두거나 곡선을 바꾼다(Docs/Design/UiToolkit/
    // 53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.2절 2항 — 정체는 target·slot·channel·property).
    // property는 이 애니메이션 Registry pool의 토큰이다(예: "padding"·"tint"). 속성이 대상에
    // 있는지는 에셋 Compile(RUI1018)이나 재생 시작(NotFound·TypeMismatch)이 본다. 오류: 속성 채널이
    // 아니거나 이름 None·빈 곡선 InvalidArgument, 같은 속성에 여백과 색 채널을 섞으면 TypeMismatch.
    //
    // 사용 예:
    //   (void)clip.SetPropertyTrack(textId, false, WidgetAnimationChannel::ColorA, tintName, fade);
    //   (void)clip.SetPropertyTrack(textId, true, WidgetAnimationChannel::MarginLeft, paddingName,
    //   slide);
    Result<void> SetPropertyTrack(Guid target, bool slot, WidgetAnimationChannel channel,
                                  Name property, const TangentCurve& curve) noexcept;
    Span<const WidgetAnimationTrack> Tracks() const noexcept;
    // 이벤트 키를 시간 순 자리에 넣는다(Docs/Design/UiToolkit/53-Ut6Completion/
    // 53.06-Uh2Design.ko.md 53.6.3절 — UE 이벤트 트랙). 같은 시각 키는 넣은 순서로 둔다. 함수는
    // 재생 위젯(controller)의 매개변수·반환 값 없는 멤버 함수이고, 있는지는 에셋
    // Compile(RUI1019)이나 재생 시작(NotFound·InvalidArgument)이 본다. 길이 밖 키도 그때
    // InvalidArgument다. 트랙 없이 키만 있는 애니메이션도 재생할 수 있다. 오류: 시각이 유한하지
    // 않거나 음수, 빈 함수 id면 InvalidArgument.
    //
    // 사용 예:
    //   (void)clip.AddEventKey(0.5f, playClickId);
    Result<void> AddEventKey(float time, Guid function) noexcept;
    // index 키를 지운다(범위 밖 InvalidArgument).
    Result<void> RemoveEventKey(usize index) noexcept;
    // 키다(시간 오름차순).
    Span<const WidgetAnimationEventKey> EventKeys() const noexcept;
    // 앞으로·뒤로 재생에서 키를 낼지다(UE bFireEventsWhenForwards·Backwards — 기본 둘 다 참).
    void SetEventDirections(bool forward, bool backward) noexcept;
    bool FiresEventsForward() const noexcept;
    bool FiresEventsBackward() const noexcept;

private:
    friend class WidgetAsset;
    // 검사한 트랙을 더하거나 같은 정체의 곡선을 바꾼다.
    Result<void> StoreTrack(Guid target, WidgetAnimationChannel channel, Name parameter,
                            const TangentCurve& curve, bool slot = false) noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "stableId") Guid stableId_ {};
    ROCKS_PROPERTY(ReadOnly, Name = "duration") float duration_ = 1;
    ROCKS_PROPERTY(ReadOnly, Name = "clock")
    WidgetAnimationClock clock_ = WidgetAnimationClock::Real;
    ROCKS_PROPERTY(ReadOnly, Name = "tracks") Array<WidgetAnimationTrack> tracks_;
    ROCKS_PROPERTY(ReadOnly, Name = "events") Array<WidgetAnimationEventKey> events_;
    ROCKS_PROPERTY(ReadOnly, Name = "eventsForward") bool eventsForward_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "eventsBackward") bool eventsBackward_ = true;
};

} // namespace rocks::ui
