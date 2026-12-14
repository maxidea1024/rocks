#include "ShellTranslationNotices.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Platform/Fatal.h>
#include <TextCatalog/TextService.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

// 기억한 이전 내용을 읽었을 때(재게시)와 그 파일 항목 없이 원문이 보일 때(처음 읽기)다.
constexpr TextLiteral TranslationFileKeptText =
    Loc("Shell.Notification.TranslationFileKept",
        "A translation file could not be read; its previous content is used");
constexpr TextLiteral TranslationFileSkippedText =
    Loc("Shell.Notification.TranslationFileSkipped",
        "A translation file could not be read; the source text is shown");

} // namespace

ShellTranslationNotices::ShellTranslationNotices(Allocator& allocator,
                                                 EditorNotifications& notifications) noexcept
    : allocator_(allocator), notifications_(notifications) {
}

ShellTranslationNotices::~ShellTranslationNotices() noexcept {
    // Remove가 실패하면 구독이 이미 없다는 뜻이라 불변식 위반이다.
    if (service_ != nullptr && !service_->OnFileRejected().Remove(handle_)) {
        platform::Fatal("The translation file notices could not stop listening");
    }
}

Result<void> ShellTranslationNotices::Attach(TextService& service) noexcept {
    if (service_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    ShellTranslationNotices* self = this;
    auto added = service.OnFileRejected().TryAddLambda(
        [self](const TextCatalogDiagnostic& diagnostic) noexcept { self->Notify(diagnostic); });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    service_ = &service;
    handle_ = added.Value();
    // 구독 전에 난 거부(처음 언어 고르기)를 알린다. 시작 때 Error 로그는 이미 남았다.
    for (const TextCatalogDiagnostic& diagnostic : service.FileRejections()) {
        Notify(diagnostic);
    }

    return Result<void>::Success();
}

Result<ui::NotificationInfo>
ShellTranslationNotices::MakeInfo(Allocator& allocator,
                                  const TextCatalogDiagnostic& diagnostic) noexcept {
    StringBuilder<> where(allocator);
    Result<void> built = (diagnostic.line == 0 && diagnostic.column == 0)
                             ? where.TryAppend(diagnostic.file.View())
                             : where.TryAppendFormat("{}:{}:{}", diagnostic.file.View(),
                                                     diagnostic.line, diagnostic.column);
    if (!built) {
        return Result<ui::NotificationInfo>::Failure(built.Error());
    }

    ui::NotificationInfo info(allocator);
    info.text =
        Text(diagnostic.usedPreviousContent ? TranslationFileKeptText : TranslationFileSkippedText);
    info.subText = Text::FromValue(where.View());
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = TranslationNoticeExpire;
    return Result<ui::NotificationInfo>::Success(Move(info));
}

void ShellTranslationNotices::Notify(const TextCatalogDiagnostic& diagnostic) noexcept {
    auto info = MakeInfo(allocator_, diagnostic);
    if (!info) {
        Log::Warning(LogEditorFramework,
                     "A translation file notice could not be built for {Path} ({Error})",
                     diagnostic.file.View(), ErrorCodeName(info.Error()));
        return;
    }

    (void)notifications_.AddShowLogLink(info.Value());
    // 띄우지 못하면 Add가 원인 Warning을 남긴다. 거부 원인 Error는 TextService가 이미 남겼다.
    (void)notifications_.Add(Move(info.Value()));
}

} // namespace rocks::editor
