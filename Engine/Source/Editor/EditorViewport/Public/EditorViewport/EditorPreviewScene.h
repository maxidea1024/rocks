#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorViewport/PreviewRigState.h>
#include <Object/AssetId.h>
#include <Object/Object.h>
#include <World/World.h>

namespace rocks::config {

class ConfigContext;
struct SyncChanges;

} // namespace rocks::config

namespace rocks::editor {

struct AssetPreviewProfile;

// 에셋 편집기의 미리보기 장면이다(Docs/Design/RocksStrata 48.4절 3 — UE FAdvancedPreviewScene).
// 자기 World 하나에 방향광, 하늘빛, 하늘 구, 바닥, 범위 없는 후처리를 둔다. 편집기는 World()에
// 대상 Actor를 더하고, viewport(EditorPreviewViewport)가 그 World를 그린다.
//
// 사용 예(정적 메시 편집기):
//   auto scene = EditorPreviewScene::Create(allocator, *args.preview.worlds,
//                                           "StaticMeshPreview", profile);
//   if (!scene) { return Result<...>::Failure(scene.Error()); }
//   (void)scene.Value()->FollowSettings(*args.preview.settings);
//   auto actor = scene.Value()->GetWorld().SpawnActor<StaticMeshActor>();
//   ...메시를 넣고 경계를 알면...
//   (void)scene.Value()->FitToTarget(bounds);
//
// 수명: host는 장면보다 오래 산다. viewport는 장면보다 먼저 부순다. 스레드: UI 스레드 전용이다.
class ROCKS_EDITORVIEWPORT_API EditorPreviewScene final : public PreviewWorldFrameClient {
public:
    // 바닥 지름의 최솟값(cm)과 대상 반지름에 곱하는 배수다(큰 물체도 바닥 안에 선다).
    static constexpr double MinimumFloorDiameter = 2000.0;
    static constexpr double FloorDiameterPerRadius = 12.0;
    // 하늘 구 지름의 최솟값(cm)과 대상 반지름에 곱하는 배수다(맞춘 카메라가 구 안에 있다).
    static constexpr double MinimumSkyDiameter = 200000.0;
    static constexpr double SkyDiameterPerRadius = 40.0;

    // World와 구성요소를 만들고 profile을 적용한 뒤 host의 프레임 갱신을 받는다. 하나라도 실패하면
    // World를 놓고 그 오류를 돌려준다(빛이 빠진 장면을 쓰지 않는다). 오류: 재료가 서지 않음
    // NotReady, World·컴포넌트 만들기의 오류.
    static Result<UniquePtr<EditorPreviewScene>>
    Create(Allocator& allocator, PreviewWorldHost& host, StringView name,
           const AssetPreviewProfile& profile) noexcept;

    // Create가 쓴다.
    EditorPreviewScene(Allocator& allocator, PreviewWorldHost& host,
                       UniquePtr<World>&& world) noexcept;
    ~EditorPreviewScene() noexcept;

    EditorPreviewScene(const EditorPreviewScene&) = delete;
    EditorPreviewScene& operator=(const EditorPreviewScene&) = delete;

    World& GetWorld() const noexcept {
        return *world_;
    }

    // 묶음의 빛·하늘·바닥·노출·후처리 값을 적용한다. 조명이 스스로 도는 동안 각이 그대로인 묶음을
    // 다시 적용하면 지금 각을 잇는다(다른 값을 고칠 때 빛이 튀지 않는다). 오류: 컴포넌트 setter의
    // 오류(비유한 값 InvalidArgument — 그 앞의 값은 이미 바뀌었고 조명은 돌지 않는다).
    Result<void> ApplyProfile(const AssetPreviewProfile& profile) noexcept;

    // 사용자 설정에서 고른 묶음을 적용하고, 설정이 바뀔 때마다 다시 적용한다(MeshEditor 13.7절 6).
    // 고른 묶음이 없으면 AssetPreviewProfile 기본값이다. 뒤의 적용 실패는 Warning이고 장면은 앞의
    // 값을 지닌다. settings는 장면보다 오래 산다. 오류: 이미 따라가는 중 AlreadyExists, 적용·듣기의
    // 오류.
    //
    // 사용 예(에셋 편집기):
    //   if (args.preview.settings != nullptr) {
    //       if (auto followed = scene->FollowSettings(*args.preview.settings); !followed) { ... }
    //   }
    Result<void> FollowSettings(config::ConfigContext& settings) noexcept;

    // 하늘(배경과 하늘빛)을 도 단위로 정한다. [0, 360)으로 감는다. 오류: 비유한 InvalidArgument.
    Result<void> SetSkyRotation(double degrees) noexcept;

