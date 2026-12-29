#include "LevelViewportPreferences.h"

#include "../LevelEditorLog.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <LevelEditor/LevelViewportUserSettings.generated.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>

// 레벨 viewport 사용자 설정이다(Docs/Design/RocksStrata 37.12절 7).
namespace rocks::editor {

namespace {

// 레벨 viewport 설정의 branch·절·필드 이름이다(LevelViewportUserSettings의 Settings 지정자·도구
// 이름과 같다).
constexpr StringView LevelViewportPreferencesBranch = "Editor";
constexpr StringView LevelViewportPreferencesSection = "LevelViewport";
constexpr StringView LevelViewportViewportsField = "viewports";
constexpr StringView LevelViewportRealtimeField = "realtime";
constexpr StringView LevelViewportFixedExposureField = "fixedExposure";
constexpr StringView LevelViewportFixedEv100Field = "fixedEv100";
constexpr StringView LevelViewportVolumeLightmapSamplesField = "volumeLightmapSamples";
constexpr StringView LevelViewportVirtualTexturePrimitivesField = "virtualTexturePrimitives";
// 사용자 층 입력의 출처 이름이다(진단·출처 스택에 보인다).
constexpr StringView LevelViewportPreferencesSourceName = "<LevelViewport>";
// 입력 글 builder의 처음 칸이다(viewport 넷이면 넘지 않는다 — 넘으면 allocator로 자란다).
constexpr usize LevelViewportLayerTextInlineBytes = 256;

// from 뒤에 쌓인 Error 진단을 남긴다(층 입력 거부 이유).
void ReportLevelViewportDiagnostics(config::ConfigContext& config, usize from) noexcept {
    const config::ConfigDiagnostics& diagnostics = config.Diagnostics();
    for (usize index = from; index < diagnostics.Count(); ++index) {
        const config::ConfigDiagnostic item = diagnostics.Get(index);
        if (item.severity == config::ConfigSeverity::Error) {
            Log::Error(LogLevelEditor, "Level viewport settings: {Path} {Message}", item.path,
                       item.message);
        }
    }
}

Result<void> WriteLevelViewportEntry(JsonWriter& writer, StringView key,
                                     const LevelViewportInstanceSettings& settings) noexcept {
    if (auto named = writer.Key(key); !named) {
        return named;
    }

    if (auto opened = writer.BeginObject(); !opened) {
        return opened;
    }

    if (auto field = writer.Key(LevelViewportRealtimeField); !field) {
        return field;
    }

    if (auto value = writer.Bool(settings.realtime); !value) {
        return value;
    }

    if (auto field = writer.Key(LevelViewportFixedExposureField); !field) {
        return field;
    }

    if (auto value = writer.Bool(settings.fixedExposure); !value) {
        return value;
    }

    if (auto field = writer.Key(LevelViewportFixedEv100Field); !field) {
        return field;
    }

    if (auto value = writer.Float(settings.fixedEv100); !value) {
        return value;
    }

    if (auto field = writer.Key(LevelViewportVolumeLightmapSamplesField); !field) {
        return field;
    }

    if (auto value = writer.Bool(settings.volumeLightmapSamples); !value) {
        return value;
    }

    if (auto field = writer.Key(LevelViewportVirtualTexturePrimitivesField); !field) {
        return field;
    }

    if (auto value = writer.Bool(settings.virtualTexturePrimitives); !value) {
        return value;
    }

    return writer.EndObject();
}

// `{"LevelViewport":{"viewports":{...}}}`을 쓴다 — current의 viewport 전부(key는 settings로
// 바꾸고, 없으면 끝에 더한다).
Result<void> WriteLevelViewportLayerText(StringBuilderBase& out,
                                         const LevelViewportUserSettings& current, StringView key,
                                         const LevelViewportInstanceSettings& settings) noexcept {
    JsonWriter writer(out);
    if (auto opened = writer.BeginObject(); !opened) {
        return opened;
    }

    if (auto section = writer.Key(LevelViewportPreferencesSection); !section) {
        return section;
    }

    if (auto inner = writer.BeginObject(); !inner) {
        return inner;
    }

    if (auto field = writer.Key(LevelViewportViewportsField); !field) {
        return field;
    }

    if (auto map = writer.BeginObject(); !map) {
        return map;
    }

    Result<void> written = Result<void>::Success();
    current.viewports.ForEach(
        [&](const String& name, const LevelViewportInstanceSettings& value) noexcept {
            if (written && name.View() != key) {
                written = WriteLevelViewportEntry(writer, name.View(), value);
            }
        });
    if (!written) {
        return written;
    }

    if (auto entry = WriteLevelViewportEntry(writer, key, settings); !entry) {
        return entry;
    }

    if (auto mapClosed = writer.EndObject(); !mapClosed) {
        return mapClosed;
    }

    if (auto innerClosed = writer.EndObject(); !innerClosed) {
        return innerClosed;
    }

    if (auto outerClosed = writer.EndObject(); !outerClosed) {
        return outerClosed;
    }

    return writer.Finish();
}

// out[key]에 settings를 둔다(있으면 바꾼다).
Result<void> AssignLevelViewport(LevelViewportUserSettings& out, StringView key,
                                 const LevelViewportInstanceSettings& settings) noexcept {
    if (LevelViewportInstanceSettings* found = out.viewports.Find(key)) {
        *found = settings;
        return Result<void>::Success();
    }

    String name(out.viewports.GetAllocator());
    if (auto copied = name.TryAssign(key); !copied) {
        return copied;
    }

    LevelViewportInstanceSettings value = settings;
    auto inserted = out.viewports.Insert(Move(name), Move(value));
    if (!inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    return Result<void>::Success();
}

// from의 viewport 값을 out으로 복사한다(실패하면 out은 비어 있다).
Result<void> CopyLevelViewports(LevelViewportUserSettings& out,
                                const LevelViewportUserSettings& from) noexcept {
    out.viewports.Clear();
    Result<void> copied = Result<void>::Success();
    from.viewports.ForEach(
        [&](const String& name, const LevelViewportInstanceSettings& value) noexcept {
            if (copied) {
                copied = AssignLevelViewport(out, name.View(), value);
            }
        });
    if (!copied) {
        out.viewports.Clear();
    }

    return copied;
}

} // namespace

LevelViewportPreferences::LevelViewportPreferences(Allocator& allocator) noexcept
    : allocator_(allocator), own_(allocator) {
}

LevelViewportPreferences::~LevelViewportPreferences() noexcept {
    if (attachCount_ != 0) {
        platform::Fatal("LevelViewportPreferences destroyed while a settings context is attached");
    }
}

const LevelViewportUserSettings& LevelViewportPreferences::Values() const noexcept {
    return attached_ != nullptr ? *attached_ : own_;
}

Optional<LevelViewportInstanceSettings>
LevelViewportPreferences::Viewport(StringView key) const noexcept {
    const LevelViewportInstanceSettings* found = Values().viewports.Find(key);
    if (found == nullptr) {
        return {};
    }

    return *found;
}

Result<void>
LevelViewportPreferences::SetViewport(StringView key,
                                      const LevelViewportInstanceSettings& value) noexcept {
    if (key.IsEmpty()) {
        Log::Error(LogLevelEditor, "A level viewport setting needs a viewport key");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (config_ == nullptr) {
        if (auto kept = AssignLevelViewport(own_, key, value); !kept) {
            Log::Error(LogLevelEditor, "The level viewport setting could not be kept ({Error})",
                       ErrorCodeName(kept.Error()));
            return kept;
        }

        return Result<void>::Success();
    }

    StringBuilder<LevelViewportLayerTextInlineBytes> text(allocator_);
    if (auto written = WriteLevelViewportLayerText(text, *attached_, key, value); !written) {
        Log::Error(LogLevelEditor, "The level viewport setting text could not be written ({Error})",
                   ErrorCodeName(written.Error()));
        return written;
    }

    const usize from = config_->Diagnostics().Count();
    // 전용 태그로 앞 입력을 바꾼다(토글마다 입력이 쌓이지 않게 — 저장은 태그와 무관하다).
    if (auto added = config_->ReplaceLayerText(
            config::ConfigLayer::User, LevelViewportPreferencesTag, LevelViewportPreferencesBranch,
            LevelViewportPreferencesSourceName, text.View());
        !added) {
        ReportLevelViewportDiagnostics(*config_, from);
        Log::Error(LogLevelEditor, "The level viewport setting could not be written ({Error})",
                   ErrorCodeName(added.Error()));
        return added;
    }

    if (auto synced = config_->Sync(); !synced) {
        ReportLevelViewportDiagnostics(*config_, from);
        Log::Error(LogLevelEditor, "The level viewport setting could not be applied ({Error})",
                   ErrorCodeName(synced.Error()));
        return synced;
    }

    if (auto saved = config::SaveUserConfig(*config_, *files_); !saved) {
        // 사용자 층 폴더가 없는 실행(봉인·프로젝트 없음)은 저장할 곳이 없다 — 메모리 값만 두고 한
        // 번 알린다.
        if (saved.Error() == ErrorCode::Unsupported) {
            if (!unsavedNoted_) {
                Log::Info(LogLevelEditor, "There is no user settings folder; the level viewport "
                                          "settings are kept until Rocks Strata exits");
                unsavedNoted_ = true;
            }

            return Result<void>::Success();
        }

        Log::Error(LogLevelEditor, "The level viewport setting could not be saved ({Error})",
                   ErrorCodeName(saved.Error()));
        return Result<void>::Failure(saved.Error());
    }

    return Result<void>::Success();
}

Result<void> LevelViewportPreferences::Attach(config::ConfigContext& config,
                                              platform::FileSystem& files) noexcept {
    if (config_ != nullptr) {
        if (config_ != &config || files_ != &files) {
            Log::Error(LogLevelEditor, "The level viewport settings are already attached to "
                                       "another settings context");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        ++attachCount_;
        return Result<void>::Success();
    }

    const void* value = config.FindSettings(GeneratedType<LevelViewportUserSettings>::Id());
    if (value == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The level viewport settings are not registered in the settings context; "
                     "viewport values are kept in memory only");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    config_ = &config;
    files_ = &files;
    attached_ = static_cast<const LevelViewportUserSettings*>(value);
    attachCount_ = 1;
    return Result<void>::Success();
}

void LevelViewportPreferences::Release() noexcept {
    if (attachCount_ == 0) {
        platform::Fatal("LevelViewportPreferences::Release called without a matching Attach");
    }

    if (--attachCount_ != 0) {
        return;
    }

    // config의 마지막 값을 자기 값으로 옮긴다(옮기지 못하면 자기 값은 비고 Warning이다).
    if (auto kept = CopyLevelViewports(own_, *attached_); !kept) {
        Log::Warning(LogLevelEditor,
                     "The level viewport settings could not be kept after the settings context "
                     "was released; viewports start from their defaults ({Error})",
                     ErrorCodeName(kept.Error()));
    }

    config_ = nullptr;
    files_ = nullptr;
    attached_ = nullptr;
}

} // namespace rocks::editor
