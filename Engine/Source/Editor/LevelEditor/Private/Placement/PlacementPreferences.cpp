#include "PlacementPreferences.h"

#include "../LevelEditorLog.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <LevelEditor/PlacementUserSettings.generated.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>

// 배치 사용자 설정이다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절 15).
namespace rocks::editor {

namespace {

// 배치 설정의 branch·절·필드 이름이다(PlacementUserSettings의 Settings 지정자·도구 이름과 같다).
constexpr StringView PlacementPreferencesBranch = "Editor";
constexpr StringView PlacementPreferencesSection = "Placement";
constexpr StringView PlacementRecentField = "recentlyPlaced";
// 사용자 층 입력의 출처 이름이다(진단·출처 스택에 보인다).
constexpr StringView PlacementPreferencesSourceName = "<Placement>";
// 입력 글 builder의 처음 칸이다(이름 20개면 대개 넘는다 — 넘으면 allocator로 자란다).
constexpr usize PlacementLayerTextInlineBytes = 512;

// from 뒤에 쌓인 Error 진단을 남긴다(층 입력 거부 이유).
void ReportPlacementDiagnostics(config::ConfigContext& config, usize from) noexcept {
    const config::ConfigDiagnostics& diagnostics = config.Diagnostics();
    for (usize index = from; index < diagnostics.Count(); ++index) {
        const config::ConfigDiagnostic item = diagnostics.Get(index);
        if (item.severity == config::ConfigSeverity::Error) {
            Log::Error(LogLevelEditor, "Placement settings: {Path} {Message}", item.path,
                       item.message);
        }
    }
}

// `{"Placement":{"recentlyPlaced":[...]}}`을 쓴다.
Result<void> WritePlacementLayerText(StringBuilderBase& out,
                                     Span<const StringView> names) noexcept {
    JsonWriter writer(out);
    if (auto opened = writer.BeginObject(); !opened) {
        return opened;
    }

    if (auto section = writer.Key(PlacementPreferencesSection); !section) {
        return section;
    }

    if (auto inner = writer.BeginObject(); !inner) {
        return inner;
    }

    if (auto field = writer.Key(PlacementRecentField); !field) {
        return field;
    }

    if (auto array = writer.BeginArray(); !array) {
        return array;
    }

    for (const StringView name : names) {
        if (auto value = writer.String(name); !value) {
            return value;
        }
    }

    if (auto closed = writer.EndArray(); !closed) {
        return closed;
    }

    if (auto innerClosed = writer.EndObject(); !innerClosed) {
        return innerClosed;
    }

    if (auto outerClosed = writer.EndObject(); !outerClosed) {
        return outerClosed;
    }

    return writer.Finish();
}

// names를 out 목록으로 복사한다(실패하면 out은 비어 있다).
Result<void> CopyPlacementNames(Array<String>& out, Span<const StringView> names) noexcept {
    out.Clear();
    for (const StringView name : names) {
        String copy(out.GetAllocator());
        if (auto copied = copy.TryAssign(name); !copied) {
            out.Clear();
            return copied;
        }

        if (auto pushed = out.TryPushBack(Move(copy)); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

// from 목록을 out으로 복사한다(실패하면 out은 비어 있다).
Result<void> CopyPlacementStrings(Array<String>& out, const Array<String>& from) noexcept {
    out.Clear();
    for (const String& name : from) {
        String copy(out.GetAllocator());
        if (auto copied = copy.TryAssign(name.View()); !copied) {
            out.Clear();
            return copied;
        }

        if (auto pushed = out.TryPushBack(Move(copy)); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

PlacementPreferences::PlacementPreferences(Allocator& allocator) noexcept
    : allocator_(allocator), own_(allocator) {
}

PlacementPreferences::~PlacementPreferences() noexcept {
    if (attachCount_ != 0) {
        platform::Fatal("PlacementPreferences destroyed while a settings context is attached");
    }
}

const PlacementUserSettings& PlacementPreferences::Values() const noexcept {
    return attached_ != nullptr ? *attached_ : own_;
}

Result<void> PlacementPreferences::SetRecent(Span<const StringView> names) noexcept {
    if (config_ == nullptr) {
        if (auto copied = CopyPlacementNames(own_.recentlyPlaced, names); !copied) {
            Log::Error(LogLevelEditor, "The recently placed list could not be kept ({Error})",
                       ErrorCodeName(copied.Error()));
            return copied;
        }

        return Result<void>::Success();
    }

    StringBuilder<PlacementLayerTextInlineBytes> text(allocator_);
    if (auto written = WritePlacementLayerText(text, names); !written) {
        Log::Error(LogLevelEditor, "The placement setting text could not be written ({Error})",
                   ErrorCodeName(written.Error()));
        return written;
    }

    const usize from = config_->Diagnostics().Count();
    // 전용 태그로 앞 입력을 바꾼다(배치마다 입력이 쌓이지 않게 — 저장은 태그와 무관하다).
    if (auto added = config_->ReplaceLayerText(config::ConfigLayer::User, PlacementPreferencesTag,
                                               PlacementPreferencesBranch,
                                               PlacementPreferencesSourceName, text.View());
        !added) {
        ReportPlacementDiagnostics(*config_, from);
        Log::Error(LogLevelEditor, "The placement setting could not be written ({Error})",
                   ErrorCodeName(added.Error()));
        return added;
    }

    if (auto synced = config_->Sync(); !synced) {
        ReportPlacementDiagnostics(*config_, from);
        Log::Error(LogLevelEditor, "The placement setting could not be applied ({Error})",
                   ErrorCodeName(synced.Error()));
        return synced;
    }

    if (auto saved = config::SaveUserConfig(*config_, *files_); !saved) {
        // 사용자 층 폴더가 없는 실행(봉인·프로젝트 없음)은 저장할 곳이 없다 — 메모리 값만 두고 한
        // 번 알린다.
        if (saved.Error() == ErrorCode::Unsupported) {
            if (!unsavedNoted_) {
                Log::Info(LogLevelEditor, "There is no user settings folder; the recently placed "
                                          "list is kept until Rocks Strata exits");
                unsavedNoted_ = true;
            }

            return Result<void>::Success();
        }

        Log::Error(LogLevelEditor, "The placement setting could not be saved ({Error})",
                   ErrorCodeName(saved.Error()));
        return Result<void>::Failure(saved.Error());
    }

    return Result<void>::Success();
}

Result<void> PlacementPreferences::Attach(config::ConfigContext& config,
                                          platform::FileSystem& files) noexcept {
    if (config_ != nullptr) {
        if (config_ != &config || files_ != &files) {
            Log::Error(LogLevelEditor,
                       "The placement settings are already attached to another settings context");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        ++attachCount_;
        return Result<void>::Success();
    }

    const void* value = config.FindSettings(GeneratedType<PlacementUserSettings>::Id());
    if (value == nullptr) {
        Log::Warning(LogLevelEditor, "The placement settings are not registered in the settings "
                                     "context; the recently placed list is kept in memory only");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    config_ = &config;
    files_ = &files;
    attached_ = static_cast<const PlacementUserSettings*>(value);
    attachCount_ = 1;
    return Result<void>::Success();
}

void PlacementPreferences::Release() noexcept {
    if (attachCount_ == 0) {
        platform::Fatal("PlacementPreferences::Release called without a matching Attach");
    }

    if (--attachCount_ != 0) {
        return;
    }

    // config의 마지막 값을 자기 값으로 옮긴다(옮기지 못하면 자기 값은 비고 Warning이다).
    if (auto kept = CopyPlacementStrings(own_.recentlyPlaced, attached_->recentlyPlaced); !kept) {
        Log::Warning(LogLevelEditor,
                     "The recently placed list could not be kept after the settings context was "
                     "released; it is empty until the next placement ({Error})",
                     ErrorCodeName(kept.Error()));
    }

    config_ = nullptr;
    files_ = nullptr;
    attached_ = nullptr;
}

} // namespace rocks::editor