    double SkyRotation() const noexcept {
        return skyRotation_;
    }

    // 방향광의 방향(도)을 정한다. pitch는 [−90, 90]으로 자르고 yaw는 (−180, 180]으로 감는다. 오류:
    // 비유한 InvalidArgument.
    Result<void> SetLightDirection(double pitch, double yaw) noexcept;

    double LightPitch() const noexcept {
        return lightPitch_;
    }

    double LightYaw() const noexcept {
        return lightYaw_;
    }

    // 지금 장면의 조명 상태다. 스스로 돌았으면 돈 각이다.
    PreviewRigState Rig() const noexcept {
        return {.lightPitch = lightPitch_,
                .lightYaw = lightYaw_,
                .skyRotation = skyRotation_,
                .showEnvironment = environmentVisible_,
                .showFloor = floorVisible_,
                .postProcessing = postProcessing_};
    }

    // 따라가는 사용자 설정이다(FollowSettings 전이면 null).
    config::ConfigContext* Settings() const noexcept {
        return settings_;
    }

    void SetEnvironmentVisible(bool visible) noexcept;
    void SetFloorVisible(bool visible) noexcept;

    // 배경과 바닥을 잠시 숨긴다(머티리얼의 색만 보는 보기). 사용자가 정한 보임 값은 그대로 두고,
    // 숨긴 동안 그 값을 바꾸거나 묶음을 다시 적용해도 나타나지 않는다. 풀면 정한 값대로 보인다.
    //
    // 사용 예:
    //   scene.SetBackdropHidden(true);    // IsFloorVisible()은 그대로다
    //   scene.SetBackdropHidden(false);
    void SetBackdropHidden(bool hidden) noexcept;

    bool IsBackdropHidden() const noexcept {
        return backdropHidden_;
    }

    // 후처리(bloom, SSAO, 화면 공간 반사, 색 보정, 렌즈 효과)를 켜고 끈다. 노출과 톤매핑은
    // 그대로다. 앞의 셋은 장면이, 나머지는 view가 맡는다(EditorPreviewViewport::FillSceneView).
    // 오류: 컴포넌트 setter의 오류.
    Result<void> SetPostProcessingEnabled(bool enabled) noexcept;

    bool IsPostProcessingEnabled() const noexcept {
        return postProcessing_;
    }

    // 조명이 지금 스스로 도는가다(프로필이 켰고 멈추지 않았고 속도가 0이 아니다).
    bool IsLightingRotating() const noexcept {
        return rotatesLighting_ && !rotationPaused_ && rotationSpeed_ != 0.0;
    }

    // 스스로 도는 것을 잠시 멈춘다(사용자가 K·L로 돌리는 동안).
    void SetLightingRotationPaused(bool paused) noexcept {
        rotationPaused_ = paused;
    }

    // 따라가는 설정을 다시 적용한 횟수다(툴바가 프로필 이름을 다시 읽는다).
    uint64 SettingsRevision() const noexcept {
        return settingsRevision_;
    }

    bool IsEnvironmentVisible() const noexcept {
        return environmentVisible_;
    }

    bool IsFloorVisible() const noexcept {
        return floorVisible_;
    }

    // 바닥과 하늘 구를 대상 경계에 맞춘다. 바닥 윗면은 대상 아래에 두고(면이 겹쳐 깜박이지 않게
    // 조금 내린다) 대상보다 넉넉히 키운다. 격자 칸 크기는 그대로다(머티리얼이 World 좌표로 그린다).
    // 하늘 구는 대상이 늘 안에 있게 키운다. 오류: 비유한·뒤집힌 경계 InvalidArgument.
    Result<void> FitToTarget(const Box<double>& bounds) noexcept;

    // 바닥 윗면의 높이와 반지름(cm)이다. 바닥은 원점에 중심을 둔 원판이고, 숨겨도 값은 같다.
    //
    // 사용 예(걷는 캐릭터가 바닥을 벗어났는가):
    //   const bool isOutside = math::Sqrt(at.x * at.x + at.y * at.y) > scene.FloorRadius();
    double FloorTop() const noexcept {
        return floorTop_;
    }

    double FloorRadius() const noexcept {
        return floorRadius_;
    }

