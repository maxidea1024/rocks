#include <EngineAudio/ControlMixProfiles.h>

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/ControlMixProfileSettings.generated.h>
#include <EngineAudio/ControlMixProfileSettings.h>
#include <Platform/File.h>

// 컨트롤 믹스 프로필 저장소다(Docs/Design/AudioSystem 3.65.3절).
namespace rocks {

namespace {

inline constexpr LogCategory LogControlMixProfiles{"ControlMixProfiles"};

// ControlMixProfileSettings의 Settings 지정자와 필드의 도구 이름이다.
constexpr StringView ProfileBranch = "Engine";
constexpr StringView ProfileSection = "AudioControlMixProfiles";
constexpr StringView ProfilesField = "profiles";
constexpr StringView MixField = "mix";
constexpr StringView IndexField = "index";
constexpr StringView StagesField = "stages";
constexpr StringView BusField = "bus";
constexpr StringView ValueField = "value";
constexpr StringView AttackField = "attackSeconds";
constexpr StringView ReleaseField = "releaseSeconds";
// 사용자 층 입력의 태그와 출처 이름이다. 저장할 때마다 앞 입력을 바꾼다.
constexpr StringView ProfileLayerTag = "audio.controlmixprofiles";
constexpr StringView ProfileSourceName = "<AudioControlMixProfiles>";
constexpr usize ProfileTextInlineBytes = 1024;

using ProfileText = StringBuilder<ProfileTextInlineBytes>;

// 프로필 목록에서 바꿀 하나다. erase면 빼고, 아니면 stages로 바꾸거나 더한다.
struct ProfileChange {
    AssetId mix{};
    uint32 index = 0;
    Span<const ControlMixProfileStage> stages{};
    bool erase = false;

