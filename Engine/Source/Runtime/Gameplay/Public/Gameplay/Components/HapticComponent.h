#pragma once

#include <Attenuation/ShapeAttenuationSettings.h>
#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Gameplay/WorldHapticPlayer.h>
#include <InputActions/Haptics/HapticAttenuation.h>
#include <InputActions/Haptics/HapticEffect.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/Event.h>
#include <Object/SoftObjectRef.h>
#include <World/SceneComponent.h>

namespace rocks {

class GameplayWorldSubsystem;
struct ComponentAssetReady;

// 월드의 한 자리에서 나는 게임패드 진동이다(UE UForceFeedbackComponent — Docs/Design/InputActions
// 10.3절). 가까이 있는 플레이어의 패드는 세게, 먼 플레이어의 패드는 약하게 떤다. 게임이 시작된 게임
// World에서만 재생한다.
//
// 사용 예(폭발하는 통 — 레벨에 놓고 에셋을 고른 뒤 autoActivate를 끈다):
//   (void)world.With<HapticComponent>(rumble, [](HapticComponent& haptic) noexcept {
//       return haptic.Play();
//   });
//
// 재생 중에 세기와 감쇠 필드를 바꾸면 바로 듣는다. 재생 상태는 복제하지 않는다. 여러 컴퓨터에서
// 나야 하면 저마다에서 부른다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Haptic", Category = "Gameplay")
class ROCKS_GAMEPLAY_API HapticComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit HapticComponent(Allocator& allocator) noexcept;

    // OnStart에서 재생한다.
    ROCKS_PROPERTY(Edit, Category = "Activation",
                   Help = "Play the effect when the component starts.")
    bool autoActivate = true;
    // 꺼지면(OnDisable) 재생을 멈춘다.
    ROCKS_PROPERTY() bool stopOnDisable = true;
    // 끝까지 가거나 멈추면 컴포넌트를 파괴한다. 끝 알림 안에서 다시 재생했으면 남긴다.
    ROCKS_PROPERTY() bool autoDestroy = false;
    // 참이면 컴포넌트가 사라질 때 진동도 멈춘다. 거짓이면 한 번짜리는 그 자리에서 끝까지
    // 낸다(반복은 언제나 멈춘다).
    ROCKS_PROPERTY() bool stopWhenOwnerDestroyed = false;
    ROCKS_PROPERTY(Edit, Category = "Force Feedback",
                   Help = "Repeat the effect until it is stopped.")
    bool looping = true;
    ROCKS_PROPERTY(Edit, Category = "Force Feedback",
                   Help = "Play at normal speed while the time scale of the world changes.")
    bool ignoreTimeDilation = false;
    // 0보다 작거나 비유한 값은 0으로 친다.
    ROCKS_PROPERTY(Edit, Category = "Force Feedback", Min = 0,
                   Help = "Scale of the effect strength.")
    float intensityMultiplier = 1.0f;
    // 참이면 감쇠 에셋 대신 attenuationOverrides를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Attenuation",
                   Help = "Use the values below instead of an attenuation asset.")
    bool overrideAttenuation = false;
    ROCKS_PROPERTY(Edit, Category = "Attenuation", EnableIf = "overrideAttenuation")
    ShapeAttenuationSettings attenuationOverrides;

    // 재생이 끝까지 갔거나, Stop을 불렀거나, 다시 재생하느라 멈췄다(UE OnForceFeedbackFinished).
    // 컴포넌트가 사라질 때와 시작하지 못한 재생에는 오지 않는다. 받는 함수가 컴포넌트를 파괴하거나
    // 다시 재생해도 된다.
    ROCKS_PROPERTY(Category = "Force Feedback", ScriptAssignable) Event<> playbackFinished;

    // startTime초 자리부터 재생한다. 재생 중이면 먼저 멈춘다. 에셋을 로드하는 중이면 성공하고,
    // 로드가 끝나면 재생한다. 오류: 음수·비유한 startTime, 효과 없음, 잘못된 attenuationOverrides는
    // InvalidArgument, 에셋을 읽지 못했거나 게임이 시작된 게임 World가 아니면 NotReady, 할당 실패.
    Result<void> Play(float startTime = 0.0f) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "Play") Result<void> ScriptPlay() noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "PlayFrom")
    Result<void> ScriptPlayFrom(float startTime) noexcept;
    // 멈춘다(없으면 할 일 없음). 로드를 기다리는 재생은 취소한다.
    ROCKS_FUNCTION(ScriptCallable) void Stop() noexcept;
    // 재생 중이거나 로드를 기다리는 재생이 있다.
    ROCKS_FUNCTION(Pure, ScriptCallable) bool IsPlaying() const noexcept;

    // 오류: 음수와 비유한 값은 InvalidArgument(그대로).
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetIntensityMultiplier(float value) noexcept;

    // 낼 효과 에셋을 정한다(UE SetForceFeedbackEffect). 재생 중이면 새 효과로 처음부터 다시 한다.
    // 빈 참조면 멈춘다. 오류: 할당 실패(그대로).
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetEffectAsset(const SoftObjectRef<input::HapticEffectAsset>& asset) noexcept;
    const SoftObjectRef<input::HapticEffectAsset>& EffectAsset() const noexcept {
        return effectAsset_;
    }

    // 코드로 만든 효과의 사본을 쓴다. 에셋 참조는 비운다. 저장하지 않으므로 컴포넌트를 다시 만들면
    // 사라진다. 재생 중이면 처음부터 다시 한다. 오류: id 0과 비우지 않은 커브 slot은
    // InvalidArgument, 할당 실패(모두 그대로).
    Result<void> SetEffect(const input::HapticEffect& effect) noexcept;

    // 감쇠 에셋을 정한다. 재생 중인 진동에는 로드가 끝나면 쓴다. 빈 참조면 거리와 상관없이 같은
    // 세기다. overrideAttenuation은 바꾸지 않는다. 오류: 할당 실패(그대로).
    ROCKS_FUNCTION(ScriptCallable)
    Result<void> SetAttenuationAsset(const SoftObjectRef<input::HapticAttenuation>& asset) noexcept;
    const SoftObjectRef<input::HapticAttenuation>& AttenuationAsset() const noexcept {
        return attenuationAsset_;
    }

    // attenuationOverrides를 바꾸고 overrideAttenuation을 켠다(UE AdjustAttenuation). 재생 중인
    // 진동에도 바로 쓴다. 오류: ValidateShapeAttenuation이 거부하는 값은 InvalidArgument, 할당
    // 실패(모두 그대로).
    Result<void> AdjustAttenuation(const ShapeAttenuationSettings& settings) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 에디터 뷰포트의 표시다(Docs/Design/InputActions 10.7절). 자동으로 재생하지 않는 진동의
    // 아이콘은 회색이다. 고르면 감쇠 모양을 그린다. 감쇠가 없거나 에셋을 다 읽기 전에는 없다.
    AssetId EditorSprite() const noexcept override;
    Color EditorSpriteTint() const noexcept override;
    void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept override;
