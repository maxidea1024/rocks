#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Gameplay/Camera/CameraModifier.h>
#include <Gameplay/Camera/Shakes/CameraShakeDefinition.h>
#include <Gameplay/Camera/Shakes/CameraShakeHandle.h>
#include <Gameplay/Camera/Shakes/CameraShakePattern.h>
#include <Gameplay/Camera/Shakes/CameraShakeStartParams.h>
#include <World/Actor.h>
#include <World/Camera/CameraComponent.h>
#include <World/PostProcess/PostProcessSettings.h>
#include <World/PostProcess/PostProcessVolumeBlending.h>

namespace rocks {

class CameraShakeModifier;
class World;

// 카메라 결과다(UE FMinimalViewInfo의 일부, Docs/Design/EngineRuntime 20.6절·37.2절). 위치는 cm,
// 회전은 도, fov는 수평 도(UE DefaultFOV 90).
struct ROCKS_GAMEPLAY_API CameraView {
    static constexpr double DefaultFov = 90.0;

    Vec3d location;
    Rotator<double> rotation;
    double fov = DefaultFov;
    // view target의 CameraComponent가 정한 투영·직교 폭·종횡비다(없으면 CameraDirector 기본 —
    // 37.2절).
    CameraProjection projection = CameraProjection::Perspective;
    double orthoWidth = CameraComponent::DefaultOrthoWidth;
    double aspectRatio = CameraComponent::DefaultAspectRatio;
    bool constrainAspectRatio = false;
    // 이 view가 이전 view와 이어지지 않는다(렌더러는 시간 누적을 버린다 — 37.6절).
    bool cameraCut = false;
    // view target CameraComponent의 off-center 투영 오프셋·near clip(0 이하면 전역)이다(37.11.5절).
    Vec2d offCenterProjectionOffset;
    double perspectiveNearClipPlane = CameraViewInfo::DefaultPerspectiveNearClipPlane;
    // 카메라 후처리 층이다(UE FMinimalViewInfo PostProcessSettings·PostProcessBlendWeight —
    // Renderer 51.9.4절). 표지가 켜진 필드만 볼륨 위에 섞인다. postProcessSource는 텍스처·커브를
    // 가진 CameraComponent다. OnModifyCamera·OnUpdateView가 고칠 수 있다.
    PostProcessSettings postProcessSettings;
    float postProcessBlendWeight = 1.0f;
    ObjectHandle postProcessSource;

    // other 쪽으로 weight만큼 섞는다(UE BlendViewInfo — 37.2절): 위치·fov·직교 폭·종횡비·
    // off-center 오프셋·near clip은 선형, 회전은 성분마다 짧은 쪽(결과는 감지 않는다),
    // constrainAspectRatio는 OR, projection·cameraCut·후처리는 그대로다(전환 중 후처리는
    // CameraDirector가 들어오는 쪽을 층으로 쌓는다 — 37.4.1절).
    void Blend(const CameraView& other, double weight) noexcept;
};

// view target 전환 blend 함수다(UE EViewTargetBlendFunction — 37.3절).
enum class ViewTargetBlendFunction : uint8 {
    Linear,
    Cubic,
    EaseIn,
    EaseOut,
    EaseInOut,
    PreBlended,
};

// view target 전환 인자다(UE FViewTargetTransitionParams — 37.3절).
struct ROCKS_GAMEPLAY_API ViewTargetBlend {
    static constexpr double DefaultBlendExp = 2.0;

    // 초. 0 이하(비유한 포함)면 바로 바꾼다.
    double blendTime = 0.0;
    ViewTargetBlendFunction blendFunction = ViewTargetBlendFunction::Cubic;
    // EaseIn·EaseOut·EaseInOut의 지수다.
    double blendExp = DefaultBlendExp;
    // 참이면 나가는 대상을 전환 시작 때 view에 고정한다.
    bool lockOutgoing = false;