    bool Matches(const ControlMixProfile& profile) const noexcept {
        return profile.mix == mix && profile.index == index;
    }
};

const ControlMixProfileSettings* ProfilesOf(const config::ConfigContext& context) noexcept {
    return static_cast<const ControlMixProfileSettings*>(
        context.FindSettings(GeneratedType<ControlMixProfileSettings>::Id()));
}

// writer는 실패하면 실패 상태로 남으므로 결과는 마지막 Finish에서 한 번 본다.
void WriteAsset(JsonWriter& writer, StringView key, AssetId asset,
                StringBuilderBase& out) noexcept {
    static_cast<void>(writer.Key(key));
    StringBuilder<AssetId::TextBytes> text(out.GetAllocator());
    static_cast<void>(text.TryAppendFormat("{}", asset));
    static_cast<void>(writer.String(text.View()));
}

void WriteProfile(JsonWriter& writer, AssetId mix, uint32 index,
                  Span<const ControlMixProfileStage> stages, StringBuilderBase& out) noexcept {
    static_cast<void>(writer.BeginObject());
    WriteAsset(writer, MixField, mix, out);
    static_cast<void>(writer.Key(IndexField));
    static_cast<void>(writer.Int64(index));
    static_cast<void>(writer.Key(StagesField));
    static_cast<void>(writer.BeginArray());
    for (const ControlMixProfileStage& stage : stages) {
        static_cast<void>(writer.BeginObject());
        WriteAsset(writer, BusField, stage.bus, out);
        static_cast<void>(writer.Key(ValueField));
        static_cast<void>(writer.Float(stage.value));
        static_cast<void>(writer.Key(AttackField));
        static_cast<void>(writer.Float(stage.attackSeconds));
        static_cast<void>(writer.Key(ReleaseField));
        static_cast<void>(writer.Float(stage.releaseSeconds));
        static_cast<void>(writer.EndObject());
    }

    static_cast<void>(writer.EndArray());
    static_cast<void>(writer.EndObject());
}

// 지금 프로필 전부에 change를 한 branch 글이다. change가 null이면 지금 값 그대로다.
Result<void> WriteProfiles(const ControlMixProfileSettings& settings, const ProfileChange* change,
                           ProfileText& out) noexcept {
    JsonWriter writer(out);
    static_cast<void>(writer.BeginObject());
    static_cast<void>(writer.Key(ProfileSection));
    static_cast<void>(writer.BeginObject());
    static_cast<void>(writer.Key(ProfilesField));
    static_cast<void>(writer.BeginArray());
    for (const ControlMixProfile& profile : settings.profiles) {
        if (change == nullptr || !change->Matches(profile)) {
            WriteProfile(writer, profile.mix, profile.index, profile.stages.View(), out);
        }
    }

    if (change != nullptr && !change->erase) {
        WriteProfile(writer, change->mix, change->index, change->stages, out);
    }

    static_cast<void>(writer.EndArray());
    static_cast<void>(writer.EndObject());
    static_cast<void>(writer.EndObject());
    return writer.Finish();
}

// 사용자 층의 프로필 목록을 text로 바꾼다.
Result<void> ApplyProfiles(config::ConfigContext& context, const ProfileText& text) noexcept {
    const usize from = context.Diagnostics().Count();
    Result<void> applied = context.ReplaceLayerText(config::ConfigLayer::User, ProfileLayerTag,
                                                    ProfileBranch, ProfileSourceName, text.View());
    if (applied) {
        applied = context.Sync();
    }

    if (applied) {
        return applied;
    }

    const config::ConfigDiagnostics& diagnostics = context.Diagnostics();
    for (usize index = from; index < diagnostics.Count(); ++index) {
        const config::ConfigDiagnostic item = diagnostics.Get(index);
        if (item.severity == config::ConfigSeverity::Error) {
            Log::Error(LogControlMixProfiles, "Control mix profiles: {Path} {Message}", item.path,
                       item.message);
        }
    }

    return applied;
}

Result<void> ChangeProfiles(config::ConfigContext& context, platform::FileSystem& files,
                            const ProfileChange& change) noexcept {
    const ControlMixProfileSettings& settings = *ProfilesOf(context);
    ProfileText before(settings.profiles.GetAllocator());
    ProfileText after(settings.profiles.GetAllocator());
    if (auto written = WriteProfiles(settings, nullptr, before); !written) {
        return written;
    }

    if (auto written = WriteProfiles(settings, &change, after); !written) {
        return written;
    }

    if (auto applied = ApplyProfiles(context, after); !applied) {
        // 바꾼 글은 큐에 남아 다음 Sync가 넣는다(Sync 안에서 부르면 Busy). 저장하지 않은 값이
        // 나중에 나타나지 않게 앞의 글로 다시 바꾼다.
        if (auto undone = context.ReplaceLayerText(config::ConfigLayer::User, ProfileLayerTag,
                                                   ProfileBranch, ProfileSourceName, before.View());
            !undone) {
            Log::Error(LogControlMixProfiles,
                       "The control mix profiles could not be restored after a failed change "
                       "({Error})",
                       ErrorCodeName(undone.Error()));
        }

        return applied;
    }

    auto saved = config::SaveUserConfig(context, files);
    if (saved) {
        return Result<void>::Success();
    }

    // 파일에 없는 값을 Load가 돌려주지 않게 메모리도 되돌린다.
    if (auto restored = ApplyProfiles(context, before); !restored) {
        Log::Error(LogControlMixProfiles,
                   "The control mix profiles could not be restored after a failed save ({Error})",
                   ErrorCodeName(restored.Error()));
    }

    return Result<void>::Failure(saved.Error());
}

Result<void> CheckProfileKey(AssetId mix, uint32 index) noexcept {
    return mix.IsNull() || index > MaxControlMixProfileIndex
               ? Result<void>::Failure(ErrorCode::InvalidArgument)
               : Result<void>::Success();
}

} // namespace

Result<void> RegisterControlMixProfileSettings(config::ConfigContext& context) noexcept {
    return ProfilesOf(context) != nullptr ? Result<void>::Success()
                                          : context.RegisterSettings<ControlMixProfileSettings>();
}

Result<void> CheckControlMixProfileStorage(config::ConfigContext& context) noexcept {
    const ControlMixProfileSettings* settings = ProfilesOf(context);
    if (settings == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    String directory(settings->profiles.GetAllocator());
    return config::UserConfigDirectory(context, directory);
}

const ControlMixProfile* FindControlMixProfile(const config::ConfigContext& context, AssetId mix,
                                               uint32 index) noexcept {
    const ControlMixProfileSettings* settings = ProfilesOf(context);
    if (settings == nullptr) {
        return nullptr;
    }

    const ControlMixProfile* found = nullptr;
    const ProfileChange key{.mix = mix, .index = index};
    for (const ControlMixProfile& profile : settings->profiles) {
        if (!key.Matches(profile)) {
            continue;
        }

        if (found != nullptr) {
            Log::Warning(LogControlMixProfiles,
                         "Control mix {Mix} has more than one saved profile {Index}; the first one "
                         "is used",
                         mix, index);
            break;
        }

        found = &profile;
    }

    return found;
}

Result<void> StoreControlMixProfile(config::ConfigContext& context, platform::FileSystem& files,
                                    AssetId mix, uint32 index,
                                    Span<const ControlMixProfileStage> stages) noexcept {
    if (auto valid = CheckProfileKey(mix, index); !valid) {
        return valid;
    }

    if (auto ready = CheckControlMixProfileStorage(context); !ready) {
        return ready;
    }

    const ProfileChange change{.mix = mix, .index = index, .stages = stages};
    usize others = 0;
    for (const ControlMixProfile& profile : ProfilesOf(context)->profiles) {
        others += change.Matches(profile) ? 0 : 1;
    }

    return others < MaxControlMixProfiles ? ChangeProfiles(context, files, change)
                                          : Result<void>::Failure(ErrorCode::CapacityExceeded);
}

Result<void> EraseControlMixProfile(config::ConfigContext& context, platform::FileSystem& files,
                                    AssetId mix, uint32 index) noexcept {
    if (auto valid = CheckProfileKey(mix, index); !valid) {
        return valid;
    }

    if (auto ready = CheckControlMixProfileStorage(context); !ready) {
        return ready;
    }

    if (FindControlMixProfile(context, mix, index) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ChangeProfiles(context, files, {.mix = mix, .index = index, .erase = true});
}

} // namespace rocks
