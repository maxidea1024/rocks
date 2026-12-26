#include "ShellTags.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <SparksDictionaryExport/SparksConfigSources.h>
#include <Tags/NativeTag.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

// 원천 오류 보고 글자의 처음 크기다(오류 한 줄씩 — 넘으면 늘어난다).
constexpr usize ShellTagReportBytes = 1024;
// 사전 실패 알림 글이다(40.12절 SN1b — 셸은 사전 없이 계속한다).
constexpr TextLiteral ShellTagsFailedText =
    Loc("Shell.Tags.BuildFailed",
        "The tag dictionary could not be built. Levels open without gameplay tags.");
// 사전 실패 알림이 남는 시간(초)이다(에셋 원천 시작 실패 알림과 같다).
constexpr float ShellTagsFailedExpire = 6.0f;

} // namespace

ShellTags::ShellTags(Allocator& allocator) noexcept : allocator_(allocator) {
}

ShellTags::~ShellTags() noexcept {
    // 결합을 풀고 버린다(모든 편집 World·Tryout Engine이 먼저 끝났다 — 수명 계약).
    if (dictionary_) {
        tags::UnbindNativeTags(*dictionary_);
        dictionary_.Reset();
    }
}

Result<void> ShellTags::Start(const ProjectLayout& layout,
                              const ProjectPluginSet& plugins) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    started_ = true;
    bool causeLogged = false;
    auto built = Build(layout, plugins, causeLogged);
    if (!built) {
        failure_ = built.Error();
        // 원천 오류·결합 실패는 Build가 원인을 남겼다. 그 밖의 실패(경로·할당)는 여기서 남긴다.
        if (!causeLogged) {
            Log::Error(LogEditorFramework,
                       "The shell tag dictionary could not be built ({Error}); levels open "
                       "without gameplay tags",
                       ErrorCodeName(built.Error()));
        }
    }

    return built;
}

Result<void> ShellTags::Build(const ProjectLayout& layout, const ProjectPluginSet& plugins,
                              bool& causeLogged) noexcept {
    Array<String> configs(allocator_);
    if (auto collected = CollectSparksConfigDirectories(allocator_, layout.EngineDirectory(),
                                                        layout.ConfigDirectory(), plugins, configs);
        !collected) {
        return collected;
    }

    auto dictionary = UniquePtr<tags::TagDictionary>::TryMake(allocator_, allocator_);
    if (!dictionary) {
        return Result<void>::Failure(dictionary.Error());
    }

    StringBuilder<ShellTagReportBytes> report(allocator_);
    if (auto built =
            BuildSparksTagDictionary(allocator_, configs.View(), *dictionary.Value(), report);
        !built) {
        if (built.Error() == ErrorCode::InvalidArgument) {
            Log::Error(LogEditorFramework,
                       "The shell tag dictionary sources have errors; levels open without "
                       "gameplay tags:\n{Report}",
                       report.View());
            causeLogged = true;
        }

        return built;
    }

    // 다른 사전과 C++ 태그 번호가 다르거나 결합 목록이 차면 실패다(태그마다 원인은 Tags가
    // 남겼다 — 번호가 빈 사전을 World에 주면 태그 비교가 틀린다).
    if (!tags::BindNativeTags(*dictionary.Value()).bound) {
        Log::Error(LogEditorFramework, "The shell tag dictionary could not be bound to the C++ "
                                       "tags; levels open without gameplay tags");
        causeLogged = true;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    dictionary_ = Move(dictionary.Value());
    Log::Info(LogEditorFramework, "Shell tag dictionary: {Tags} tags", dictionary_->Count());
    return Result<void>::Success();
}

void ShellTags::NotifyIfFailed(EditorNotifications& notifications) noexcept {
    if (failure_ == ErrorCode::None) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(ShellTagsFailedText);
    info.subText = Text::FromValue(ErrorCodeName(failure_));
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = ShellTagsFailedExpire;
    failure_ = ErrorCode::None;
    (void)notifications.AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    (void)notifications.Add(Move(info));
}

} // namespace rocks::editor