    // 경과 비율 t(0–1)에서의 blend 비율이다(UE DoUpdateCamera — EaseOut은 t^(1/exp)).
    double Alpha(double t) const noexcept;
};

// 카메라 쪽 후처리 층을 카메라 자기 설정의 앞에 섞을지 뒤에 섞을지다(UE EViewTargetBlendOrder).
enum class PostProcessLayerOrder : uint8 {
    // 볼륨 위, 카메라 설정 아래다. 카메라가 켠 필드가 이긴다.
    Base,
    // 카메라 설정 위다.
    Override,
};

// 플레이어 카메라다(UE APlayerCameraManager, Docs/Design/EngineRuntime 20.6절·37장).
// PlayerController가 만들고(Owner = PlayerController) 함께 파괴한다. LateUpdate 시작 엔진 단계
// CameraUpdate에서 UpdateCamera가 view target으로 결과를 만든다(pause 중에는 엔진 단계가 돌지
// 않는다). view target 전환 blend, camera modifier, 시점 제한, 화면 fade, camera cut을 맡는다.
//
// 사용 예:
//   ViewTargetBlend blend;
//   blend.blendTime = 1.0;
//   blend.blendFunction = ViewTargetBlendFunction::EaseInOut;
//   director.SetViewTarget(door, blend);                          // 1초 동안 문으로
//   director.StartCameraFade(0.0, 1.0, 0.5, LinearColor(0.0f, 0.0f, 0.0f)); // 검게
//   auto zoom = director.AddNewCameraModifier<ZoomModifier>();
//   // 파생 — 결과 고치기:
//   void OnUpdateView(CameraView& view) noexcept override { view.fov = 75.0; }
//
// 스레드: World의 게임 스레드 전용이다.
// 레벨에 직접 놓지 않는다(NotPlaceable — UE APlayerCameraManager notplaceable, 배치 목록에서
// 빠진다).
ROCKS_CLASS(WorldOnly, NotPlaceable)
class ROCKS_GAMEPLAY_API CameraDirector : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // 37.2절 기본값(UE PlayerCameraManager 생성자).
    static constexpr double DefaultAspectRatio = 1.33333;
    static constexpr double DefaultOrthoWidth = 512.0;
    // 37.5절 시점 제한 기본(UE ViewPitchMin 등).
    static constexpr double DefaultViewPitchMin = -89.9;
    static constexpr double DefaultViewPitchMax = 89.9;
    static constexpr double DefaultViewYawMin = 0.0;
    static constexpr double DefaultViewYawMax = 359.999;
    static constexpr double DefaultViewRollMin = -89.9;
    static constexpr double DefaultViewRollMax = 89.9;

    explicit CameraDirector(Allocator& allocator) noexcept;
    ~CameraDirector() noexcept override;

    // --- view target(37.3절) ---

    // 보는 대상이다: 전환 중이면 도착 대상, 아니면 지금 대상(UE GetViewTarget — 기본은 소유
    // PlayerController, Possess 뒤 Pawn).
    ObjectHandle ViewTarget() const noexcept {
        return pending_.target.IsNull() ? current_.target : pending_.target;
    }

    // 전환 중이면 떠나는 대상이다. 전환이 끝날 때까지 화면에 섞여 보인다. 전환 중이 아니면
    // null이다.
    ObjectHandle OutgoingViewTarget() const noexcept {
        return pending_.target.IsNull() ? ObjectHandle{} : current_.target;
    }

    // 전환 중인지다.
    bool IsBlending() const noexcept {
        return !pending_.target.IsNull();
    }

    // 대상을 바꾼다(UE SetViewTarget — 37.3절 규칙). null이면 소유 PlayerController다.
    // blend.blendTime > 0이면 그 시간 동안 섞는다. 상태를 다 정한 뒤 view target hook을 맞춘다(hook
    // 안의 재호출은 상태만 바꾸고 바깥 맞추기가 마저 맞춘다).
    // modifier 안(UpdateCamera·ProcessViewRotation 중)에서 부르면 상태만 바꾸고 hook은 그 끝에서
    // 맞춘다. blendExp가 양의 유한 값이 아니면 기본 지수로 두고 Warning이다. 끝나는 중(EndPlay)에는
    // Warning과 함께 무시한다.
    void SetViewTarget(ObjectHandle target, const ViewTargetBlend& requested = {}) noexcept;