    // 참이면 프레임 갱신이 World를 Tick한다: Actor와 컴포넌트가 움직이고 천이 돈다(MeshEditor
    // 15.5절). 처음 켤 때 World를 BeginPlay한다. 거짓이면 시계와 렌더 상태만 진행한다(기본). 끈
    // 동안 흐른 시간은 다시 켜도 시뮬레이션에 들어가지 않는다. 강체는 켜도 움직이지 않는다(Preview
    // World의 물리 장면은 질의 전용이다). 오류: BeginPlay의 오류(꺼진 채다).
    //
    // 사용 예(viewport가 보이고 Realtime인 동안만 돌리기, 프레임마다):
    //   (void)scene.SetTicking(viewport.IsOnScreen() && viewport.View().IsRealtime());
    Result<void> SetTicking(bool ticking) noexcept;

    bool IsTicking() const noexcept {
        return ticking_;
    }

    // 프레임 갱신이다. 조명이 돌면 지난 시간만큼 돌린다(World::UpdateEditorFrame이나 World::Tick —
    // host가 그리기 전에 프레임마다 부른다). 실패는 같은 오류가 이어지면 처음 한 번 Error로 남긴다.
    void UpdateFrame(double seconds) noexcept override;

    // 장면 구성요소다(시험·진단).
    ObjectHandle DirectionalLight() const noexcept {
        return directionalLight_;
    }

    ObjectHandle SkyLight() const noexcept {
        return skyLight_;
    }

    ObjectHandle Sky() const noexcept {
        return sky_;
    }

    ObjectHandle Floor() const noexcept {
        return floor_;
    }

    ObjectHandle PostProcess() const noexcept {
        return postProcess_;
    }

private:
    Result<void> Build() noexcept;
    void OnSettingsSynced(const config::SyncChanges& changes) noexcept;
    Result<void> ApplySettings() noexcept;
    // 지금 노출 보정과 후처리 켜짐을 범위 없는 후처리에 넣는다.
    Result<void> ApplyPostProcess() noexcept;
    Result<void> RotateLighting(double seconds) noexcept;
    // 하늘 구를 돌린다. wrapped는 [0, 360)이다. 하늘빛은 앞서 넣은 각과 skyLightStep도보다 더
    // 벌어졌을 때만 돌린다(0이면 늘).
    Result<void> TurnSky(double wrapped, double skyLightStep) noexcept;
    void NoteFrameError(const Result<void>& updated) noexcept;
    // 조명 Actor에 T를 더해 root에 붙이고 handle을 out에 쓴다.
    template <class T>
    Result<void> AddRigComponent(ObjectHandle& out) noexcept;
    // 메시·머티리얼을 넣고 그림자·충돌을 끈다(하늘 구·바닥 공통).
    Result<void> SetUpMesh(ObjectHandle component, AssetId mesh, AssetId material) noexcept;
    Result<void> PlaceFloor(double top, double diameter) noexcept;
    // 정한 보임 값과 숨김을 하늘과 바닥 컴포넌트에 넣는다.
    void ApplyBackdrop() noexcept;
    Result<void> ScaleSky(double diameter) noexcept;

    Allocator& allocator_;
    PreviewWorldHost& host_;
    UniquePtr<World> world_;
    // 따라가는 설정과 그 듣기다(FollowSettings).
    config::ConfigContext* settings_ = nullptr;
    DelegateHandle settingsSynced_{};
    ObjectHandle actor_{};
    ObjectHandle root_{};
    ObjectHandle directionalLight_{};
    ObjectHandle skyLight_{};
    ObjectHandle sky_{};
    ObjectHandle floor_{};
    ObjectHandle postProcess_{};
    double floorTop_ = 0.0;
    double floorRadius_ = 0.0;
    double skyRotation_ = 0.0;
    // 하늘빛에 넣은 각이다(스스로 도는 동안 skyRotation_보다 조금 뒤질 수 있다).
    double skyLightRotation_ = 0.0;
    double lightPitch_ = 0.0;
    double lightYaw_ = 0.0;
    bool environmentVisible_ = true;
    bool floorVisible_ = true;
    bool backdropHidden_ = false;
    bool postProcessing_ = true;
    float exposureCompensation_ = 0.0f;
    bool rotatesLighting_ = false;
    bool rotationPaused_ = false;
    double rotationSpeed_ = 0.0;
    // 마지막으로 장면에 넣은 프로필의 각과, 그 뒤 스스로 돌았는가다.
    PreviewRigState appliedRig_{};
    bool hasTurned_ = false;
    // 마지막으로 적용한 프로필의 번호와 그때의 프로필 수다(설정을 따라갈 때).
    usize appliedProfile_ = 0;
    usize appliedProfileCount_ = 0;
    uint64 settingsRevision_ = 0;
    bool ticking_ = false;
    ErrorCode reportedFrameError_ = ErrorCode::None;
};

} // namespace rocks::editor
