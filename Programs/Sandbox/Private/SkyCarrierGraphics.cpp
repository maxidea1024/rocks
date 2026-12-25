#include "SkyCarrierGraphics.h"

#include "ScreenHost.h"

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
constexpr StringView PostPrefix = "post.";
constexpr StringView UpscalerName = "render.temporal_upscaler";
constexpr StringView WindowModeName = "window.mode";
constexpr StringView WindowSizeName = "window.size";
constexpr StringView SaveFolder = "RocksSandbox";
constexpr StringView SaveFile = "SkyCarrierGraphics.json";
constexpr uint64 MaxSaveBytes = 64 * 1024;

// 후처리 값의 이름과 아무것도 고르지 않았을 때의 값이다(PostProcessSettings의 기본값과 데모의
// 후처리 — SkyCarrierShowcase.cpp).
enum PostValue : uint8 {
    PostGi,
    PostAo,
    PostBloom,
    PostGrain,
    PostFringe,
    PostVignette,
    PostCount
};
constexpr StringView PostNames[] = {"post.gi",    "post.ao",     "post.bloom",
                                    "post.grain", "post.fringe", "post.vignette"};
constexpr float PostStart[] = {0.0f, 0.7f, 0.675f, 0.0f, 0.0f, 0.4f};
static_assert(sizeof(PostNames) / sizeof(PostNames[0]) == PostCount &&
              sizeof(PostStart) / sizeof(PostStart[0]) == PostCount);
// 데모와 터널의 후처리(0)보다 위다.
constexpr float PostPriority = 100.0f;

constexpr uint32 StartFrameLimit = 60;
// 창 크기는 화면 배율로 나눴다 곱하므로 한두 픽셀 어긋날 수 있다.
constexpr uint32 SizeTolerance = 2;
constexpr double ValueTolerance = 1.0e-4;

bool Same(StringView left, StringView right) noexcept {
    return left == right;
}