    // --- 결과(37.6절) ---

    // 마지막 UpdateCamera의 결과다.
    const CameraView& View() const noexcept {
        return view_;
    }

    // UpdateCamera가 한 번이라도 돌아 View가 뜻을 갖는지다(UE GetCameraCacheTime > 0).
    bool HasView() const noexcept {
        return viewCached_;
    }

    // --- 화면용 시점(37.6절) ---

    // 게임 카메라는 그대로 두고 화면만 view로 보게 한다. 디버그 카메라처럼 게임이 몰라야 하는
    // 시점에 쓴다. 게임이 쓸 카메라라면 SetViewTarget이나 modifier를 쓴다. View(),
    // PlayerViewPoint, shake의 거리는 게임 카메라를 계속 쓴다. 켜져 있는 동안 프레임마다 부른다.
    //
    // 사용 예:
    //   director.SetOutputOverride(freeCamera.View());   // 켜져 있는 동안 프레임마다
    //   director.ClearOutputOverride();                  // 게임 카메라로 돌아간다
    void SetOutputOverride(const CameraView& view) noexcept;
    // 켜져 있지 않으면 아무 일도 없다.
    void ClearOutputOverride() noexcept;

    bool HasOutputOverride() const noexcept {
        return hasOutputOverride_;
    }

    // 화면을 그릴 시점이다. 장면을 그리는 호스트는 View()가 아니라 이것을 읽는다. 켜거나 끈
    // 프레임과 그다음 프레임에는 cameraCut이 참이다. 프레임 사이에 바꿔도 다음 화면이 알게 한다.
    // 게임 카메라의 cameraCut은 카메라를 갱신한 그 프레임에만 참이다(World가 멈춰도 이어지지
    // 않는다). HasOutputOverride가 참이면 호스트는 FadeAmount를 그리지 않는다.
    CameraView OutputView() const noexcept;

    // 거리로 고르는 그리기(광원 fade — Docs/Design/Renderer 53.4절)의 거리 배율이다: OutputView의
    // 화각 ÷ DefaultFov()(UE LocalPlayerCachedLODDistanceFactor). 확대하면 1보다 작아 먼 것이 더
    // 남는다.
    // render::ViewDesc::lodDistanceFactor에 넣는다.
    double LodDistanceFactor() const noexcept;

    // 그 앞 프레임의 결과다(같은 프레임에 두 번 갱신해도 앞 프레임 값을 지킨다).
    const CameraView& LastFrameView() const noexcept {
        return lastFrameView_;
    }

    // 다음 UpdateCamera 결과의 cameraCut을 세운다(UE SetGameCameraCutThisFrame — ERD99).
    void SetCameraCutThisFrame() noexcept {
        cameraCutPending_ = true;
    }

    // 결과를 만든다(37.3절 UpdateCamera). 대상마다 기본값 → 켜진 첫 CameraComponent의
    // GetCameraView(UE CalcCamera — usePawnControlRotation이고 대상이 Pawn이면 회전은
    // GetControlRotation), 없으면 root 위치(root가 없으면 직전 값)와 Controller·Pawn control
    // rotation 또는 root 회전 → modifier. 전환 중이면 섞고, fade를 진행한 뒤 OnUpdateView.
    // modifier·hook 안에서 다시 부르면 Error 로그와 함께 아무것도 하지 않는다.
    void UpdateCamera(double deltaSeconds) noexcept;

    // --- camera modifier(37.4절) ---

