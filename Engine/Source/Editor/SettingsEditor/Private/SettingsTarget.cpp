#include "SettingsTarget.h"

#include "SettingsEditorLog.h"

#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileRead.h>
#include <Core/Text/Json5Edit.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

// 설정 화면이 넣는 사용자 층 입력의 출처 표시다(진단·출처 스택).
constexpr StringView SettingsEditorSourceName = "<Settings Editor>";

// 설정 파일 키는 ASCII 대소문자를 무시한다(ConfigSystem 3.2절).
constexpr Json5EditOptions SettingsJson5Options{.keys = StringComparison::IgnoreAsciiCase};

// `{"<section>":{"<field>":<value>,...}}` 층 입력 글자를 out에 쓴다. 섹션·필드 이름은 도구
// 이름(ASCII 식별자)이라 이스케이프가 필요 없다.
Result<void> BuildSectionText(StringView section, Span<const SettingsFieldText> fields,
                              StringBuilderBase& out) noexcept {
    static_cast<void>(out.TryAppend("{\""));
    static_cast<void>(out.TryAppend(section));
    static_cast<void>(out.TryAppend("\":{"));
    for (usize index = 0; index < fields.Size(); ++index) {
        if (index != 0) {
            static_cast<void>(out.TryAppend(","));
        }

        static_cast<void>(out.TryAppend("\""));
        static_cast<void>(out.TryAppend(fields[index].field));
        static_cast<void>(out.TryAppend("\":"));
        static_cast<void>(out.TryAppend(fields[index].value));
    }

    static_cast<void>(out.TryAppend("}}"));
    return out.Status();
}

// 층 입력 거부를 첫 Error 진단과 함께 기록한다.
void ReportRejectedWrite(config::ConfigContext& config, StringView branch, StringView section,
                         usize from, ErrorCode error) noexcept {
    const config::ConfigDiagnostics& diagnostics = config.Diagnostics();
    for (usize index = from; index < diagnostics.Count(); ++index) {
        const config::ConfigDiagnostic item = diagnostics.Get(index);
        if (item.severity == config::ConfigSeverity::Error) {
            Log::Error(LogSettingsEditor,
                       "Settings {Branch}.{Section} could not be written: {Path} {Message}", branch,
                       section, item.path, item.message);
            return;
        }
    }

    Log::Error(LogSettingsEditor, "Settings {Branch}.{Section} could not be written ({Error})",
               branch, section, ErrorCodeName(error));
}

} // namespace

SettingsTarget::SettingsTarget(Allocator& allocator, config::ConfigContext& config,
                               platform::FileSystem& files) noexcept
    : allocator_(allocator), config_(config), files_(files), projectConfig_(allocator) {
}

Result<void> SettingsTarget::Prepare() noexcept {
    String directory(allocator_);
    auto user = config::UserConfigDirectory(config_, directory);
    if (!user && user.Error() != ErrorCode::Unsupported) {
        Log::Error(LogSettingsEditor, "The user settings folder could not be found ({Error})",
                   ErrorCodeName(user.Error()));
        return user;
    }

    userLayer_ = user.IsOk();
    projectConfig_.Clear();
    const StringView project = config_.ProjectDirectory();
    if (project.IsEmpty()) {
        return Result<void>::Success();
    }

    StringBuilder<256> path(allocator_);
    static_cast<void>(path.TryAppend(project));
    static_cast<void>(path.TryAppend("/Config"));
    if (auto status = path.Status(); !status) {
        return status;
    }

    return projectConfig_.TryAssign(path.View());
}

bool SettingsTarget::CanWrite(SettingsContainer container) const noexcept {
    return container == SettingsContainer::EditorPreferences ? userLayer_
                                                             : !projectConfig_.IsEmpty();
}