double NumberOf(StringView text) noexcept {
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

bool Near(uint32 left, uint32 right) noexcept {
    return (left > right ? left - right : right - left) <= SizeTolerance;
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
                                       screen::ScreenHost& screen) noexcept
    : allocator_(allocator), engine_(engine), client_(client), window_(window), screen_(screen),
      startMode_(window.GetWindowMode()), startWidth_(window.Width()),
      startHeight_(window.Height()), frameLimit_(StartFrameLimit) {
    static_assert(PostValueCount == PostCount);
    for (usize option = 0; option < SkyCarrierGraphicsOptionCount; ++option) {
        chosen_[option] = Custom;
        draft_[option] = Custom;
    }

    for (usize index = 0; index < PostValueCount; ++index) {
        post_[index] = PostStart[index];
    }
}

void SkyCarrierGraphics::Stage(usize option, usize choice) noexcept {
    const SkyCarrierGraphicsChoice& picked = SkyCarrierGraphicsOptions()[option].choices[choice];
    // 고른 뒤 다른 길로 바뀐 값(끌어서 바꾼 창 크기)은 같은 값을 다시 골라도 적용한다.
    if (chosen_[option] == static_cast<int32>(choice) && !Matches(picked)) {
        chosen_[option] = Custom;
    }

    Choose(option, choice);
    LinkDisplay(option);
    // 함께 고를 값은 그 값 하나만 가진 줄에서 찾는다.
    StringView rest(picked.companions);
    StringView name;
    StringView value;
    while (NextSkyCarrierAssignment(rest, name, value)) {
        for (usize other = 0; other < SkyCarrierGraphicsOptionCount; ++other) {
            const auto choices = SkyCarrierGraphicsOptions()[other].choices;
            for (usize index = 0; index < choices.Size(); ++index) {
                StringView single(choices[index].assignments);
                StringView otherName;
                StringView otherValue;
                if (NextSkyCarrierAssignment(single, otherName, otherValue) && single.IsEmpty() &&
                    Same(otherName, name) && Same(otherValue, value)) {
                    draft_[other] = static_cast<int32>(index);
                }
            }
        }
    }
}

void SkyCarrierGraphics::StageReset() noexcept {
    for (int32& choice : draft_) {
        choice = Custom;
    }
}

void SkyCarrierGraphics::Discard() noexcept {
    for (usize option = 0; option < SkyCarrierGraphicsOptionCount; ++option) {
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
    }

    Apply();
    for (usize option = 0; option < options.Size(); ++option) {
        StringView value;
        const auto choices = options[option].choices;
        StringView rest(choices[0].assignments);
        StringView name;
        while (changed[option] && NextSkyCarrierAssignment(rest, name, value)) {
            display |= Same(name, WindowModeName) || Same(name, WindowSizeName);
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
            } else if (!sized && Same(otherName, WindowSizeName)) {
                draft_[other] = Custom;
            }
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
        post_[index] = PostStart[index];
        postChosen_[index] = false;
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
            if (name.StartsWith(RenderPrefix, StringComparison::CaseSensitive)) {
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

    PostProcessSettings settings;
    settings.overrideDynamicGlobalIlluminationMethod = postChosen_[PostGi];
    settings.dynamicGlobalIlluminationMethod =
        post_[PostGi] > 0.0f ? DynamicGlobalIlluminationMethod::VoxelConeTracing
                             : DynamicGlobalIlluminationMethod::None;
    settings.overrideAmbientOcclusionIntensity = postChosen_[PostAo];
    settings.ambientOcclusionIntensity = post_[PostAo];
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
    } else if (Same(name, "window.frame_limit")) {
        frameLimit_ = CountOf(value);
    } else if (Same(name, "window.show_rate")) {
        showRate_ = CountOf(value) != 0;
    }
}

// 창 모드와 크기는 함께 정해진다. 고르지 않은 것은 시작할 때의 값이다.
void SkyCarrierGraphics::ApplyDisplay() noexcept {
    StringView value;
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

    if (applied && mode == platform::WindowMode::Windowed &&
        (sized || startMode_ == platform::WindowMode::Windowed)) {
        applied = sized ? SetWindowSize(width, height) : SetWindowSize(startWidth_, startHeight_);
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

Result<void> SkyCarrierGraphics::SetWindowSize(uint32 width, uint32 height) noexcept {
    // 창은 화면 배율을 곱하기 전의 크기를 받는다.
    const float scale = math::Max(window_.DpiScale(), 0.01f);
    return window_.SetClientSize(static_cast<uint32>(static_cast<float>(width) / scale + 0.5f),
                                 static_cast<uint32>(static_cast<float>(height) / scale + 0.5f));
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

    if (dropped("window.frame_limit")) {
        frameLimit_ = StartFrameLimit;
    }

    if (dropped("window.show_rate")) {
        showRate_ = false;
    }

    return dropped(WindowModeName) || dropped(WindowSizeName);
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
    return applied ? !SameValue(before, after) : !Matches(name, after);
}

bool SkyCarrierGraphics::IsPending(usize option) const noexcept {
    for (const SkyCarrierGraphicsChoice& choice : SkyCarrierGraphicsOptions()[option].choices) {
        StringView rest(choice.assignments);
        StringView name;
        StringView value;
        while (NextSkyCarrierAssignment(rest, name, value)) {
            if (IsPending(name)) {
                return true;
            }
        }
    }

    return false;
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
        StringView staged;
        StringView applied;
        if (FindValue(draft_, name, staged)) {
            if (!SameValue(staged, value)) {
                return false;
            }
        } else if (FindValue(chosen_, name, applied) || !Matches(name, value)) {
            // 지워질 값이 무엇으로 돌아갈지는 적용해야 안다.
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

bool SkyCarrierGraphics::Matches(StringView name, StringView value) const noexcept {
    if (name.StartsWith(RenderPrefix, StringComparison::CaseSensitive)) {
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
        return Near(window_.Width(), width) && Near(window_.Height(), height);
    }

    if (Same(name, "window.vsync")) {
        return screen_.VerticalSync() == (CountOf(value) != 0);
    }

    if (Same(name, "window.frame_limit")) {
        return frameLimit_ == CountOf(value);
    }

    return Same(name, "window.show_rate") && showRate_ == (CountOf(value) != 0);
}

const char* SkyCarrierGraphics::Blocked(usize option, usize choice) const noexcept {
    StringView rest(SkyCarrierGraphicsOptions()[option].choices[choice].assignments);
    StringView name;
    StringView value;
    while (NextSkyCarrierAssignment(rest, name, value)) {
        if (Same(name, WindowSizeName) && DraftMode() != platform::WindowMode::Windowed) {
            uint32 width = 0;
            uint32 height = 0;
            SizeOf(value, width, height);
            if (!window_.SupportsFullscreenSize(
                    IntVec2(static_cast<int32>(width), static_cast<int32>(height)))) {
                return "Not a resolution of this monitor.";
            }
        }

        const uint32 method = CountOf(value);
        if (!Same(name, UpscalerName) || method == 0) {
            continue;
        }

        switch (screen_.Renderer().UpscalerSupport(method)) {
        case screen::ScreenUpscalerSupport::Missing:
            return "Not included in this build.";
        case screen::ScreenUpscalerSupport::Unsupported:
            return "Not supported on this graphics card.";
        case screen::ScreenUpscalerSupport::Supported:
            break;
        }
    }

    return nullptr;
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
        read = path.TryAppend(SaveFile);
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
    for (usize option = 0; option < options.Size(); ++option) {
        const JsonValue saved = document.Root().Find(options[option].label);
        if (!saved.IsValid() || !saved.IsString()) {
            continue;
        }

        const auto choices = options[option].choices;
        for (usize index = 0; index < choices.Size(); ++index) {
            if (saved.GetString() == StringView(choices[index].label)) {
                draft_[option] = static_cast<int32>(index);
            }
        }
    }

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
        if (chosen_[option] == Custom) {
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
                                               folder.View(), SaveFile, bytes);
        written = saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
    }

    if (!written) {
        Log::Warning(LogSkyCarrierGraphics, "The graphics options could not be saved: {Error}",
                     ErrorCodeName(written.Error()));
    }
}

} // namespace sandbox