    // modifier를 priority 순서로 넣고(같은 priority면 이미 있는 것 앞) 소유를 넘겨받는다. 돌려준
    // 포인터는 제거되거나 이 CameraDirector가 끝날 때까지 유효하다. 오류: null이면
    // InvalidArgument, exclusive이고 같은 priority가 있으면 AlreadyExists, 메모리가 모자라면
    // OutOfMemory.
    Result<CameraModifier*> AddCameraModifier(UniquePtr<CameraModifier> modifier) noexcept;

    // T를 이 Actor의 allocator로 만들어 넣는다(오류는 AddCameraModifier와 같다).
    template <typename T, typename... Args>
    Result<T*> AddNewCameraModifier(Args&&... args) noexcept {
        auto created = UniquePtr<T>::TryMake(*modifierAllocator_, Forward<Args>(args)...);
        if (!created) {
            return Result<T*>::Failure(created.Error());
        }

        T* const raw = created.Value().Get();
        auto added = AddCameraModifier(UniquePtr<CameraModifier>(Move(created.Value())));
        if (!added) {
            return Result<T*>::Failure(added.Error());
        }

        return Result<T*>::Success(raw);
    }

    // 목록에서 빼고 파괴한다(순회 중이면 파괴는 순회 뒤). 없으면 거짓.
    bool RemoveCameraModifier(CameraModifier* modifier) noexcept;

    usize CameraModifierCount() const noexcept {
        return modifiers_.Size();
    }

    // 적용 순서의 index번째 modifier다(index < CameraModifierCount).
    CameraModifier& CameraModifierAt(usize index) const noexcept {
        return *modifiers_[index];
    }

    // --- 후처리 층(37.4.1절) ---

    // 이번 갱신의 후처리 층을 더한다(UE AddCachedPPBlend). 층은 다음 UpdateCamera가 modifier를
    // 돌리기 전에 비우므로 프레임마다 다시 더한다(보통 CameraModifier::OnModifyPostProcess가 한다).
    // weight가 0 이하·비유한이면 아무 일도 없다. assetSource는 텍스처·커브를 가진 컴포넌트다(없으면
    // null). 오류: OutOfMemory(층을 더하지 않는다).
    //
    // 사용 예(다친 동안 화면 가장자리를 어둡게):
    //   PostProcessSettings settings;
    //   settings.overrideVignetteIntensity = true;
    //   settings.vignetteIntensity = 1.0f;
    //   (void)director.AddPostProcessLayer(settings, 0.5f, PostProcessLayerOrder::Override);
    Result<void> AddPostProcessLayer(const PostProcessSettings& settings, float weight,
                                     PostProcessLayerOrder order = PostProcessLayerOrder::Base,
                                     ObjectHandle assetSource = {}) noexcept;

    // 볼륨 위에 섞을 카메라 쪽 층을 순서대로 layers 끝에 붙인다: Base 층 → 카메라(View()) →
    // Override 층(UE ULocalPlayer::CalcSceneView). 화면용 시점이 있으면 그 시점의 설정만이다. 층은
    // 이 Director의 값을 가리키므로 다음 UpdateCamera, AddPostProcessLayer, SetOutputOverride,
    // Director 파괴 전까지만 쓴다. 오류: OutOfMemory(붙인 층은 뺀다).
    //
    // 사용 예(장면 view를 만들 때):
    //   Array<PostProcessLayer> layers(allocator);
    //   (void)director.CollectPostProcessLayers(layers);
    Result<void> CollectPostProcessLayers(Array<PostProcessLayer>& layers) const noexcept;

    // --- camera shake(37.8절) ---

    // 정의로 shake를 시작한다(UE StartCameraShake). singleInstance이고 같은 정의가 재생 중이면
    // 그것을 재시작하고 그 handle을 돌려준다. 정의는 그 shake가 끝날 때까지 살아 있어야 한다(주소가
    // 종류다 — ERD102). 오류: 빈 정의·비유한 값(InvalidArgument), shake modifier가 없거나(지워짐)
    // 끝난 Director(WrongContext), 할당 실패.
    //
    // 사용 예(맞았을 때 짧게 흔들기):
    //   auto shake = director.StartCameraShake(hitShake, {.scale = 0.5});
    Result<CameraShakeHandle> StartCameraShake(const CameraShakeDefinition& definition,
                                               const CameraShakeStartParams& params = {}) noexcept;