#endif

    // 에셋 로드를 기다리는 중이다.
    bool IsAssetLoadPending() const noexcept;

    bool IsReadyToStart() const noexcept override;
    void OnStart() noexcept override;
    void OnDisable() noexcept override;

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;

private:
    friend class WorldHapticPlayer;

    // 재생 목록이 부른다.
    //
    // 지금 값과 자리를 source에 쓴다(감쇠는 빼고 — AttenuationAt).
    void ReadPlayingSource(WorldHapticSource& source) const noexcept;
    // location에서의 감쇠다. 감쇠가 없으면 1, 계산할 수 없는 값이면 0이다.
    float AttenuationAt(const Vec3d& location) const noexcept;
    void OnPlaybackFinished(WorldHapticId id) noexcept;

    // World의 재생 목록이다(없는 World면 null).
    WorldHapticPlayer* Player() const noexcept;
    // 컴포넌트나 게임이 끝나는 중이거나 게임이 시작되지 않았다. 재생하지도 알리지도 않는다.
    bool IsEnding() const noexcept;
    bool IsEffectLoading() const noexcept;
    // 감쇠 에셋 때문에 재생을 미뤄야 한다.
    bool IsAttenuationLoading() const noexcept;
    // 재생을 놓고 참을 돌려준다(없으면 거짓). 알림은 부른 쪽이 한다.
    bool TakePlayback() noexcept;
    Result<void> StartPlayback(float startTime) noexcept;
    // 재생이 끝난 뒤의 차례다: 알림(notify면) → autoDestroy.
    void FinishPlayback(bool notify) noexcept;
    // 기다리던 재생이 있고 로드가 끝났으면 재생한다.
    void PlayAfterLoad() noexcept;
    // 효과를 바꾸기 전에 재생 중이었으면 처음부터 다시 한다. 자신을 파괴할 수 있다.
    void ReplayAfterChange(bool replay) noexcept;
    // 지금 감쇠를 읽지 못했다. 이대로 내면 월드 어디서나 최대로 떤다.
    bool IsAttenuationMissing() const noexcept;
    // 컴포넌트가 사라질 때 재생 목록에 남긴다.
    void LeavePlayback() noexcept;
    // 읽은 감쇠를 쓴다. 읽지 못했으면(빈 값) 그것이 필요한 재생을 멈춘다.
    void ApplyAttenuation(SharedPtr<const ShapeAttenuationSettings> attenuation) noexcept;
    void RequestEffect() noexcept;
    void RequestAttenuation() noexcept;
    // 에셋 필드의 Apply다(리플렉션 쓰기·undo).
    void RestartEffectLoad() noexcept;
    void RestartAttenuationLoad() noexcept;
    static void OnEffectReady(const ComponentAssetReady& ready) noexcept;
    static void OnAttenuationReady(const ComponentAssetReady& ready) noexcept;

    ROCKS_PROPERTY(ReadOnly, Apply = "RestartEffectLoad", Name = "effect", Edit,
                   Category = "Force Feedback", DisplayName = "Force Feedback Effect",
                   Help = "Effect the component plays.")
    SoftObjectRef<input::HapticEffectAsset> effectAsset_;
    ROCKS_SETTER(AssignEffectAsset, effectAsset_)
    ROCKS_PROPERTY(ReadOnly, Apply = "RestartAttenuationLoad", Name = "attenuation", Edit,
                   Category = "Attenuation", DisplayName = "Attenuation Settings",
                   Help = "How the strength changes with distance. Without it, every player feels "
                          "the full strength.")
    SoftObjectRef<input::HapticAttenuation> attenuationAsset_;
    ROCKS_SETTER(AssignAttenuationAsset, attenuationAsset_)

    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    // 재생할 효과와, 에셋에서 온 값인지다.
    ROCKS_NATIVE() SharedPtr<const input::HapticEffect> effect_;
    ROCKS_NATIVE() bool effectFromAsset_ = false;
    // 읽은 감쇠 에셋이다. 새 에셋을 로드하는 동안은 앞의 것이 남는다.
    ROCKS_NATIVE() SharedPtr<const ShapeAttenuationSettings> attenuation_;
    ROCKS_NATIVE() WorldHapticId playback_ = InvalidWorldHapticId;
    // 로드를 기다리는 재생과 그 시작 시각이다.
    ROCKS_NATIVE() bool awaiting_ = false;
    ROCKS_NATIVE() float awaitingStart_ = 0.0f;
};

} // namespace rocks
