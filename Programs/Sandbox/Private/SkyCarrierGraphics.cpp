#include "SkyCarrierGraphics.h"

#include "ScreenDebugView.h"
#include "ScreenHost.h"
#include "SkyCarrierTunnelScene.h"

#include <Config/ConfigContext.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameInstanceClient.h>
#include <HostConfig/HostSettings.h>
#include <Platform/File.h>
#include <Renderer/TemporalUpscalerSelection.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/World.h>

namespace sandbox {

namespace {

using namespace rocks;

inline constexpr LogCategory LogSkyCarrierGraphics{"Sandbox.SkyCarrierGraphics"};

// 이 옵션이 쓴 설정을 한꺼번에 지울 때 쓰는 이름이다.
constexpr StringView SettingsTag = "graphics-options";
constexpr StringView RenderPrefix = "render.";
constexpr StringView QualityPrefix = "quality.";
constexpr StringView PostPrefix = "post.";
constexpr StringView UpscalerName = "render.temporal_upscaler";
constexpr StringView UpscalerQualityName = "render.upscaler_quality";
constexpr StringView WindowModeName = "window.mode";
constexpr StringView WindowSizeName = "window.size";
constexpr StringView MonitorName = "window.monitor";
constexpr StringView MonitorCountName = "window.monitors";
constexpr StringView UpscalingName = "window.upscaling";
constexpr StringView ScaleName = "render.screen_percentage";
constexpr StringView AntiAliasingName = "render.anti_aliasing.method";
constexpr StringView GiName = "post.gi";
constexpr StringView ReflectionsName = "post.reflections";
constexpr StringView ReflectionQualityName = "quality.reflections";
constexpr StringView TripleBufferName = "window.triple_buffer";
constexpr StringView FramesInFlightName = "window.frames_in_flight";
constexpr StringView FrameGenerationName = "render.frame_generation";
constexpr StringView RayShadowsName = "render.ray_shadows.enabled";
constexpr StringView RadiaRaysName = "render.radia.hardware_ray_tracing";
constexpr StringView RadiaHitLightingName = "render.radia.hardware_ray_tracing.lighting_mode";
constexpr StringView ScreenReflectionQualityName = "render.ssr.quality";
constexpr StringView PolyteName = "render.polyte.enabled";
constexpr StringView SaveFolder = "RocksSandbox";
constexpr uint64 MaxSaveBytes = 64 * 1024;

// 후처리 값의 이름과 아무것도 고르지 않았을 때의 값이다(PostProcessSettings의 기본값과 데모의
// 후처리 — SkyCarrierShowcase.cpp).
enum PostValue : uint8 {
    PostGi,
    PostReflections,
    PostAo,
    PostBloom,
    PostGrain,
    PostFringe,
    PostVignette,
    PostCount
};
constexpr StringView PostNames[] = {GiName,       ReflectionsName, "post.ao",      "post.bloom",
                                    "post.grain", "post.fringe",   "post.vignette"};
constexpr StringView OsdNames[] = {"osd.frame_rate", "osd.frame_time", "osd.resolution",
                                   "osd.corner"};
static_assert(sizeof(OsdNames) / sizeof(OsdNames[0]) == SkyCarrierOsd::ItemCount);
constexpr StringView DebugNames[] = {"debug.view",           "debug.polyte", "debug.radia",
                                     "debug.distance_field", "debug.post",   "debug.path_tracing"};
static_assert(sizeof(DebugNames) / sizeof(DebugNames[0]) == SkyCarrierDebug::ItemCount);
// debug.view의 값이다. 이보다 작으면 렌더러의 보기 모드다. 옵션 표에 수로 적혀 있으므로 보기 모드가
// 늘어도 밀리지 않게 떨어뜨려 둔다.
enum DebugKind : uint32 {
    ViewPolyte = 100,
    ViewRadia,
    ViewDistanceField,
    ViewPostProcess
};
static_assert(render::LastRenderViewMode < ViewPolyte);
constexpr float PostStart[] = {0.0f, 1.0f, 0.7f, 0.675f, 0.0f, 0.0f, 0.4f};
static_assert(sizeof(PostNames) / sizeof(PostNames[0]) == PostCount &&
              sizeof(PostStart) / sizeof(PostStart[0]) == PostCount);
// 데모와 터널의 후처리(0)보다 위다.
constexpr float PostPriority = 100.0f;

// post.gi와 post.reflections의 값이다.
constexpr DynamicGlobalIlluminationMethod GiMethods[] = {
    DynamicGlobalIlluminationMethod::None, DynamicGlobalIlluminationMethod::VoxelConeTracing,
    DynamicGlobalIlluminationMethod::Radia, DynamicGlobalIlluminationMethod::RayTraced};
constexpr ReflectionMethod ReflectionMethods[] = {
    ReflectionMethod::None, ReflectionMethod::ScreenSpace, ReflectionMethod::Radia,
    ReflectionMethod::RayTraced};
// Radia를 고른 값이다(두 표의 자리).
constexpr StringView RadiaValue = "2";
// 광선 추적을 고른 값이다(두 표의 자리).
constexpr StringView RayTracedValue = "3";
// render.temporal_upscaler의 DLSS다.
constexpr StringView DlssValue = "2";
// 화면 공간 반사를 고른 값이다.
constexpr StringView ScreenReflectionValue = "1";
// render.ssr.quality의 값 전부다.
constexpr StringView ScreenReflectionQualities[] = {"0", "1", "2", "3", "4"};

constexpr uint32 StartFrameLimit = 60;
constexpr double ValueTolerance = 1.0e-4;

bool Same(StringView left, StringView right) noexcept {
    return left == right;
}

// 참·거짓 설정의 true는 1, false는 0이다.
double NumberOf(StringView text) noexcept {
    if (Same(text, "true")) {
        return 1.0;
    }

    const auto number = TryParseDouble(text);
    return number ? number.Value() : 0.0;
}

// 같은 값인가다. 묶음과 줄이 같은 수를 다르게 적을 수 있어(1과 1.0) 수로도 견준다.
bool SameValue(StringView left, StringView right) noexcept {
    if (Same(left, right)) {
        return true;
    }

    const auto first = TryParseDouble(left);
    const auto second = TryParseDouble(right);
    return first && second && math::Abs(first.Value() - second.Value()) <= ValueTolerance;
}

// 엔진 설정의 이름인가다.
bool IsEngineSetting(StringView name) noexcept {
    return name.StartsWith(RenderPrefix, StringComparison::CaseSensitive) ||
           name.StartsWith(QualityPrefix, StringComparison::CaseSensitive);
}

uint32 CountOf(StringView text) noexcept {
    return static_cast<uint32>(NumberOf(text));
}

// window.mode의 값(옵션 표의 0·1·2)이다.
platform::WindowMode ModeOf(StringView text) noexcept {
    switch (CountOf(text)) {
    case 2:
        return platform::WindowMode::Fullscreen;
    case 1:
        return platform::WindowMode::WindowedFullscreen;
    default:
        return platform::WindowMode::Windowed;
    }
}

// `<너비>x<높이>`다(표의 상수라 모양이 정해져 있다).
void SizeOf(StringView text, uint32& width, uint32& height) noexcept {
    usize split = 0;
    while (split < text.ByteCount() && text.Data()[split] != 'x') {
        ++split;
    }

    width = CountOf(text.SliceBytes(0, split));
    height = split < text.ByteCount()
                 ? CountOf(text.SliceBytes(split + 1, text.ByteCount() - split - 1))
                 : 0;
}

Result<void> SaveDirectory(String& out) noexcept {
    if (auto found = UserDataDirectory(out); !found) {
        return found;
    }

    if (auto added = out.TryAppend("/"); !added) {
        return added;
    }

    return out.TryAppend(SaveFolder);
}

} // namespace

SkyCarrierGraphics::SkyCarrierGraphics(Allocator& allocator, Engine& engine,
                                       GameInstanceClient& client, platform::Window& window,
                                       screen::ScreenHost& screen,
                                       const SkyCarrierGraphicsStart& start) noexcept
    : allocator_(allocator), engine_(engine), client_(client), window_(window), screen_(screen),
      saveFile_(start.saveFile), startMode_(window.GetWindowMode()),
      startMonitor_(window.MonitorIndex()), startWidth_(window.Width()),
      startHeight_(window.Height()), frameLimit_(StartFrameLimit) {
    static_assert(PostValueCount == PostCount);
    for (usize option = 0; option < SkyCarrierGraphicsOptionCount; ++option) {
        chosen_[option] = Custom;
        draft_[option] = Custom;
        repicked_[option] = Custom;
    }

    for (usize index = 0; index < PostValueCount; ++index) {
        postStart_[index] = PostStart[index];
    }

    postStart_[PostGi] = start.globalIllumination;
    postStart_[PostReflections] = start.reflections;
    for (usize index = 0; index < PostValueCount; ++index) {
        post_[index] = postStart_[index];
    }

    if (const auto radia = screen_.DebugView().radia; radia != render::RadiaVisualization::None) {
        debug_.values[SkyCarrierDebug::View] = ViewRadia;
        debug_.values[SkyCarrierDebug::Radia] = static_cast<uint32>(radia);
    }

    startDebug_ = debug_;
    upscaling_ = !Matches(UpscalerName, "0") || !Matches(ScaleName, "100");
    startUpscaling_ = upscaling_;
    for (usize option = 0; option < SkyCarrierGraphicsOptionCount; ++option) {
        start_[option] = Selected(option);
    }

    for (const StringView quality : ScreenReflectionQualities) {
        if (Holds(ScreenReflectionQualityName, quality)) {
            startScreenReflections_ = quality;
        }
    }
}

void SkyCarrierGraphics::Stage(usize option, usize choice) noexcept {
    const SkyCarrierGraphicsChoice& picked = SkyCarrierGraphicsOptions()[option].choices[choice];
    // 고른 뒤 다른 길로 바뀐 값(끌어서 바꾼 창 크기)은 같은 값을 다시 골라도 적용한다. 적용하지
    // 않고 버리면 되돌린다(Discard).
    if (chosen_[option] == static_cast<int32>(choice) && !Matches(picked)) {
        repicked_[option] = chosen_[option];
        chosen_[option] = Custom;
    }

    Choose(option, choice);
    LinkDisplay(option);
    // 함께 고를 값은 그 값 하나만 가진 줄에서 찾는다.
    StringView rest(picked.companions);
    StringView name;
    StringView value;
    while (NextSkyCarrierAssignment(rest, name, value)) {
        DraftSingle(name, value);
    }

    LinkScaling();
}

void SkyCarrierGraphics::DraftSingle(StringView name, StringView value) noexcept {
    const auto options = SkyCarrierGraphicsOptions();
    for (usize option = 0; option < options.Size(); ++option) {
        const auto choices = options[option].choices;
        for (usize index = 0; index < choices.Size(); ++index) {
            StringView single(choices[index].assignments);
            StringView otherName;
            StringView otherValue;
            if (NextSkyCarrierAssignment(single, otherName, otherValue) && single.IsEmpty() &&
                Same(otherName, name) && Same(otherValue, value)) {
                draft_[option] = static_cast<int32>(index);
            }
        }
    }
}

// 창에서는 업스케일을 켜야 배율이, 꺼야 안티에일리어싱이 보인다. 저장한 파일과 시작 인자는 보이지
// 않는 줄도 고를 수 있으므로 여기서 맞춘다: 배율만 고르면 TSR 업스케일을 켜고, 업스케일러를 고르면
// 안티에일리어싱 줄은 버린다(업스케일러가 정한다).
void SkyCarrierGraphics::LinkScaling() noexcept {
    const auto options = SkyCarrierGraphicsOptions();
    StringView scale;
    if (WillMatch(UpscalingName, "0")) {
        if (!FindValue(draft_, ScaleName, scale) || SameValue(scale, "100")) {
            return;
        }

        const int32 upscaler = OptionOf(UpscalingName);
        for (usize index = 0; index < options[static_cast<usize>(upscaler)].choices.Size();
             ++index) {
            StringView value;
            if (FindAssignment(options[static_cast<usize>(upscaler)].choices[index],
                               AntiAliasingName, value)) {
                draft_[upscaler] = static_cast<int32>(index);
                break;
            }
        }
    }

    draft_[OptionOf(AntiAliasingName)] = Custom;
}

int32 SkyCarrierGraphics::OptionOf(StringView name) noexcept {
    const auto options = SkyCarrierGraphicsOptions();
    for (usize option = 0; option < options.Size(); ++option) {
        StringView rest(options[option].choices[0].assignments);
        StringView first;
        StringView value;
        if (NextSkyCarrierAssignment(rest, first, value) && Same(first, name)) {
            return static_cast<int32>(option);
        }
    }

    Log::Fatal(LogSkyCarrierGraphics, "No graphics option sets {Name}", name);
}

bool SkyCarrierGraphics::FindAssignment(const SkyCarrierGraphicsChoice& choice, StringView name,
                                        StringView& value) noexcept {
    StringView rest(choice.assignments);
    StringView other;
    StringView assigned;
    while (NextSkyCarrierAssignment(rest, other, assigned)) {
        if (Same(other, name)) {
            value = assigned;
            return true;
        }
    }

    return false;
}

void SkyCarrierGraphics::StageReset() noexcept {
    for (int32& choice : draft_) {
        choice = Custom;
    }
}

void SkyCarrierGraphics::Discard() noexcept {
    for (usize option = 0; option < SkyCarrierGraphicsOptionCount; ++option) {
        if (repicked_[option] != Custom) {
            chosen_[option] = repicked_[option];
            repicked_[option] = Custom;
        }

        draft_[option] = chosen_[option];
    }
}

void SkyCarrierGraphics::Select(usize option, usize choice) noexcept {
    Stage(option, choice);
    Commit();
}

void SkyCarrierGraphics::Reset() noexcept {
    StageReset();
    Commit();
}

void SkyCarrierGraphics::Commit() noexcept {
    const auto options = SkyCarrierGraphicsOptions();
    bool changed[SkyCarrierGraphicsOptionCount];
    for (usize option = 0; option < options.Size(); ++option) {
        changed[option] = draft_[option] != Custom && IsPending(option);
    }

    bool display = RestoreWindow();
    for (usize option = 0; option < options.Size(); ++option) {
        chosen_[option] = draft_[option];
        repicked_[option] = Custom;
    }

    Apply();
    for (usize option = 0; option < options.Size(); ++option) {
        StringView value;
        const auto choices = options[option].choices;
        StringView rest(choices[0].assignments);
        StringView name;
        while (changed[option] && NextSkyCarrierAssignment(rest, name, value)) {
            movesMonitor_ |= Same(name, MonitorName);
            display |= movesMonitor_ || Same(name, WindowModeName) || Same(name, WindowSizeName);
        }
    }

    if (display) {
        ApplyDisplay();
    }

    // 창은 바뀐 줄만 다시 정한다: 창 표면을 까닭 없이 다시 만들지 않는다.
    for (usize option = 0; option < options.Size(); ++option) {
        if (changed[option]) {
            ApplyWindow(options[option].choices[static_cast<usize>(chosen_[option])]);
        }
    }

    LogChoices();
}

bool SkyCarrierGraphics::IsApplying() const noexcept {
    const config::ConfigContext* const settings = engine_.Settings();
    return settings != nullptr && settings->HasPendingChanges();
}

void SkyCarrierGraphics::LogChoices() const noexcept {
    // 길면 뒤의 줄이 잘린다. 표의 앞쪽이 품질과 창이라 중요한 것이 먼저다.
    char storage[2048];
    FixedStringBuilder text{Span<char>(storage)};
    const auto options = SkyCarrierGraphicsOptions();
    for (usize option = 0; option < options.Size(); ++option) {
        if (chosen_[option] != Custom) {
            (void)text.TryAppendFormat(
                "{}{} = {}", text.View().IsEmpty() ? "" : ", ", options[option].label,
                options[option].choices[static_cast<usize>(chosen_[option])].label);
        }
    }

    Log::Info(LogSkyCarrierGraphics, "Graphics options: {Options}",
              text.View().IsEmpty() ? StringView("defaults") : text.View());
}

bool SkyCarrierGraphics::HasChoices() const noexcept {
    for (const int32 choice : chosen_) {
        if (choice != Custom) {
            return true;
        }
    }

    return false;
}

// Borderless는 늘 모니터의 지금 해상도라 크기와 함께 고를 수 없다. 크기를 고르면 그 해상도로 바꾸는
// Fullscreen이 되고, Borderless를 고르면 고른 크기를 지운다.
void SkyCarrierGraphics::LinkDisplay(usize option) noexcept {
    const auto options = SkyCarrierGraphicsOptions();
    StringView rest(options[option].choices[static_cast<usize>(draft_[option])].assignments);
    StringView name;
    StringView value;
    if (!NextSkyCarrierAssignment(rest, name, value) ||
        DraftMode() != platform::WindowMode::WindowedFullscreen) {
        return;
    }

    const bool sized = Same(name, WindowSizeName);
    if (!sized && !Same(name, WindowModeName)) {
        return;
    }

    for (usize other = 0; other < options.Size(); ++other) {
        const auto choices = options[other].choices;
        for (usize index = 0; index < choices.Size(); ++index) {
            StringView single(choices[index].assignments);
            StringView otherName;
            StringView otherValue;
            if (!NextSkyCarrierAssignment(single, otherName, otherValue)) {
                continue;
            }

            if (sized && Same(otherName, WindowModeName) &&
                ModeOf(otherValue) == platform::WindowMode::Fullscreen) {
                draft_[other] = static_cast<int32>(index);
            }
        }
    }

    if (!sized) {
        DropSize();
    }
}

void SkyCarrierGraphics::DropSize() noexcept {
    const auto options = SkyCarrierGraphicsOptions();
    for (usize option = 0; option < options.Size(); ++option) {
        StringView rest(options[option].choices[0].assignments);
        StringView name;
        StringView value;
        if (NextSkyCarrierAssignment(rest, name, value) && Same(name, WindowSizeName)) {
            draft_[option] = Custom;
        }
    }
}

platform::WindowMode SkyCarrierGraphics::DraftMode() const noexcept {
    StringView value;
    if (FindValue(draft_, WindowModeName, value)) {
        return ModeOf(value);
    }

    // 초안이 정하지 않으면 적용할 때 시작한 창으로 돌아간다.
    return startMode_;
}

void SkyCarrierGraphics::Choose(usize option, usize choice) noexcept {
    const auto options = SkyCarrierGraphicsOptions();
    draft_[option] = static_cast<int32>(choice);
    // 이 줄이 정하는 이름을 뒤의 줄이 이미 골랐으면 그 줄은 이제 이 줄을 따른다(품질 묶음을 고르면
    // 따로 고른 그림자가 묶음의 값이 된다).
    for (usize other = option + 1; other < options.Size(); ++other) {
        if (draft_[other] == Custom) {
            continue;
        }

        StringView rest(options[other].choices[static_cast<usize>(draft_[other])].assignments);
        StringView name;
        StringView value;
        bool shared = false;
        while (!shared && NextSkyCarrierAssignment(rest, name, value)) {
            StringView mine(options[option].choices[choice].assignments);
            StringView mineName;
            StringView mineValue;
            while (!shared && NextSkyCarrierAssignment(mine, mineName, mineValue)) {
                shared = Same(name, mineName);
            }
        }

        if (shared) {
            draft_[other] = Custom;
        }
    }
}

void SkyCarrierGraphics::Apply() noexcept {
    config::ConfigContext* const settings = engine_.Settings();
    if (settings == nullptr) {
        return;
    }

    if (auto cleared = settings->Unset(config::ConfigLayer::Console, SettingsTag); !cleared) {
        Log::Error(LogSkyCarrierGraphics, "The graphics options could not be cleared: {Error}",
                   ErrorCodeName(cleared.Error()));
        return;
    }

    for (usize index = 0; index < PostValueCount; ++index) {
        post_[index] = postStart_[index];
        postChosen_[index] = false;
    }

    // 업스케일을 껐으면 설정 파일이나 시작 인자가 고른 업스케일러도 끈다. 업스케일러로
    // 안티에일리어싱을 하는 줄(DLAA)은 아래에서 다시 고른다.
    StringView upscaling;
    if (FindValue(chosen_, UpscalingName, upscaling) && Same(upscaling, "0")) {
        if (auto added = settings->AddAssignment(config::ConfigLayer::Console, SettingsTag,
                                                 UpscalerName, "0");
            !added) {
            Log::Error(LogSkyCarrierGraphics, "The upscaler could not be turned off: {Error}",
                       ErrorCodeName(added.Error()));
        }
    }

    const auto options = SkyCarrierGraphicsOptions();
    for (usize option = 0; option < options.Size(); ++option) {
        if (chosen_[option] == Custom) {
            continue;
        }

        StringView rest(options[option].choices[static_cast<usize>(chosen_[option])].assignments);
        StringView name;
        StringView value;
        while (NextSkyCarrierAssignment(rest, name, value)) {
            if (IsEngineSetting(name)) {
                if (auto added = settings->AddAssignment(config::ConfigLayer::Console, SettingsTag,
                                                         name, value);
                    !added) {
                    Log::Error(LogSkyCarrierGraphics,
                               "The graphics option {Option} could not set {Name} to {Value}: "
                               "{Error}",
                               StringView(options[option].label), name, value,
                               ErrorCodeName(added.Error()));
                }

                continue;
            }

            for (usize index = 0; index < PostValueCount; ++index) {
                if (Same(name, PostNames[index])) {
                    post_[index] = static_cast<float>(NumberOf(value));
                    postChosen_[index] = true;
                }
            }
        }
    }

    if (auto applied = ApplyPost(); !applied) {
        Log::Error(LogSkyCarrierGraphics,
                   "The post process values of the graphics options could not be set: {Error}",
                   ErrorCodeName(applied.Error()));
    }
}

Result<void> SkyCarrierGraphics::ApplyPost() noexcept {
    World* world = nullptr;
    auto borrowed = client_.WithInstance(
        [&world](GameInstance& game) noexcept { world = game.CurrentWorld(); });
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    if (world == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (postComponent_.IsNull()) {
        bool any = false;
        for (const bool chosen : postChosen_) {
            any |= chosen;
        }

        if (!any) {
            return Result<void>::Success();
        }

        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto made = world->AddComponent<PostProcessComponent>(actor.Value());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        postComponent_ = made.Value();
    }

    const DynamicGlobalIlluminationMethod gi = GiMethods[static_cast<usize>(post_[PostGi])];
    // Radia와 광선 추적만 벽이 하늘빛을 막는 것을 스스로 계산한다.
    SetSkyCarrierTunnelOpen(*world, postChosen_[PostGi] &&
                                        (gi == DynamicGlobalIlluminationMethod::Radia ||
                                         gi == DynamicGlobalIlluminationMethod::RayTraced));
    PostProcessSettings settings;
    settings.overrideDynamicGlobalIlluminationMethod = postChosen_[PostGi];
    settings.dynamicGlobalIlluminationMethod = gi;
    settings.overrideReflectionMethod = postChosen_[PostReflections];
    settings.reflectionMethod = ReflectionMethods[static_cast<usize>(post_[PostReflections])];
    settings.overrideAmbientOcclusionIntensity = postChosen_[PostAo];
    settings.ambientOcclusionIntensity = post_[PostAo];
    // Radia는 화면 AO 대신 자기 AO를 쓴다. 시작할 때의 세기가 그 기본값(1, 상한)이다.
    settings.overrideRadiaAmbientOcclusionIntensity = postChosen_[PostAo];
    settings.radiaAmbientOcclusionIntensity = math::Min(post_[PostAo] / PostStart[PostAo], 1.0f);
    settings.overrideBloomIntensity = postChosen_[PostBloom];
    settings.bloomIntensity = post_[PostBloom];
    settings.overrideFilmGrainIntensity = postChosen_[PostGrain];
    settings.filmGrainIntensity = post_[PostGrain];
    settings.overrideSceneFringeIntensity = postChosen_[PostFringe];
    settings.sceneFringeIntensity = post_[PostFringe];
    settings.overrideVignetteIntensity = postChosen_[PostVignette];
    settings.vignetteIntensity = post_[PostVignette];
    return world->With<PostProcessComponent>(
        postComponent_, [&settings](PostProcessComponent& component) noexcept {
            component.SetUnbound(true);
            if (auto placed = component.SetPriority(PostPriority); !placed) {
                return placed;
            }

            return component.SetSettings(settings);
        });
}

void SkyCarrierGraphics::ApplyWindow(const SkyCarrierGraphicsChoice& choice) noexcept {
    StringView rest(choice.assignments);
    StringView name;
    StringView value;
    StringView last;
    while (NextSkyCarrierAssignment(rest, name, value)) {
        // 뒤의 줄이 다시 정하는 값은 그 줄이 적용한다.
        if (FindValue(chosen_, name, last) && SameValue(last, value)) {
            ApplyWindow(name, value);
        }
    }
}

void SkyCarrierGraphics::ApplyWindow(StringView name, StringView value) noexcept {
    if (Same(name, "window.vsync")) {
        screen_.SetVerticalSync(CountOf(value) != 0);
    } else if (Same(name, TripleBufferName)) {
        screen_.SetTripleBuffer(CountOf(value) != 0);
    } else if (Same(name, FramesInFlightName)) {
        screen_.SetFramesInFlight(CountOf(value));
    } else if (Same(name, "window.frame_limit")) {
        frameLimit_ = CountOf(value);
    } else if (Same(name, UpscalingName)) {
        upscaling_ = CountOf(value) != 0;
    }

    for (usize item = 0; item < SkyCarrierOsd::ItemCount; ++item) {
        if (Same(name, OsdNames[item])) {
            osd_.values[item] = CountOf(value);
        }
    }

    for (usize item = 0; item < SkyCarrierDebug::ItemCount; ++item) {
        if (Same(name, DebugNames[item])) {
            debug_.values[item] = CountOf(value);
            ApplyDebug();
        }
    }
}

void SkyCarrierGraphics::ApplyDebug() noexcept {
    const uint32 kind = debug_.values[SkyCarrierDebug::View];
    screen::ScreenDebugView view;
    if (kind <= render::LastRenderViewMode) {
        view.mode = static_cast<render::RenderViewMode>(kind);
    } else if (kind == ViewPolyte) {
        view.polyte =
            static_cast<render::PolyteVisualization>(debug_.values[SkyCarrierDebug::Polyte]);
    } else if (kind == ViewRadia) {
        view.radia = static_cast<render::RadiaVisualization>(debug_.values[SkyCarrierDebug::Radia]);
    } else if (kind == ViewDistanceField) {
        view.distanceField = static_cast<render::DistanceFieldVisualization>(
            debug_.values[SkyCarrierDebug::DistanceField]);
    } else {
        view.postProcess =
            static_cast<screen::PostProcessView>(debug_.values[SkyCarrierDebug::PostProcess]);
    }

    view.pathTracing = debug_.values[SkyCarrierDebug::PathTracing] != 0;
    screen_.SetDebugView(view);
}

// 창 모드와 크기는 함께 정해진다. 고르지 않은 것은 시작할 때의 값이다.
void SkyCarrierGraphics::ApplyDisplay() noexcept {
    StringView value;
    if (movesMonitor_) {
        ApplyMonitor();
        movesMonitor_ = false;
    }

    const platform::WindowMode mode =
        FindValue(chosen_, WindowModeName, value) ? ModeOf(value) : startMode_;
    uint32 width = 0;
    uint32 height = 0;
    const bool sized = FindValue(chosen_, WindowSizeName, value);
    if (sized) {
        SizeOf(value, width, height);
    }

    Result<void> applied = Result<void>::Success();
    if (mode == platform::WindowMode::Fullscreen) {
        applied = window_.SetFullscreenSize(
            IntVec2(static_cast<int32>(width), static_cast<int32>(height)));
    }

    if (applied) {
        applied = window_.SetWindowMode(mode);
    }

    // 창으로 돌아오면 창이 기억한 자리와 크기 그대로다. 옵션이 바꿨던 크기만 되돌린다.
    if (applied && mode == platform::WindowMode::Windowed) {
        if (sized) {
            applied = SetWindowSize(width, height);
        } else if (sizedWindow_ && startMode_ == platform::WindowMode::Windowed) {
            applied = SetWindowSize(startWidth_, startHeight_);
        }

        sizedWindow_ = sized;
    }

    if (!applied) {
        Log::Error(LogSkyCarrierGraphics,
                   "The window could not change to {Mode} at {Width}x{Height}: {Error}",
                   mode == platform::WindowMode::Fullscreen           ? "full screen"
                   : mode == platform::WindowMode::WindowedFullscreen ? "borderless"
                                                                      : "a window",
                   width, height, ErrorCodeName(applied.Error()));
    }
}

void SkyCarrierGraphics::ApplyMonitor() noexcept {
    StringView value;
    const uint32 monitor = FindValue(chosen_, MonitorName, value) ? CountOf(value) : startMonitor_;
    // 옛 모니터의 해상도는 새 모니터에 없을 수 있다. 덮기만 한 채 옮기고 해상도는 그 뒤에 정한다.
    Result<void> moved = Result<void>::Success();
    if (window_.GetWindowMode() == platform::WindowMode::Fullscreen) {
        moved = window_.SetWindowMode(platform::WindowMode::WindowedFullscreen);
    }

    if (moved) {
        moved = window_.MoveToMonitor(monitor);
    }

    if (!moved) {
        Log::Error(LogSkyCarrierGraphics, "The window could not move to monitor {Monitor}: {Error}",
                   monitor + 1, ErrorCodeName(moved.Error()));
    }
}

Result<void> SkyCarrierGraphics::SetWindowSize(uint32 width, uint32 height) noexcept {
    if (window_.IsMaximized()) {
        window_.ToggleMaximize();
    }

    return window_.SetClientPixels(IntVec2(static_cast<int32>(width), static_cast<int32>(height)));
}

bool SkyCarrierGraphics::RestoreWindow() noexcept {
    // 적용했던 창의 값 가운데 초안이 정하지 않는 것은 시작할 때의 값으로 돌린다.
    StringView value;
    const auto dropped = [this, &value](StringView name) noexcept {
        return FindValue(chosen_, name, value) && !FindValue(draft_, name, value);
    };
    if (dropped("window.vsync")) {
        screen_.SetVerticalSync(true);
    }

    if (dropped(TripleBufferName)) {
        screen_.SetTripleBuffer(true);
    }

    if (dropped(FramesInFlightName)) {
        screen_.SetFramesInFlight(render::DefaultFrameSlots);
    }

    if (dropped("window.frame_limit")) {
        frameLimit_ = StartFrameLimit;
    }

    for (usize item = 0; item < SkyCarrierOsd::ItemCount; ++item) {
        if (dropped(OsdNames[item])) {
            osd_.values[item] = SkyCarrierOsd().values[item];
        }
    }

    for (usize item = 0; item < SkyCarrierDebug::ItemCount; ++item) {
        if (dropped(DebugNames[item])) {
            debug_.values[item] = startDebug_.values[item];
            ApplyDebug();
        }
    }

    if (dropped(UpscalingName)) {
        upscaling_ = startUpscaling_;
    }

    movesMonitor_ = dropped(MonitorName);
    return movesMonitor_ || dropped(WindowModeName) || dropped(WindowSizeName);
}

bool SkyCarrierGraphics::FindValue(const int32 (&chosen)[SkyCarrierGraphicsOptionCount],
                                   StringView name, StringView& value) noexcept {
    const auto options = SkyCarrierGraphicsOptions();
    bool found = false;
    for (usize option = 0; option < options.Size(); ++option) {
        if (chosen[option] == Custom) {
            continue;
        }

        StringView rest(options[option].choices[static_cast<usize>(chosen[option])].assignments);
        StringView other;
        StringView assigned;
        while (NextSkyCarrierAssignment(rest, other, assigned)) {
            if (Same(other, name)) {
                value = assigned;
                found = true;
            }
        }
    }

    return found;
}

bool SkyCarrierGraphics::IsPending(StringView name) const noexcept {
    StringView before;
    StringView after;
    const bool applied = FindValue(chosen_, name, before);
    if (!FindValue(draft_, name, after)) {
        return applied;
    }

    // 모니터가 허락하지 않은 창 크기처럼 적용해도 그대로인 값은 다시 기다리지 않는다.
    return applied ? !SameValue(before, after) : !Holds(name, after);
}

bool SkyCarrierGraphics::IsPending(usize option) const noexcept {
    bool pending = false;
    const auto choices = SkyCarrierGraphicsOptions()[option].choices;
    for (const SkyCarrierGraphicsChoice& choice : choices) {
        StringView rest(choice.assignments);
        StringView name;
        StringView value;
        while (NextSkyCarrierAssignment(rest, name, value)) {
            // 반사는 간접광을 따른다(Matches).
            pending |= IsPending(name) || (Same(name, ReflectionsName) && IsPending(GiName));
        }
    }

    // 다른 줄과 함께 쓰는 설정이 바뀌어도(내장 업스케일러의 렌더 배율) 이 줄의 값은 그대로일 수
    // 있다.
    const int32 selected = pending ? Selected(option) : Custom;
    return pending && (selected == Custom || !WillMatch(choices[static_cast<usize>(selected)]));
}

bool SkyCarrierGraphics::HasPending() const noexcept {
    for (usize option = 0; option < SkyCarrierGraphicsOptionCount; ++option) {
        if (IsPending(option)) {
            return true;
        }
    }

    return false;
}

bool SkyCarrierGraphics::IsAssigned(usize option) const noexcept {
    for (const SkyCarrierGraphicsChoice& choice : SkyCarrierGraphicsOptions()[option].choices) {
        StringView rest(choice.assignments);
        StringView name;
        StringView value;
        StringView assigned;
        while (NextSkyCarrierAssignment(rest, name, value)) {
            if (FindValue(draft_, name, assigned)) {
                return true;
            }
        }
    }

    return false;
}

int32 SkyCarrierGraphics::Shown(usize option) const noexcept {
    if (!IsPending(option)) {
        return Selected(option);
    }

    const auto choices = SkyCarrierGraphicsOptions()[option].choices;
    for (usize index = 0; index < choices.Size(); ++index) {
        if (WillMatch(choices[index])) {
            return static_cast<int32>(index);
        }
    }

    return Custom;
}

bool SkyCarrierGraphics::WillMatch(const SkyCarrierGraphicsChoice& choice) const noexcept {
    StringView rest(choice.assignments);
    StringView name;
    StringView value;
    while (NextSkyCarrierAssignment(rest, name, value)) {
        if (!WillMatch(name, value)) {
            return false;
        }
    }

    return true;
}

bool SkyCarrierGraphics::WillMatch(StringView name, StringView value) const noexcept {
    const bool screen =
        Same(name, ReflectionsName) && WillHold(name, RadiaValue) && !WillHold(GiName, RadiaValue);
    return screen ? Same(value, ScreenReflectionValue) : WillHold(name, value);
}

bool SkyCarrierGraphics::WillHold(StringView name, StringView value) const noexcept {
    StringView known;
    if (FindValue(draft_, name, known)) {
        return SameValue(known, value);
    }

    // 화면 공간 반사의 품질은 반사 묶음의 단계도 정한다(고를 수 있는 2–4단계는 같은 수를 넣는다).
    if (Same(name, ScreenReflectionQualityName)) {
        if (FindValue(draft_, ReflectionQualityName, known)) {
            return SameValue(known, value);
        }

        if (FindValue(chosen_, name, known) || FindValue(chosen_, ReflectionQualityName, known)) {
            return SameValue(startScreenReflections_, value);
        }
    }

    // 초안이 지운 값은 시작할 때의 값으로 돌아간다.
    return FindValue(chosen_, name, known)
               ? FindValue(start_, name, known) && SameValue(known, value)
               : Holds(name, value);
}

bool SkyCarrierGraphics::IsShown(usize option) const noexcept {
    return MeetsAll(StringView(SkyCarrierGraphicsOptions()[option].shownWhen));
}

bool SkyCarrierGraphics::MeetsAll(StringView conditions) const noexcept {
    StringView rest = conditions;
    StringView name;
    StringView value;
    while (NextSkyCarrierAssignment(rest, name, value)) {
        // `이름!=값`은 이름 끝에 느낌표가 남는다.
        const bool other = name.EndsWith("!", StringComparison::CaseSensitive);
        const StringView setting = other ? name.SliceBytes(0, name.ByteCount() - 1) : name;
        if (WillMatch(setting, value) == other) {
            return false;
        }
    }

    return true;
}

int32 SkyCarrierGraphics::Selected(usize option) const noexcept {
    const auto choices = SkyCarrierGraphicsOptions()[option].choices;
    for (usize index = 0; index < choices.Size(); ++index) {
        if (Matches(choices[index])) {
            return static_cast<int32>(index);
        }
    }

    return Custom;
}

bool SkyCarrierGraphics::Matches(const SkyCarrierGraphicsChoice& choice) const noexcept {
    StringView rest(choice.assignments);
    StringView name;
    StringView value;
    while (NextSkyCarrierAssignment(rest, name, value)) {
        if (!Matches(name, value)) {
            return false;
        }
    }

    return true;
}

// Radia 반사는 간접광이 Radia일 때만 돌고, 아니면 렌더러가 화면 공간 반사를 그린다. 고른 값은
// 그대로 두고 그리는 것으로 비교한다: 간접광을 Radia로 되돌리면 반사도 Radia로 돌아온다.
bool SkyCarrierGraphics::Matches(StringView name, StringView value) const noexcept {
    const bool screen =
        Same(name, ReflectionsName) && Holds(name, RadiaValue) && !Holds(GiName, RadiaValue);
    return screen ? Same(value, ScreenReflectionValue) : Holds(name, value);
}

bool SkyCarrierGraphics::Holds(StringView name, StringView value) const noexcept {
    if (IsEngineSetting(name)) {
        const config::ConfigContext* const settings = engine_.Settings();
        if (settings == nullptr) {
            return false;
        }

        const auto id = settings->FindConsoleSetting(name);
        if (!id) {
            return false;
        }

        const auto info = settings->DescribeConsoleSetting(id.Value());
        return info && math::Abs(NumberOf(info.Value().value) - NumberOf(value)) <= ValueTolerance;
    }

    if (name.StartsWith(PostPrefix, StringComparison::CaseSensitive)) {
        for (usize index = 0; index < PostValueCount; ++index) {
            if (Same(name, PostNames[index])) {
                return math::Abs(static_cast<double>(post_[index]) - NumberOf(value)) <=
                       ValueTolerance;
            }
        }

        return false;
    }

    if (Same(name, WindowModeName)) {
        return window_.GetWindowMode() == ModeOf(value);
    }

    if (Same(name, WindowSizeName)) {
        uint32 width = 0;
        uint32 height = 0;
        SizeOf(value, width, height);
        return window_.Width() == width && window_.Height() == height;
    }

    if (Same(name, "window.vsync")) {
        return screen_.VerticalSync() == (CountOf(value) != 0);
    }

    if (Same(name, TripleBufferName)) {
        return screen_.TripleBuffer() == (CountOf(value) != 0);
    }

    if (Same(name, FramesInFlightName)) {
        return screen_.FramesInFlight() == CountOf(value);
    }

    if (Same(name, "window.frame_limit")) {
        return frameLimit_ == CountOf(value);
    }

    if (Same(name, UpscalingName)) {
        return upscaling_ == (CountOf(value) != 0);
    }

    if (Same(name, MonitorName)) {
        return window_.MonitorIndex() == CountOf(value);
    }

    if (Same(name, MonitorCountName)) {
        return window_.MonitorCount() == CountOf(value);
    }

    for (usize item = 0; item < SkyCarrierOsd::ItemCount; ++item) {
        if (Same(name, OsdNames[item])) {
            return osd_.values[item] == CountOf(value);
        }
    }

    for (usize item = 0; item < SkyCarrierDebug::ItemCount; ++item) {
        if (Same(name, DebugNames[item])) {
            return debug_.values[item] == CountOf(value);
        }
    }

    return false;
}

bool SkyCarrierGraphics::IsOffered(usize option, usize choice) const noexcept {
    return IsConnected(option, choice) &&
           MeetsAll(StringView(SkyCarrierGraphicsOptions()[option].choices[choice].offeredWhen));
}

bool SkyCarrierGraphics::IsConnected(usize option, usize choice) const noexcept {
    StringView monitor;
    return !FindAssignment(SkyCarrierGraphicsOptions()[option].choices[choice], MonitorName,
                           monitor) ||
           CountOf(monitor) < window_.MonitorCount();
}

void SkyCarrierGraphics::StageNeeds(usize option, usize choice) noexcept {
    StringView rest(SkyCarrierGraphicsOptions()[option].choices[choice].offeredWhen);
    StringView name;
    StringView value;
    while (NextSkyCarrierAssignment(rest, name, value)) {
        DraftSingle(name, value);
    }
}

void SkyCarrierGraphics::WriteLabel(usize option, usize choice,
                                    FixedStringBuilder& text) const noexcept {
    const SkyCarrierGraphicsChoice& picked = SkyCarrierGraphicsOptions()[option].choices[choice];
    // DLSS의 100 % 모드는 이름이 DLAA다. FSR과 XeSS는 표의 이름(Native AA)을 쓴다.
    StringView value;
    StringView upscaler;
    const bool named = FindAssignment(picked, UpscalerName, upscaler);
    if (!named && FindAssignment(picked, UpscalerQualityName, value) &&
        CountOf(value) == static_cast<uint32>(render::UpscalerQualityMode::NativeAA) &&
        WillHold(UpscalerName, DlssValue)) {
        (void)text.TryAppend("DLAA");
        return;
    }

    (void)text.TryAppend(StringView(picked.label));
    const render::UpscalerVersion version =
        named ? screen_.Renderer().UpscalerVersionOf(CountOf(upscaler)) : render::UpscalerVersion{};
    if (version.IsKnown()) {
        (void)text.TryAppendFormat(" {}.{}.{}", version.major, version.minor, version.patch);
    }
}

const char* SkyCarrierGraphics::Blocked(usize option, usize choice) const noexcept {
    const SkyCarrierGraphicsChoice& picked = SkyCarrierGraphicsOptions()[option].choices[choice];
    StringView value;
    if (FindAssignment(picked, WindowSizeName, value) &&
        DraftMode() != platform::WindowMode::Windowed) {
        uint32 width = 0;
        uint32 height = 0;
        SizeOf(value, width, height);
        // 모니터도 함께 바꾸려는 중이면 새 모니터의 해상도다.
        StringView monitor;
        const uint32 target = FindValue(draft_, MonitorName, monitor)
                                  ? CountOf(monitor)
                                  : platform::Window::CurrentMonitor;
        if (!window_.SupportsFullscreenSize(
                IntVec2(static_cast<int32>(width), static_cast<int32>(height)), target)) {
            return "Not a resolution of this monitor.";
        }
    }

    const screen::ScreenRenderer& renderer = screen_.Renderer();
    const char* const Unsupported = "Not supported on this graphics card.";
    uint32 upscaler = FindAssignment(picked, UpscalerName, value) ? CountOf(value) : 0;
    if (upscaler == 0 && FindAssignment(picked, AntiAliasingName, value) &&
        CountOf(value) ==
            static_cast<uint32>(render::AntiAliasingMethod::TemporalSuperResolution)) {
        upscaler = static_cast<uint32>(render::TemporalUpscalerMethod::SuperResolution);
    }

    if (upscaler != 0) {
        switch (renderer.UpscalerSupport(upscaler)) {
        case screen::ScreenUpscalerSupport::Missing:
            return "Not included in this build.";
        case screen::ScreenUpscalerSupport::Unsupported:
            return Unsupported;
        case screen::ScreenUpscalerSupport::Supported:
            break;
        }
    }

    if (FindAssignment(picked, FrameGenerationName, value) && CountOf(value) != 0 &&
        !renderer.Supports(screen::ScreenFeature::FrameGeneration)) {
        return Unsupported;
    }

    const uint32 debug =
        FindAssignment(picked, DebugNames[SkyCarrierDebug::View], value) ? CountOf(value) : 0;
    const bool radia = debug == ViewRadia || ((FindAssignment(picked, GiName, value) ||
                                               FindAssignment(picked, ReflectionsName, value)) &&
                                              Same(value, RadiaValue));
    if (radia && !renderer.Supports(screen::ScreenFeature::Radia)) {
        return Unsupported;
    }

    if ((radia || debug == ViewDistanceField) &&
        !renderer.Supports(screen::ScreenFeature::MeshDistanceFields)) {
        return "The content was cooked without mesh distance fields.";
    }

    const bool pathTraced =
        FindAssignment(picked, DebugNames[SkyCarrierDebug::PathTracing], value) &&
        CountOf(value) != 0;
    const bool rayTraced = pathTraced || ((FindAssignment(picked, GiName, value) ||
                                           FindAssignment(picked, ReflectionsName, value)) &&
                                          Same(value, RayTracedValue));
    // 맞은 자리의 머티리얼 없이도 쏘는 광선이다.
    const bool rays = ((FindAssignment(picked, RayShadowsName, value) ||
                        FindAssignment(picked, RadiaRaysName, value)) &&
                       CountOf(value) != 0);
    const bool hits = FindAssignment(picked, RadiaHitLightingName, value) && CountOf(value) != 0;
    if ((rayTraced || rays || hits) && !renderer.Supports(screen::ScreenFeature::RayTracing)) {
        return Unsupported;
    }

    if ((rayTraced || hits) && !renderer.Supports(screen::ScreenFeature::RayHitMaterials)) {
        return "The content was cooked without ray tracing materials.";
    }

    if (pathTraced && !renderer.Supports(screen::ScreenFeature::PathTracing)) {
        return "The content was cooked without the path tracer.";
    }

    const bool polyte =
        debug == ViewPolyte || (FindAssignment(picked, PolyteName, value) && CountOf(value) != 0);
    return polyte && !renderer.Supports(screen::ScreenFeature::Polyte) ? Unsupported : nullptr;
}

void SkyCarrierGraphics::Load() noexcept {
    String path(allocator_);
    Array<uint8> bytes(allocator_);
    bool existed = false;
    auto read = SaveDirectory(path);
    if (read) {
        read = path.TryAppend("/");
    }

    if (read) {
        read = path.TryAppend(StringView(saveFile_));
    }

    if (read) {
        read = ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxSaveBytes, bytes,
                             existed);
    }

    if (!read) {
        Log::Warning(LogSkyCarrierGraphics, "The saved graphics options could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        return;
    }

    if (!existed) {
        return;
    }

    JsonDocument document(allocator_);
    const JsonError parsed =
        document.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    if (!parsed.Succeeded() || !document.Root().IsObject()) {
        Log::Warning(LogSkyCarrierGraphics,
                     "The saved graphics options {Path} are not valid and are ignored: {Error}",
                     path.View(), JsonErrorMessage(parsed.code));
        return;
    }

    const auto options = SkyCarrierGraphicsOptions();
    const SkyCarrierGraphicsChoice* renamed = nullptr;
    for (usize option = 0; option < options.Size(); ++option) {
        const JsonValue saved = document.Root().Find(options[option].label);
        if (!saved.IsValid() || !saved.IsString()) {
            continue;
        }

        const auto choices = options[option].choices;
        for (usize index = 0; index < choices.Size(); ++index) {
            // 뽑은 모니터는 고르지 않은 것으로 본다.
            const bool former = choices[index].formerLabel[0] != '\0' &&
                                saved.GetString() == StringView(choices[index].formerLabel);
            const bool named = former || saved.GetString() == StringView(choices[index].label);
            if (named && IsConnected(option, index)) {
                draft_[option] = static_cast<int32>(index);
                renamed = former && options[option].tab == SkyCarrierGraphicsTab::Lighting
                              ? &choices[index]
                              : renamed;
            }
        }
    }

    // 전의 Ray Traced는 Radia의 줄들과 상관이 없었다. 함께 저장된 Radia Hit Lighting이 지금의 Ray
    // Traced를 Radia로 되돌리지 않게 맞춘다.
    if (renamed != nullptr) {
        StringView rest(renamed->companions);
        StringView name;
        StringView value;
        while (NextSkyCarrierAssignment(rest, name, value)) {
            DraftSingle(name, value);
        }
    }

    // Borderless와 함께 저장된 해상도는 쓸 데가 없다.
    if (DraftMode() == platform::WindowMode::WindowedFullscreen) {
        DropSize();
    }

    LinkScaling();
    Commit();
    uint32 count = 0;
    for (const int32 choice : chosen_) {
        count += choice != Custom ? 1 : 0;
    }

    Log::Info(LogSkyCarrierGraphics, "{Count} saved graphics options were applied from {Path}",
              count, path.View());
}

void SkyCarrierGraphics::Save() const noexcept {
    StringBuilder<> text(allocator_);
    JsonWriter writer(text);
    auto written = writer.BeginObject();
    const auto options = SkyCarrierGraphicsOptions();
    for (usize option = 0; written && option < options.Size(); ++option) {
        if (chosen_[option] == Custom || options[option].tab == SkyCarrierGraphicsTab::Debug) {
            continue;
        }

        // 경로 추적은 검증용 그림이라 다음 실행에 되살리지 않는다.
        StringView value;
        if (FindAssignment(options[option].choices[static_cast<usize>(chosen_[option])],
                           DebugNames[SkyCarrierDebug::PathTracing], value)) {
            continue;
        }

        written = writer.Key(options[option].label);
        if (written) {
            written =
                writer.String(options[option].choices[static_cast<usize>(chosen_[option])].label);
        }
    }

    if (written) {
        written = writer.EndObject();
    }

    if (written) {
        written = writer.Finish();
    }

    String folder(allocator_);
    if (written) {
        written = SaveDirectory(folder);
    }

    if (written) {
        const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.View().Data()),
                                      text.View().ByteCount());
        const auto saved = WriteFileAtomically(platform::PhysicalFileSystem(), allocator_,
                                               folder.View(), StringView(saveFile_), bytes);
        written = saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
    }

    if (!written) {
        Log::Warning(LogSkyCarrierGraphics, "The graphics options could not be saved: {Error}",
                     ErrorCodeName(written.Error()));
    }
}

} // namespace sandbox