    // 사용자 패턴으로 shake를 시작한다(single instance에 걸리지 않는다). 오류:
    // null(InvalidArgument), 그 밖은 StartCameraShake와 같다.
    Result<CameraShakeHandle>
    StartCameraShakePattern(UniquePtr<CameraShakePattern> root,
                            const CameraShakeStartParams& params = {}) noexcept;

    // 멈춘다(UE StopCameraShake·StopAllInstancesOfCameraShake·StopAllCameraShakes — 기본 바로).
    // immediately가 아니면 blend out한다. 낡은 handle·shake modifier 없음은 무시한다.
    void StopCameraShake(CameraShakeHandle handle, bool immediately = true) noexcept;
    void StopAllInstancesOfCameraShake(const CameraShakeDefinition& definition,
                                       bool immediately = true) noexcept;
    void StopAllCameraShakes(bool immediately = true) noexcept;
    // 원천 Component가 source인 shake만 멈춘다(UE StopAllInstancesOfCameraShakeFromSource·
    // StopAllCameraShakesFromSource — 37.12.3절, 기본 바로). source가 null이면 아무것도 하지
    // 않는다.
    void StopAllInstancesOfCameraShakeFromSource(const CameraShakeDefinition& definition,
                                                 ObjectHandle source,
                                                 bool immediately = true) noexcept;
    void StopAllCameraShakesFromSource(ObjectHandle source, bool immediately = true) noexcept;

    // 재생 중인지다(blend out 중은 참, 즉시 정지해 정리를 기다리면 거짓).
    bool IsCameraShakeActive(CameraShakeHandle handle) const noexcept;

    // 재생 중인 shake의 배율을 바꾼다(UE ShakeScale 쓰기). 오류: 낡은 handle(StaleHandle),
    // 비유한(InvalidArgument), shake modifier 없음(WrongContext).
    Result<void> SetCameraShakeScale(CameraShakeHandle handle, double scale) noexcept;

    // 스스로 더한 shake modifier다(지워졌거나 끝났으면 null — UE CachedCameraShakeMod).
    CameraShakeModifier* ShakeModifier() const noexcept {
        return shakeModifier_;
    }

    // 거리 감쇠 배율이다(UE CalcRadialShakeScale — 37.8.5절). inner < outer면
    // (1 − clamp((거리 − inner) / (outer − inner), 0, 1))^falloff, 아니면 거리 < inner일 때 1·
    // 아니면 0. 거리는 director의 마지막 view 위치에서 잰다.
    static double CalcRadialShakeScale(const CameraDirector& director, const Vec3d& epicenter,
                                       double innerRadius, double outerRadius,
                                       double falloff) noexcept;

    // 위와 같고 거리(cm)를 바로 준다. 카메라가 아닌 곳(Pawn)에서 잴 때 쓴다.
    static double CalcRadialShakeScale(double distance, double innerRadius, double outerRadius,
                                       double falloff) noexcept;

    // World의 PlayerController마다 CameraDirector에 거리 감쇠 배율로 shake를 시작한다(UE
    // PlayWorldCameraShake — 배율 0도 시작한다). orientTowardsEpicenter이고 Pawn이 있으면
    // UserDefined 공간(epicenter를 향한 회전)이다. 시작하지 못한 Director는 Warning이다.
    static void PlayWorldCameraShake(World& world, const CameraShakeDefinition& definition,
                                     const Vec3d& epicenter, double innerRadius, double outerRadius,
                                     double falloff = 1.0,
                                     bool orientTowardsEpicenter = false) noexcept;

    // --- 시점 제한(37.5절) ---

