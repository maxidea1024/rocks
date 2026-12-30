#include "ShellStartupLevel.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditorStartupSettings.generated.h>
#include <EditorBackend/Documents/LoadingSavingSettings.generated.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/MapsSettings.generated.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// 시작 레벨과 마지막 레벨 기록이다(Docs/Design/RocksStrata/38-StartupLevel.ko.md 세부 1·2).
namespace rocks::editor {

namespace {

// lastLevel 사용자 층 입력의 태그·branch·절·필드·출처 이름이다(EditorStartupSettings 지정자와
// 같다).
constexpr StringView StartupLevelTag = "startup";
constexpr StringView StartupLevelBranch = "Editor";
constexpr StringView StartupLevelSection = "EditorStartup";
constexpr StringView StartupLevelField = "lastLevel";
constexpr StringView StartupLevelSourceLabel = "<EditorStartup>";
// 입력 글 builder의 처음 칸이다(논리 경로 상한 근처까지 할당 없이).
constexpr usize StartupLevelTextInlineBytes = 384;
// 실패 알림이 떠 있는 초다(프로젝트 전환 실패 알림과 같다).
constexpr float StartupLevelFailureExpire = 6.0f;

constexpr TextLiteral StartupLevelFailedText =
    Loc("Levels.Startup.Failed", "The startup level ''{Path}'' could not be opened.");

// config의 T 값이다(등록되지 않았거나 문맥이 없으면 null).
template <typename T>
const T* FindStartupSettings(config::ConfigContext* settings) noexcept {
    if (settings == nullptr) {
        return nullptr;
    }

    return static_cast<const T*>(settings->FindSettings(GeneratedType<T>::Id()));
}

// `{"EditorStartup":{"lastLevel":"<path>"}}`을 쓴다.
Result<void> WriteStartupLevelText(StringBuilderBase& out, StringView path) noexcept {
    JsonWriter writer(out);
    if (auto opened = writer.BeginObject(); !opened) {
        return opened;
    }

    if (auto section = writer.Key(StartupLevelSection); !section) {
        return section;
    }

    if (auto inner = writer.BeginObject(); !inner) {
        return inner;
    }

    if (auto field = writer.Key(StartupLevelField); !field) {
        return field;
    }

    if (auto value = writer.String(path); !value) {
        return value;
    }

    if (auto innerClosed = writer.EndObject(); !innerClosed) {
        return innerClosed;
    }

    if (auto outerClosed = writer.EndObject(); !outerClosed) {
        return outerClosed;
    }

    return writer.Finish();
}

// from 뒤에 쌓인 Error 진단을 Warning으로 남긴다(층 입력 거부 이유).
void ReportStartupLevelDiagnostics(config::ConfigContext& config, usize from) noexcept {
    const config::ConfigDiagnostics& diagnostics = config.Diagnostics();
    for (usize index = from; index < diagnostics.Count(); ++index) {
        const config::ConfigDiagnostic item = diagnostics.Get(index);
        if (item.severity == config::ConfigSeverity::Error) {
            Log::Warning(LogEditorFramework, "Editor startup settings: {Path} {Message}", item.path,
                         item.message);
        }
    }
}

} // namespace

StringView StartupLevelSourceName(StartupLevelSource source) noexcept {
    switch (source) {
    case StartupLevelSource::CommandLine:
        return "command line";
    case StartupLevelSource::LastOpened:
        return "last opened level";
    case StartupLevelSource::ProjectDefault:
        return "project default";
    case StartupLevelSource::None:
        break;
    }

    return "none";
}

ShellStartupLevel::ShellStartupLevel(Allocator& allocator, const EditorLevelSession& session,
                                     OpenFunction&& open, EditorAssetSession& assets,
                                     EditorNotifications& notifications,
                                     config::ConfigContext* settings,
                                     platform::FileSystem* files) noexcept
    : allocator_(allocator), session_(session), open_(Move(open)), assets_(assets),
      notifications_(notifications), settings_(settings), files_(files), commandLine_(allocator),
      remembered_(allocator) {
}

void ShellStartupLevel::Begin(StringView commandLine, bool waitForRestore) noexcept {
    if (begun_) {
        Log::Warning(LogEditorFramework, "The startup level was already requested; ignored");
        return;
    }

    begun_ = true;
    if (auto copied = commandLine_.TryAssign(commandLine); !copied) {
        // 명령줄 레벨을 잃으면 다음 단계로 간다(원인을 남긴다).
        Log::Warning(LogEditorFramework,
                     "The startup level option could not be kept ({Error}); it is ignored",
                     ErrorCodeName(copied.Error()));
        commandLine_.Clear();
    }

    if (waitForRestore) {
        waiting_ = true;
        Log::Info(LogEditorFramework,
                  "The startup level waits until the autosave restore window is closed");
        return;
    }

    OpenFirst();
}

void ShellStartupLevel::Resume() noexcept {
    if (!waiting_) {
        return;
    }

    waiting_ = false;
    if (session_.IsOpen()) {
        Log::Info(LogEditorFramework,
                  "The autosave restore opened a level; the startup level is skipped");
        return;
    }

    OpenFirst();
}

void ShellStartupLevel::OpenFirst() noexcept {
    // 명령줄은 Load Level at Startup과 상관없다(UE 맵 토큰과 같다).
    if (!commandLine_.IsEmpty() && TryOpen(commandLine_.View(), StartupLevelSource::CommandLine)) {
        return;
    }

    const auto* loading = FindStartupSettings<LoadingSavingSettings>(settings_);
    const LevelLoadAtStartup mode =
        loading != nullptr ? loading->loadLevelAtStartup : LevelLoadAtStartup::ProjectDefault;
    if (settings_ != nullptr && loading == nullptr) {
        Log::Warning(LogEditorFramework, "The Loading & Saving settings are not registered; the "
                                         "startup level uses the project default");
    }

    if (mode == LevelLoadAtStartup::None) {
        Log::Info(LogEditorFramework, "Load Level at Startup is None; no level is opened");
        return;
    }

    if (mode == LevelLoadAtStartup::LastOpened) {
        const auto* startup = FindStartupSettings<EditorStartupSettings>(settings_);
        if (settings_ != nullptr && startup == nullptr) {
            Log::Warning(LogEditorFramework, "The editor startup settings are not registered; the "
                                             "last opened level is skipped");
        }

        if (startup != nullptr && !startup->lastLevel.IsEmpty()) {
            // 값은 TryOpen이 lastLevel을 지우면 바뀐다 — 복사해 둔다.
            String last(allocator_);
            if (auto copied = last.TryAssign(startup->lastLevel.View()); !copied) {
                Log::Warning(LogEditorFramework,
                             "The last opened level could not be read ({Error}); it is skipped",
                             ErrorCodeName(copied.Error()));
            } else if (TryOpen(last.View(), StartupLevelSource::LastOpened)) {
                return;
            } else {
                // 지운 레벨을 기억한 채면 매번 Warning이다 — 지운다(38.6절 2).
                WriteLastLevel({});
            }
        }
    }

    const auto* maps = FindStartupSettings<MapsSettings>(settings_);
    if (settings_ != nullptr && maps == nullptr) {
        Log::Warning(LogEditorFramework,
                     "The Maps & Modes settings are not registered; no project default level");
    }

    if (maps != nullptr && !maps->editorStartupLevel.IsEmpty()) {
        String path(allocator_);
        if (auto copied = path.TryAssign(maps->editorStartupLevel.View()); !copied) {
            Log::Warning(LogEditorFramework,
                         "The editor startup map could not be read ({Error}); it is skipped",
                         ErrorCodeName(copied.Error()));
        } else if (TryOpen(path.View(), StartupLevelSource::ProjectDefault)) {
            return;
        }
    }

    Log::Info(LogEditorFramework, "No startup level was opened");
}

bool ShellStartupLevel::TryOpen(StringView path, StartupLevelSource source) noexcept {
    auto id = FindLevel(path, source);
    if (!id) {
        if (source != StartupLevelSource::LastOpened) {
            NotifyFailure(path);
        }

        return false;
    }

    AssetDiagnostic failure;
    auto opened = open_.IsBound() ? open_.Execute(id.Value(), &failure)
                                  : Result<void>::Failure(ErrorCode::NotReady);
    if (!opened) {
        Log::Warning(LogEditorFramework,
                     "The startup level {Path} ({Source}) could not be opened ({Error}, "
                     "{Diagnostic})",
                     path, StartupLevelSourceName(source), ErrorCodeName(opened.Error()),
                     AssetDiagnosticName(failure.code));
        if (source != StartupLevelSource::LastOpened) {
            NotifyFailure(path);
        }

        return false;
    }

    openedFrom_ = source;
    Log::Info(LogEditorFramework, "Opened the startup level {Path} ({Source})", path,
              StartupLevelSourceName(source));
    return true;
}

Result<AssetId> ShellStartupLevel::FindLevel(StringView path, StartupLevelSource source) noexcept {
    const ProjectLayout& layout = assets_.Layout();
    auto parsed = layout.ParsePath(path);
    if (!parsed) {
        Log::Warning(LogEditorFramework,
                     "The startup level path {Path} ({Source}) is invalid ({Error})", path,
                     StartupLevelSourceName(source), ErrorCodeName(parsed.Error()));
        return Result<AssetId>::Failure(parsed.Error());
    }

    AssetService& service = assets_.Service();
    const AssetIndexEntry* entry = nullptr;
    auto found = service.Index().FindByPath(parsed.Value());
    if (found) {
        entry = found.Value();
    } else if (found.Error() == ErrorCode::NotFound) {
        // 옮기거나 이름을 바꾼 레벨은 별칭으로 찾는다(UE 리다이렉터와 같은 자리).
        auto aliases = service.Aliases(layout.MountOf(parsed.Value()));
        const usize at = aliases ? aliases.Value()->Find(parsed.Value().Key()) : AssetAliasNone;
        if (at != AssetAliasNone) {
            const AssetId target = aliases.Value()->At(at).asset;
            if (auto byId = service.Index().FindById(target); byId) {
                entry = byId.Value();
                Log::Info(LogEditorFramework, "The startup level {Path} moved to {Target}", path,
                          entry->path.View());
            } else {
                Log::Warning(LogEditorFramework,
                             "The alias of {Path} points to an asset that is not indexed ({Error})",
                             path, ErrorCodeName(byId.Error()));
            }
        } else if (!aliases) {
            Log::Warning(LogEditorFramework,
                         "The alias table could not be read for {Path} ({Error})", path,
                         ErrorCodeName(aliases.Error()));
        }
    }

    if (entry == nullptr) {
        const ErrorCode error = found ? ErrorCode::NotFound : found.Error();
        Log::Warning(LogEditorFramework,
                     "The startup level {Path} ({Source}) was not found ({Error})", path,
                     StartupLevelSourceName(source), ErrorCodeName(error));
        return Result<AssetId>::Failure(error);
    }

    if (entry->type != GeneratedType<LevelAsset>::Id()) {
        Log::Warning(LogEditorFramework, "The startup level {Path} ({Source}) is not a level", path,
                     StartupLevelSourceName(source));
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<AssetId>::Success(entry->id);
}

void ShellStartupLevel::NotifyFailure(StringView path) noexcept {
    ui::NotificationInfo info(allocator_);
    info.text = Text::Format(StartupLevelFailedText, {{"Path", Text::FromValue(path)}});
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = StartupLevelFailureExpire;
    (void)notifications_.AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인 Warning을 남긴다(STD93).
    (void)notifications_.Add(Move(info));
}

void ShellStartupLevel::Tick() noexcept {
    if (files_ == nullptr || settings_ == nullptr || waiting_) {
        return;
    }

    const EditorLevelSession& session = session_;
    if (!session.IsOpen()) {
        return;
    }

    const uint64 generation = session.Generation();
    const uint64 revision = assets_.Revision();
    if (seen_ && generation == seenGeneration_ && revision == seenRevision_) {
        return;
    }

    seen_ = true;
    seenGeneration_ = generation;
    seenRevision_ = revision;
    String path(allocator_);
    if (!session.LevelPath(path)) {
        return;
    }

    // 비교 기준은 config의 지금 값이다(시작 레벨이 lastLevel이면 다시 쓰지 않고, 사용자 파일
    // hot reload도 따른다).
    const auto* startup = FindStartupSettings<EditorStartupSettings>(settings_);
    if (startup != nullptr && startup->lastLevel.View() == path.View()) {
        if (auto kept = remembered_.TryAssign(path.View()); !kept) {
            remembered_.Clear();
        }

        return;
    }

    WriteLastLevel(path.View());
}

void ShellStartupLevel::WriteLastLevel(StringView path) noexcept {
    if (files_ == nullptr || settings_ == nullptr) {
        return;
    }

    StringBuilder<StartupLevelTextInlineBytes> text(allocator_);
    if (auto written = WriteStartupLevelText(text, path); !written) {
        Log::Warning(LogEditorFramework,
                     "The last level setting text could not be written ({Error})",
                     ErrorCodeName(written.Error()));
        return;
    }

    const usize from = settings_->Diagnostics().Count();
    // 전용 태그로 앞 입력을 바꾼다(레벨을 열 때마다 입력이 쌓이지 않게).
    if (auto added =
            settings_->ReplaceLayerText(config::ConfigLayer::User, StartupLevelTag,
                                        StartupLevelBranch, StartupLevelSourceLabel, text.View());
        !added) {
        ReportStartupLevelDiagnostics(*settings_, from);
        Log::Warning(LogEditorFramework, "The last level could not be recorded ({Error})",
                     ErrorCodeName(added.Error()));
        return;
    }

    if (auto synced = settings_->Sync(); !synced) {
        ReportStartupLevelDiagnostics(*settings_, from);
        Log::Warning(LogEditorFramework, "The last level could not be applied ({Error})",
                     ErrorCodeName(synced.Error()));
        return;
    }

    // 시험이 보는 값이다(비교는 config 값으로 한다 — 실패해도 동작은 같다).
    if (auto kept = remembered_.TryAssign(path); !kept) {
        remembered_.Clear();
    }

    if (auto saved = config::SaveUserConfig(*settings_, *files_); !saved) {
        if (saved.Error() == ErrorCode::Unsupported) {
            if (!unsavedNoted_) {
                Log::Info(LogEditorFramework, "There is no user settings folder; the last opened "
                                              "level is kept until Rocks Strata exits");
                unsavedNoted_ = true;
            }

            return;
        }

        Log::Warning(LogEditorFramework, "The last level could not be saved ({Error})",
                     ErrorCodeName(saved.Error()));
    }
}

} // namespace rocks::editor
