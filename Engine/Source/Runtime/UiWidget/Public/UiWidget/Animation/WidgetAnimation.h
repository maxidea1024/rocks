#pragma once

#include <Object/ObjectRegistry.h>
#include <UiWidget/Animation/WidgetAnimationClock.h>
#include <UiWidget/Animation/WidgetAnimationTrack.h>

namespace rocks::ui {

// 여러 위젯의 불투명도와 렌더 변환 곡선을 담는 직렬화 가능한 애니메이션이다.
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
    // 변환·불투명도 채널 트랙을 두거나 곡선을 바꾼다. 오류: 머티리얼 채널·범위 밖·빈 곡선
    // InvalidArgument.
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
    Span<const WidgetAnimationTrack> Tracks() const noexcept;

private:
    friend class WidgetAsset;
    // 검사한 트랙을 더하거나 같은 정체의 곡선을 바꾼다.
    Result<void> StoreTrack(Guid target, WidgetAnimationChannel channel, Name parameter,
                            const TangentCurve& curve) noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "stableId") Guid stableId_ {};
    ROCKS_PROPERTY(ReadOnly, Name = "duration") float duration_ = 1;
    ROCKS_PROPERTY(ReadOnly, Name = "clock")
    WidgetAnimationClock clock_ = WidgetAnimationClock::Real;
    ROCKS_PROPERTY(ReadOnly, Name = "tracks") Array<WidgetAnimationTrack> tracks_;
};

} // namespace rocks::ui