    // modifier ProcessViewRotation → rotation += deltaRotation(그 뒤 delta는 0) → 축마다
    // ClampAxis(ClampAngle(축, min, max))(UE ProcessViewRotation). 결과 각은 [0, 360)이다.
    void ProcessViewRotation(double deltaSeconds, Rotator<double>& rotation,
                             Rotator<double>& deltaRotation) noexcept;

    double ViewPitchMin() const noexcept {
        return viewPitchMin_;
    }

    double ViewPitchMax() const noexcept {
        return viewPitchMax_;
    }

    double ViewYawMin() const noexcept {
        return viewYawMin_;
    }

    double ViewYawMax() const noexcept {
        return viewYawMax_;
    }

    double ViewRollMin() const noexcept {
        return viewRollMin_;
    }

    double ViewRollMax() const noexcept {
        return viewRollMax_;
    }

    // 축 제한(도)이다. 오류: 비유한이면 InvalidArgument(값은 그대로).
    Result<void> SetViewPitchLimits(double minDegrees, double maxDegrees) noexcept;
    Result<void> SetViewYawLimits(double minDegrees, double maxDegrees) noexcept;
    Result<void> SetViewRollLimits(double minDegrees, double maxDegrees) noexcept;

    // --- 기본값(37.2절) ---

    double DefaultFov() const noexcept {
        return defaultFov_;
    }

    double DefaultAspect() const noexcept {
        return defaultAspectRatio_;
    }

    bool DefaultConstrainAspectRatio() const noexcept {
        return defaultConstrainAspectRatio_;
    }

    double DefaultOrtho() const noexcept {
        return defaultOrthoWidth_;
    }

    bool Orthographic() const noexcept {
        return orthographic_;
    }

    // 오류: 양의 유한 값이 아니면 InvalidArgument(값은 그대로).
    Result<void> SetDefaultFov(double degrees) noexcept;
    Result<void> SetDefaultAspectRatio(double ratio) noexcept;
    Result<void> SetDefaultOrthoWidth(double width) noexcept;

    void SetDefaultConstrainAspectRatio(bool constrain) noexcept {
        defaultConstrainAspectRatio_ = constrain;
    }

    void SetOrthographic(bool orthographic) noexcept {
        orthographic_ = orthographic;
    }

    // --- fade(37.5절) ---

    // fromAlpha → toAlpha로 duration초 동안 진행한다(UE StartCameraFade). fadeAudio면
    // audioFadeChanged(fadeOut, duration)를 낸다. holdWhenFinished면 끝난 뒤에도 켜진 채다.
    void StartCameraFade(double fromAlpha, double toAlpha, double duration,
                         const LinearColor& color, bool fadeAudio = false,
                         bool holdWhenFinished = false) noexcept;

    // 켜져 있으면 amount를 도착 값으로 끝내고 끈다(UE StopCameraFade).
    void StopCameraFade() noexcept;

    // 진행 없이 amount를 그대로 둔다(UE SetManualCameraFade).
    void SetManualCameraFade(double amount, const LinearColor& color,
                             bool fadeAudio = false) noexcept;

    bool FadeEnabled() const noexcept {
        return fadeEnabled_;
    }

    double FadeAmount() const noexcept {
        return fadeAmount_;
    }

    const LinearColor& FadeColor() const noexcept {
        return fadeColor_;
    }

    bool FadeAudio() const noexcept {
        return fadeAudio_;
    }

    // --- 이벤트 ---

    // 전환이 끝났다(UE OnBlendComplete — 이번 결과·직전 프레임 view를 갱신한 뒤, hook 맞추기 전 —
    // UE는 fade 진행 전에 낸다, 37.7절 12항).
    ROCKS_PROPERTY(Category = "Camera") Event<> blendCompleted;
    // fadeAudio인 StartCameraFade(UE OnAudioFadeChangeEvent): fadeOut = from < to 또는 to ≈ 1.
    ROCKS_PROPERTY(Category = "Camera", Params = "fadeOut,duration")
    Event<bool, double> audioFadeChanged;

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    // 사용자 hook: 결과를 고친다(blend·modifier·fade 뒤 마지막 — Rocks에만 있다, 37.7절 7항).
    virtual void OnUpdateView(CameraView&) noexcept {
    }

