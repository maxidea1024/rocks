#include <EditorViewport/EditorPreviewScene.h>

#include "EditorViewportLog.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorViewport/AssetPreviewSettings.generated.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewAssets.h>
#include <Object/SoftObjectRef.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 에셋 미리보기 장면이다(Docs/Design/RocksStrata 48.4절 3).
namespace rocks::editor {

namespace {

// 바닥 원판(높이 100 cm 원기둥)의 두께(cm)와 대상 아래로 띄우는 틈(cm)이다.
constexpr double PreviewFloorThickness = 10.0;
constexpr double PreviewFloorGap = 0.1;
// 기본 도형의 지름·높이(cm)다.
constexpr double PreviewShapeSize = 100.0;
// 조명이 스스로 돌 때 하늘빛을 다시 넣는 각(도)이다. 각이 바뀌면 하늘빛을 다시 굽는다(UE
// FAdvancedPreviewScene::Tick의 허용값과 같다).
constexpr double PreviewSkyLightStep = 0.05;
constexpr double PreviewFullTurn = 360.0;

// 후처리 값이다(UE 기본 프로필 — 48.1절). 노출을 고정해 물체 밝기에 따라 화면이 변하지 않는다.
constexpr float PreviewExposureEv100 = 1.0f;
constexpr float PreviewWhiteTemperature = 6700.0f;
constexpr double PreviewColorOffset = 0.005;
constexpr float PreviewVignette = 0.161468f;
constexpr float PreviewOcclusionIntensity = 1.0f;
constexpr float PreviewOcclusionRadius = 73.478f;

PostProcessSettings PreviewPostProcess(float exposureCompensation, bool enabled) noexcept {
    PostProcessSettings settings;
    settings.overrideAutoExposureMethod = true;
    settings.autoExposureMethod = AutoExposureMethod::Histogram;
    settings.overrideAutoExposureMinBrightness = true;
    settings.autoExposureMinBrightness = PreviewExposureEv100;
    settings.overrideAutoExposureMaxBrightness = true;
    settings.autoExposureMaxBrightness = PreviewExposureEv100;
    settings.overrideAutoExposureBias = true;
    settings.autoExposureBias = exposureCompensation;
    if (!enabled) {
        // 색 보정과 렌즈 효과는 view가 끈다(EditorPreviewViewport::FillSceneView).
        settings.overrideBloomIntensity = true;
        settings.bloomIntensity = 0.0f;
        settings.overrideAmbientOcclusionIntensity = true;
        settings.ambientOcclusionIntensity = 0.0f;
        settings.overrideScreenSpaceReflectionIntensity = true;
        settings.screenSpaceReflectionIntensity = 0.0f;
        return settings;
    }

    settings.overrideWhiteTemp = true;
    settings.whiteTemp = PreviewWhiteTemperature;
    settings.overrideColorOffset = true;
    settings.colorOffset = Vec4d(PreviewColorOffset, PreviewColorOffset, PreviewColorOffset, 0.0);
    settings.overrideVignetteIntensity = true;
    settings.vignetteIntensity = PreviewVignette;
    settings.overrideAmbientOcclusionIntensity = true;
    settings.ambientOcclusionIntensity = PreviewOcclusionIntensity;
    settings.overrideAmbientOcclusionRadius = true;
    settings.ambientOcclusionRadius = PreviewOcclusionRadius;
    return settings;
}

} // namespace

Result<UniquePtr<EditorPreviewScene>>
EditorPreviewScene::Create(Allocator& allocator, PreviewWorldHost& host, StringView name,
                           const AssetPreviewProfile& profile) noexcept {
    auto world = host.MakeWorld(name);
    if (!world) {
        return Result<UniquePtr<EditorPreviewScene>>::Failure(world.Error());
    }

    auto scene =
        UniquePtr<EditorPreviewScene>::TryMake(allocator, allocator, host, Move(world.Value()));
    if (!scene) {
        return Result<UniquePtr<EditorPreviewScene>>::Failure(scene.Error());
    }

    Result<void> built = scene.Value()->Build();
    if (built) {
        built = scene.Value()->ApplyProfile(profile);
    }

    if (built) {
        built = host.AddFrameClient(*scene.Value());
    }

    if (!built) {
        return Result<UniquePtr<EditorPreviewScene>>::Failure(built.Error());
    }

    return scene;
}

EditorPreviewScene::EditorPreviewScene(Allocator& allocator, PreviewWorldHost& host,
                                       UniquePtr<World>&& world) noexcept
    : allocator_(allocator), host_(host), world_(Move(world)) {
}

EditorPreviewScene::~EditorPreviewScene() noexcept {
    if (settings_ != nullptr) {
        (void)settings_->OnSynced().Remove(settingsSynced_);
    }

    host_.RemoveFrameClient(*this);
}

template <class T>
Result<void> EditorPreviewScene::AddRigComponent(ObjectHandle& out) noexcept {
    auto added = world_->AddComponent<T>(actor_);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    out = added.Value();
    const ObjectHandle root = root_;
    return world_->With<SceneComponent>(out, [root](SceneComponent& scene) noexcept {
        // 프로필을 바꿀 때 다시 움직인다.
        scene.SetMobility(ComponentMobility::Movable);
        return scene.AttachTo(root);
    });
}

Result<void> EditorPreviewScene::Build() noexcept {
    auto actor = world_->SpawnActor<Actor>();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    actor_ = actor.Value();
    auto root = world_->AddComponent<SceneComponent>(actor_);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    root_ = root.Value();
    const ObjectHandle rootHandle = root_;
    if (auto rooted = world_->With<Actor>(
            actor_,
            [rootHandle](Actor& value) noexcept { return value.SetRootComponent(rootHandle); });
        !rooted) {
        return rooted;
    }

    Result<void> set = AddRigComponent<DirectionalLightComponent>(directionalLight_);
    if (set) {
        set = AddRigComponent<SkyLightComponent>(skyLight_);
    }

    if (set) {
        set = AddRigComponent<StaticMeshComponent>(sky_);
    }

    if (set) {
        set = AddRigComponent<StaticMeshComponent>(floor_);
    }

    if (set) {
        set = AddRigComponent<PostProcessComponent>(postProcess_);
    }

    if (!set) {
        return set;
    }

    Allocator& allocator = allocator_;
    set = world_->With<SkyLightComponent>(
        skyLight_, [&allocator](SkyLightComponent& light) noexcept -> Result<void> {
            SoftObjectRef<Object> cubemap(allocator);
            if (auto assigned = cubemap.TryAssign(PreviewStudioCubemapId, {}); !assigned) {
                return assigned;
            }

            if (auto typed = light.SetSourceType(SkyLightSourceType::SpecifiedCubemap); !typed) {
                return typed;
            }

            // 바닥을 끈 물체도 아래쪽 빛을 받는다(그림의 아래 반구를 쓴다).
            if (auto lower = light.SetLowerHemisphereIsBlack(false); !lower) {
                return lower;
            }

            return light.SetCubemap(cubemap);
        });
    if (set) {
        set = SetUpMesh(sky_, PreviewSphereMeshId, PreviewSkyMaterialId);
    }

    if (set) {
        set = SetUpMesh(floor_, PreviewCylinderMeshId, PreviewFloorMaterialId);
    }

    if (set) {
        set = ScaleSky(MinimumSkyDiameter);
    }

    if (set) {
        set = PlaceFloor(0.0, MinimumFloorDiameter);
    }

    if (set) {
        set = world_->With<PostProcessComponent>(
            postProcess_, [](PostProcessComponent& volume) noexcept -> Result<void> {
                volume.SetUnbound(true);
                return Result<void>::Success();
            });
    }

    return set;
}

Result<void> EditorPreviewScene::SetUpMesh(ObjectHandle component, AssetId mesh,
                                           AssetId material) noexcept {
    SoftObjectRef<StaticMesh> meshRef(allocator_);
    SoftObjectRef<MaterialBase> materialRef(allocator_);
    if (auto assigned = meshRef.TryAssign(mesh, {}); !assigned) {
        return assigned;
    }

    if (auto assigned = materialRef.TryAssign(material, {}); !assigned) {
        return assigned;
    }

    return world_->With<StaticMeshComponent>(
        component, [&](StaticMeshComponent& value) noexcept -> Result<void> {
            value.SetCastShadow(false);
            if (auto set = value.SetCollisionEnabled(CollisionEnabled::NoCollision); !set) {
                return set;
            }

            if (auto set = value.SetMaterial(0, materialRef); !set) {
                return set;
            }

            return value.SetStaticMesh(meshRef);
        });
}

Result<void> EditorPreviewScene::ApplyProfile(const AssetPreviewProfile& profile) noexcept {
    // 다 적용한 뒤에 돌린다. 앞 프로필의 속도로 돌지 않는다.
    rotatesLighting_ = false;
    Result<void> set = world_->With<DirectionalLightComponent>(
        directionalLight_, [&](DirectionalLightComponent& light) noexcept -> Result<void> {
            if (auto intensity = light.SetIntensity(profile.directionalLightIntensity);
                !intensity) {
                return intensity;
            }

            return light.SetLightColor(profile.directionalLightColor);
        });
    if (set) {
        set = world_->With<SkyLightComponent>(skyLight_, [&](SkyLightComponent& light) noexcept {
            return light.SetIntensity(profile.skyLightIntensity);
        });
    }

    const PreviewRigState rig = PreviewRigOf(profile);
    const bool keepsAngles = hasTurned_ && rig.lightPitch == appliedRig_.lightPitch &&
                             rig.lightYaw == appliedRig_.lightYaw &&
                             rig.skyRotation == appliedRig_.skyRotation;
    if (set && !keepsAngles) {
        set = SetLightDirection(rig.lightPitch, rig.lightYaw);
        if (set) {
            set = SetSkyRotation(rig.skyRotation);
        }

        appliedRig_ = rig;
        hasTurned_ = false;
    }

    if (set) {
        exposureCompensation_ = profile.exposureCompensation;
        postProcessing_ = profile.postProcessing;
        set = ApplyPostProcess();
    }

    if (set && !math::IsFinite(profile.rotationSpeed)) {
        set = Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (set) {
        rotatesLighting_ = profile.rotateLighting;
        rotationSpeed_ = static_cast<double>(profile.rotationSpeed);
        SetEnvironmentVisible(profile.showEnvironment);
        SetFloorVisible(profile.showFloor);
    }

    return set;
}

Result<void> EditorPreviewScene::ApplyPostProcess() noexcept {
    const PostProcessSettings settings = PreviewPostProcess(exposureCompensation_, postProcessing_);
    return world_->With<PostProcessComponent>(postProcess_,
                                              [&settings](PostProcessComponent& volume) noexcept {
                                                  return volume.SetSettings(settings);
                                              });
}

Result<void> EditorPreviewScene::SetPostProcessingEnabled(bool enabled) noexcept {
    postProcessing_ = enabled;
    return ApplyPostProcess();
}

Result<void> EditorPreviewScene::FollowSettings(config::ConfigContext& settings) noexcept {
    if (settings_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto handle = settings.OnSynced().TryAddLambda(
        [this](const config::SyncChanges& changes) noexcept { OnSettingsSynced(changes); });
    if (!handle) {
        return Result<void>::Failure(handle.Error());
    }

    settings_ = &settings;
    settingsSynced_ = handle.Value();
    return ApplySettings();
}

Result<void> EditorPreviewScene::ApplySettings() noexcept {
    ++settingsRevision_;
    const AssetPreviewSettings* settings = FindPreviewSettings(settings_);
    const usize selected = settings != nullptr ? SelectedPreviewProfileIndex(*settings) : 0;
    const usize count = settings != nullptr ? settings->profiles.Size() : 0;
    if (selected != appliedProfile_ || count != appliedProfileCount_) {
        // 다른 프로필은 저장된 각에서 시작한다. 목록이 늘거나 줄면 같은 번호도 다른 프로필일 수
        // 있다.
        appliedProfile_ = selected;
        appliedProfileCount_ = count;
        hasTurned_ = false;
    }

    const AssetPreviewProfile fallback(allocator_);
    const AssetPreviewProfile* profile = ConfiguredPreviewProfile(settings_);
    return ApplyProfile(profile != nullptr ? *profile : fallback);
}

void EditorPreviewScene::OnSettingsSynced(const config::SyncChanges& changes) noexcept {
    for (const TypeId type : changes.settings) {
        if (type != GeneratedType<AssetPreviewSettings>::Id()) {
            continue;
        }

        if (auto applied = ApplySettings(); !applied) {
            Log::Warning(LogEditorViewport,
                         "The preview World {Name} could not apply its settings ({Error})",
                         world_->Name(), ErrorCodeName(applied.Error()));
        }

        return;
    }
}

Result<void> EditorPreviewScene::SetSkyRotation(double degrees) noexcept {
    if (!math::IsFinite(degrees)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return TurnSky(NormalizePreviewRig({.skyRotation = degrees}).skyRotation, 0.0);
}

Result<void> EditorPreviewScene::TurnSky(double wrapped, double skyLightStep) noexcept {
    // 하늘빛은 그림을 +각으로 돌려 읽으므로(SkyLightCapture.rsf) World에서는 −각만큼 돈 것으로
    // 보인다. 하늘 구는 로컬 방향으로 그림을 읽으니 메시를 −각으로 돌려야 배경과 빛이 맞는다.
    const Quatd turn = Rotator<double>(0.0, -wrapped, 0.0).ToQuaternion();
    if (auto turned = world_->With<SceneComponent>(
            sky_,
            [&turn](SceneComponent& scene) noexcept { return scene.SetRelativeRotation(turn); });
        !turned) {
        return turned;
    }

    skyRotation_ = wrapped;
    const double apart = math::Abs(wrapped - skyLightRotation_);
    if (math::Min(apart, PreviewFullTurn - apart) < skyLightStep) {
        return Result<void>::Success();
    }

    if (auto turned = world_->With<SkyLightComponent>(skyLight_,
                                                      [wrapped](SkyLightComponent& light) noexcept {
                                                          return light.SetSourceCubemapAngle(
                                                              static_cast<float>(wrapped));
                                                      });
        !turned) {
        return turned;
    }

    skyLightRotation_ = wrapped;
    return Result<void>::Success();
}

Result<void> EditorPreviewScene::SetLightDirection(double pitch, double yaw) noexcept {
    if (!math::IsFinite(pitch) || !math::IsFinite(yaw)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PreviewRigState turned = NormalizePreviewRig({.lightPitch = pitch, .lightYaw = yaw});
    const Quatd aim = Rotator<double>(turned.lightPitch, turned.lightYaw, 0.0).ToQuaternion();
    if (auto aimed = world_->With<SceneComponent>(
            directionalLight_,
            [&aim](SceneComponent& scene) noexcept { return scene.SetRelativeRotation(aim); });
        !aimed) {
        return aimed;
    }

    lightPitch_ = turned.lightPitch;
    lightYaw_ = turned.lightYaw;
    return Result<void>::Success();
}

void EditorPreviewScene::SetEnvironmentVisible(bool visible) noexcept {
    environmentVisible_ = visible;
    ApplyBackdrop();
}

void EditorPreviewScene::SetFloorVisible(bool visible) noexcept {
    floorVisible_ = visible;
    ApplyBackdrop();
}

void EditorPreviewScene::SetBackdropHidden(bool hidden) noexcept {
    if (backdropHidden_ != hidden) {
        backdropHidden_ = hidden;
        ApplyBackdrop();
    }
}

void EditorPreviewScene::ApplyBackdrop() noexcept {
    const auto show = [this](ObjectHandle component, bool visible) noexcept {
        const bool shown = visible && !backdropHidden_;
        (void)world_->With<SceneComponent>(
            component, [shown](SceneComponent& scene) noexcept { scene.SetVisibility(shown); });
    };
    show(sky_, environmentVisible_);
    show(floor_, floorVisible_);
}

Result<void> EditorPreviewScene::FitToTarget(const Box<double>& bounds) noexcept {
    const Vec3d center = bounds.Center();
    const Vec3d half = bounds.HalfExtents();
    const bool finite = math::IsFinite(center.x) && math::IsFinite(center.y) &&
                        math::IsFinite(center.z) && math::IsFinite(half.x) &&
                        math::IsFinite(half.y) && math::IsFinite(half.z);
    if (!finite || half.x < 0.0 || half.y < 0.0 || half.z < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double radius = math::Sqrt(half.x * half.x + half.y * half.y + half.z * half.z);
    const double reach = math::Max(math::Abs(center.x), math::Abs(center.y)) + radius;
    if (auto placed = PlaceFloor(center.z - half.z - PreviewFloorGap,
                                 math::Max(MinimumFloorDiameter, reach * FloorDiameterPerRadius));
        !placed) {
        return placed;
    }

    return ScaleSky(math::Max(MinimumSkyDiameter, math::Max(reach, math::Abs(center.z) + radius) *
                                                      SkyDiameterPerRadius));
}

Result<void> EditorPreviewScene::ScaleSky(double diameter) noexcept {
    const Vec3d scale = Vec3d::Splat(diameter / PreviewShapeSize);
    return world_->With<SceneComponent>(
        sky_, [&scale](SceneComponent& scene) noexcept { return scene.SetRelativeScale(scale); });
}

Result<void> EditorPreviewScene::PlaceFloor(double top, double diameter) noexcept {
    const Vec3d scale(diameter / PreviewShapeSize, diameter / PreviewShapeSize,
                      PreviewFloorThickness / PreviewShapeSize);
    const Vec3d location(0.0, 0.0, top - PreviewFloorThickness * 0.5);
    auto placed =
        world_->With<SceneComponent>(floor_, [&](SceneComponent& scene) noexcept -> Result<void> {
            if (auto scaled = scene.SetRelativeScale(scale); !scaled) {
                return scaled;
            }

            return scene.SetRelativeLocation(location);
        });
    if (placed) {
        floorTop_ = top;
        floorRadius_ = diameter * 0.5;
    }

    return placed;
}

Result<void> EditorPreviewScene::SetTicking(bool ticking) noexcept {
    // Tick은 시작한 Actor와 컴포넌트만 부른다.
    if (ticking && world_->State() == WorldState::Initialized) {
        if (auto begun = world_->BeginPlay(); !begun) {
            return begun;
        }
    }

    ticking_ = ticking;
    return Result<void>::Success();
}

Result<void> EditorPreviewScene::RotateLighting(double seconds) noexcept {
    // 하늘의 각은 World에서 반대로 도므로 빛의 yaw를 빼야 함께 돈다(SetSkyRotation).
    const double turned = rotationSpeed_ * seconds;
    if (!math::IsFinite(turned)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    hasTurned_ = true;
    const double wrapped = NormalizePreviewRig({.skyRotation = skyRotation_ + turned}).skyRotation;
    if (auto sky = TurnSky(wrapped, PreviewSkyLightStep); !sky) {
        return sky;
    }

    return SetLightDirection(lightPitch_, lightYaw_ - turned);
}

void EditorPreviewScene::UpdateFrame(double seconds) noexcept {
    Result<void> updated = IsLightingRotating() ? RotateLighting(seconds) : Result<void>::Success();
    if (updated) {
        updated = ticking_ ? world_->Tick(seconds) : world_->UpdateEditorFrame(seconds);
    }

    NoteFrameError(updated);
}

void EditorPreviewScene::NoteFrameError(const Result<void>& updated) noexcept {
    const ErrorCode error = updated ? ErrorCode::None : updated.Error();
    if (error != ErrorCode::None && error != reportedFrameError_) {
        Log::Error(LogEditorViewport,
                   "The preview World {Name} could not run its frame updates ({Error})",
                   world_->Name(), ErrorCodeName(error));
    }

    reportedFrameError_ = error;
}

} // namespace rocks::editor