Result<void> SettingsTarget::FilePath(SettingsContainer container, StringView branch,
                                      String& out) const noexcept {
    if (!CanWrite(container)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    StringBuilder<256> path(allocator_);
    if (container == SettingsContainer::EditorPreferences) {
        String directory(allocator_);
        if (auto found = config::UserConfigDirectory(config_, directory); !found) {
            return found;
        }

        static_cast<void>(path.TryAppend(directory.View()));
    } else {
        static_cast<void>(path.TryAppend(projectConfig_.View()));
    }

    static_cast<void>(path.TryAppend("/"));
    static_cast<void>(path.TryAppend(branch));
    static_cast<void>(path.TryAppend(container == SettingsContainer::EditorPreferences
                                         ? config::UserConfigFileExtension
                                         : config::ConfigFileExtension));
    if (auto status = path.Status(); !status) {
        return status;
    }

    return out.TryAssign(path.View());
}

Result<SettingsWriteResult> SettingsTarget::Write(SettingsContainer container, StringView branch,
                                                  StringView section,
                                                  Span<const SettingsFieldText> fields) noexcept {
    if (!CanWrite(container)) {
        return Result<SettingsWriteResult>::Failure(ErrorCode::PermissionDenied);
    }

    if (fields.IsEmpty()) {
        return Result<SettingsWriteResult>::Success({});
    }

    return container == SettingsContainer::EditorPreferences
               ? WriteUser(branch, section, fields)
               : WriteProject(branch, section, fields, {});
}

Result<void> SettingsTarget::Clear(SettingsContainer container, StringView branch,
                                   StringView section, Span<const StringView> fields) noexcept {
    if (!CanWrite(container)) {
        return Result<void>::Failure(ErrorCode::PermissionDenied);
    }

    if (fields.IsEmpty()) {
        return Result<void>::Success();
    }

    if (container == SettingsContainer::ProjectSettings) {
        auto cleared = WriteProject(branch, section, {}, fields);
        return cleared ? Result<void>::Success() : Result<void>::Failure(cleared.Error());
    }

    const usize from = config_.Diagnostics().Count();
    for (const StringView field : fields) {
        StringBuilder<256> target(allocator_);
        static_cast<void>(target.TryAppendFormat("{}.{}.{}", branch, section, field));
        if (auto status = target.Status(); !status) {
            return status;
        }

        if (auto cleared = config_.ClearPath(config::ConfigLayer::User, target.View()); !cleared) {
            ReportRejectedWrite(config_, branch, section, from, cleared.Error());
            return cleared;
        }
    }

    if (auto synced = SyncAndCountShadowed(from); !synced) {
        return Result<void>::Failure(synced.Error());
    }

    return SaveUser();
}

Result<SettingsWriteResult>
SettingsTarget::WriteUser(StringView branch, StringView section,
                          Span<const SettingsFieldText> fields) noexcept {
    StringBuilder<512> text(allocator_);
    if (auto built = BuildSectionText(section, fields, text); !built) {
        return Result<SettingsWriteResult>::Failure(built.Error());
    }

    const usize from = config_.Diagnostics().Count();
    if (auto added = config_.AddLayerText(config::ConfigLayer::User, config::UserChangeTag, branch,
                                          SettingsEditorSourceName, text.View());
        !added) {
        ReportRejectedWrite(config_, branch, section, from, added.Error());
        return Result<SettingsWriteResult>::Failure(added.Error());
    }

    auto shadowed = SyncAndCountShadowed(from);
    if (!shadowed) {
        return Result<SettingsWriteResult>::Failure(shadowed.Error());
    }

    SettingsWriteResult result{.shadowed = shadowed.Value()};
    // 저장 실패는 Sync한 메모리 값을 둔다(다음 저장이 다시 쓴다 — 31.4 세부 10).
    if (auto saved = SaveUser(); !saved) {
        result.saveError = saved.Error();
    }

    return Result<SettingsWriteResult>::Success(result);
}

Result<SettingsWriteResult> SettingsTarget::WriteProject(StringView branch, StringView section,
                                                         Span<const SettingsFieldText> fields,
                                                         Span<const StringView> removed) noexcept {
    String path(allocator_);
    if (auto found = FilePath(SettingsContainer::ProjectSettings, branch, path); !found) {
        return Result<SettingsWriteResult>::Failure(found.Error());
    }

    Array<uint8> bytes(allocator_);
    bool existed = false;
    if (auto read = ReadWholeFile(files_, path.View(), MaxProjectFileBytes, bytes, existed);
        !read) {
        Log::Error(LogSettingsEditor, "The settings file {Path} could not be read ({Error})",
                   path.View(), ErrorCodeName(read.Error()));
        return Result<SettingsWriteResult>::Failure(read.Error());
    }

    const StringView original(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    String edited(allocator_);
    if (auto copied = edited.TryAssign(original); !copied) {
        return Result<SettingsWriteResult>::Failure(copied.Error());
    }

    // 멤버마다 글자만 고친다(주석·공백·순서는 그대로 — STD133).
    String next(allocator_);
    for (const SettingsFieldText& field : fields) {
        const StringView memberPath[] = {section, field.field};
        auto set =
            Json5SetMember(edited.View(), memberPath, field.value, next, SettingsJson5Options);
        if (!set) {
            Log::Error(
                LogSettingsEditor,
                "The settings file {Path} could not be edited at {Section}.{Field} ({Error})",
                path.View(), section, field.field, ErrorCodeName(set.Error()));
            return Result<SettingsWriteResult>::Failure(set.Error());
        }

        edited.Swap(next);
    }

    for (const StringView field : removed) {
        const StringView memberPath[] = {section, field};
        auto cut = Json5RemoveMember(edited.View(), memberPath, next, SettingsJson5Options);
        if (!cut) {
            Log::Error(
                LogSettingsEditor,
                "The settings file {Path} could not be edited at {Section}.{Field} ({Error})",
                path.View(), section, field, ErrorCodeName(cut.Error()));
            return Result<SettingsWriteResult>::Failure(cut.Error());
        }

        edited.Swap(next);
    }

    if (edited.View() == original) {
        return Result<SettingsWriteResult>::Success({});
    }

    // 파일 층 입력 태그는 Config 폴더 기준 파일 이름이다(LoadConfigFiles와 같다).
    StringBuilder<64> tag(allocator_);
    static_cast<void>(tag.TryAppend(branch));
    static_cast<void>(tag.TryAppend(config::ConfigFileExtension));
    if (auto status = tag.Status(); !status) {
        return Result<SettingsWriteResult>::Failure(status.Error());
    }

    const usize from = config_.Diagnostics().Count();
    if (auto replaced = config_.ReplaceLayerText(config::ConfigLayer::Project, tag.View(), branch,
                                                 path.View(), edited.View());
        !replaced) {
        ReportRejectedWrite(config_, branch, section, from, replaced.Error());
        return Result<SettingsWriteResult>::Failure(replaced.Error());
    }

    // 파일 이름은 층 입력 태그와 같다(`<Branch>.json5`). 없는 Config 폴더는 만든다.
    const Span<const uint8> editedBytes(reinterpret_cast<const uint8*>(edited.View().Data()),
                                        edited.View().ByteCount());
    auto written =
        WriteFileAtomically(files_, allocator_, projectConfig_.View(), tag.View(), editedBytes);
    const auto saved = written ? Result<void>::Success() : Result<void>::Failure(written.Error());
    if (!saved) {
        Log::Error(LogSettingsEditor, "The settings file {Path} could not be saved ({Error})",
                   path.View(), ErrorCodeName(saved.Error()));
        // 큐에 넣은 새 입력을 되돌린다(파일은 그대로다).
        auto reverted = existed ? config_.ReplaceLayerText(config::ConfigLayer::Project, tag.View(),
                                                           branch, path.View(), original)
                                : config_.Unset(config::ConfigLayer::Project, tag.View());
        if (!reverted) {
            Log::Error(LogSettingsEditor,
                       "The pending project settings change of {Path} could not be withdrawn "
                       "({Error})",
                       path.View(), ErrorCodeName(reverted.Error()));
        }

        return Result<SettingsWriteResult>::Failure(saved.Error());
    }

    auto shadowed = SyncAndCountShadowed(from);
    if (!shadowed) {
        return Result<SettingsWriteResult>::Failure(shadowed.Error());
    }

    return Result<SettingsWriteResult>::Success({.shadowed = shadowed.Value()});
}

Result<uint32> SettingsTarget::SyncAndCountShadowed(usize from) noexcept {
    if (auto synced = config_.Sync(); !synced) {
        Log::Error(LogSettingsEditor, "The settings could not be applied ({Error})",
                   ErrorCodeName(synced.Error()));
        return Result<uint32>::Failure(synced.Error());
    }

    uint32 shadowed = 0;
    const config::ConfigDiagnostics& diagnostics = config_.Diagnostics();
    for (usize index = from; index < diagnostics.Count(); ++index) {
        const config::ConfigDiagnostic item = diagnostics.Get(index);
        if (item.code == config::ConfigDiagnosticCode::WeakWrite) {
            Log::Warning(LogSettingsEditor,
                         "{Path} is overridden by a stronger settings layer ({Message})", item.path,
                         item.message);
            ++shadowed;
        }
    }

    return Result<uint32>::Success(shadowed);
}

Result<void> SettingsTarget::SaveUser() noexcept {
    auto saved = config::SaveUserConfig(config_, files_);
    if (!saved) {
        Log::Error(LogSettingsEditor, "The user settings could not be saved ({Error})",
                   ErrorCodeName(saved.Error()));
        return Result<void>::Failure(saved.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