    Result<void> OnFrameworkPostAwake() noexcept override;
    void OnFrameworkEndPlay(EndPlayReason reason) noexcept final;

private:
    struct ViewTargetSlot {
        ObjectHandle target;
        CameraView view;
    };

    // 37.3절 대상 확인: 없거나 파괴 대기면 조종 Pawn, 없으면 소유자(바뀌면 칸 기본값). hook 없음.
    void CheckViewTarget(ViewTargetSlot& slot) noexcept;
    // 칸의 대상을 바꾸고 기본 fov·종횡비를 둔다(UE AssignViewTarget의 상태 부분).
    void AssignViewTarget(ViewTargetSlot& slot, ObjectHandle target) noexcept;
    // 받은 목록을 대상 집합 {지금, 도착}에 맞춘다(37.3절 view target hook).
    void ReconcileViewTargetHooks() noexcept;
    void ComputeView(ViewTargetSlot& slot, double deltaSeconds) noexcept;
    void ApplyCameraModifiers(double deltaSeconds, CameraView& view) noexcept;
    // 전환 중 들어오는 카메라의 후처리를 Override 층으로 더한다(UE DoUpdateCamera).
    void AddIncomingPostProcess(double blendWeight) noexcept;
    // 순회 사본을 만든다(용량은 추가 때 확보했다).
    void SnapshotModifiers() noexcept;
    // 미룬 modifier 중 실행 중이 아닌 것을 파괴한다(실행 중인 것은 다음 정리까지 남는다).
    void FlushDoomedModifiers() noexcept;
    // shake API 호출 뒤 정리다(순회 중이 아닐 때만).
    void FlushAfterShakeCall() noexcept;
    void UpdateFade(double deltaSeconds) noexcept;
    bool ActorAlive(ObjectHandle actor) noexcept;

    ROCKS_NATIVE() Allocator* modifierAllocator_ = nullptr;
    // 스스로 더한 shake modifier다(modifiers_가 소유 — 지우면 null, UE CachedCameraShakeMod).
    ROCKS_NATIVE() CameraShakeModifier* shakeModifier_ = nullptr;
    ROCKS_NATIVE() ViewTargetSlot current_;
    ROCKS_NATIVE() ViewTargetSlot pending_;
    ROCKS_NATIVE() ViewTargetBlend blend_;
    ROCKS_NATIVE() double blendTimeToGo_ = 0.0;
    // 대상 칸·전환이 바뀔 때마다 는다(UpdateCamera 시작 맞추기의 재확인 판정).
    ROCKS_NATIVE() uint64 targetGeneration_ = 0;
    // Become을 받고 End를 아직 받지 않은 Actor(받은 순서 — 최대 둘).
    ROCKS_NATIVE() ObjectHandle notified_[2];
    ROCKS_NATIVE() bool reconcilingHooks_ = false;
    // UpdateCamera 시작 맞추기는 busy_ 중에도 한다.
    ROCKS_NATIVE() bool reconcileWhileBusy_ = false;
    // EndPlay에 들어섰다(SetViewTarget을 받지 않는다).
    ROCKS_NATIVE() bool ending_ = false;

    ROCKS_NATIVE() CameraView view_;
    ROCKS_NATIVE() CameraView lastFrameView_;
    // OnUpdateView 전 결과다(lockOutgoing 전환의 나가는 view — 37.6절).
    ROCKS_NATIVE() CameraView lockView_;
    ROCKS_NATIVE() uint64 viewFrame_ = 0;
    ROCKS_NATIVE() bool viewCached_ = false;
    ROCKS_NATIVE() bool cameraCutPending_ = false;
    // 화면용 시점이다(SetOutputOverride).
    ROCKS_NATIVE() CameraView outputOverride_;
    ROCKS_NATIVE() bool hasOutputOverride_ = false;
    // 화면용 시점을 켜거나 끈 적이 있고 마지막은 outputSwitchFrame_이다.
    ROCKS_NATIVE() bool outputSwitched_ = false;
    ROCKS_NATIVE() uint64 outputSwitchFrame_ = 0;
    // UpdateCamera·ProcessViewRotation 안이다(재진입 거부).
    ROCKS_NATIVE() bool busy_ = false;

    // 이번 갱신에 더한 후처리 층이다(UE PostProcessBlendCache — 37.4.1절).
    struct AddedPostProcessLayer {
        PostProcessSettings settings;
        ObjectHandle assetSource;
        float weight = 0.0f;
        PostProcessLayerOrder order = PostProcessLayerOrder::Base;
    };

    ROCKS_NATIVE() Array<AddedPostProcessLayer> postProcessLayers_;
    // 층 할당 실패를 이미 알렸다.
    ROCKS_NATIVE() bool postProcessLayerReported_ = false;

    ROCKS_NATIVE() Array<UniquePtr<CameraModifier>> modifiers_;
    ROCKS_NATIVE() Array<CameraModifier*> snapshot_;
    ROCKS_NATIVE() Array<UniquePtr<CameraModifier>> doomed_;

    ROCKS_PROPERTY(Name = "defaultFov", Edit, Category = "Camera")
    double defaultFov_ = CameraView::DefaultFov;
    ROCKS_PROPERTY(Name = "defaultAspectRatio", Edit, Category = "Camera")
    double defaultAspectRatio_ = DefaultAspectRatio;
    ROCKS_PROPERTY(Name = "defaultConstrainAspectRatio", Edit, Category = "Camera")
    bool defaultConstrainAspectRatio_ = false;
    ROCKS_PROPERTY(Name = "defaultOrthoWidth", Edit, Category = "Camera")
    double defaultOrthoWidth_ = DefaultOrthoWidth;
    ROCKS_PROPERTY(Name = "orthographic", Edit, Category = "Camera")
    bool orthographic_ = false;
    ROCKS_PROPERTY(Name = "viewPitchMin", Edit, Category = "Camera")
    double viewPitchMin_ = DefaultViewPitchMin;
    ROCKS_PROPERTY(Name = "viewPitchMax", Edit, Category = "Camera")
    double viewPitchMax_ = DefaultViewPitchMax;
    ROCKS_PROPERTY(Name = "viewYawMin", Edit, Category = "Camera")
    double viewYawMin_ = DefaultViewYawMin;
    ROCKS_PROPERTY(Name = "viewYawMax", Edit, Category = "Camera")
    double viewYawMax_ = DefaultViewYawMax;
    ROCKS_PROPERTY(Name = "viewRollMin", Edit, Category = "Camera")
    double viewRollMin_ = DefaultViewRollMin;
    ROCKS_PROPERTY(Name = "viewRollMax", Edit, Category = "Camera")
    double viewRollMax_ = DefaultViewRollMax;

    ROCKS_NATIVE() LinearColor fadeColor_;
    ROCKS_NATIVE() double fadeAmount_ = 0.0;
    ROCKS_NATIVE() double fadeFrom_ = 0.0;
    ROCKS_NATIVE() double fadeTo_ = 0.0;
    ROCKS_NATIVE() double fadeTime_ = 0.0;
    ROCKS_NATIVE() double fadeTimeRemaining_ = 0.0;
    ROCKS_NATIVE() bool fadeEnabled_ = false;
    ROCKS_NATIVE() bool autoAnimateFade_ = false;
    ROCKS_NATIVE() bool holdFadeWhenFinished_ = false;
    ROCKS_NATIVE() bool fadeAudio_ = false;
};

} // namespace rocks
