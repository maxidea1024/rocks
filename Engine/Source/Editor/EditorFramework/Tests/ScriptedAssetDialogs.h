#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorFramework/Shell/NewAssetDialogs.h>
#include <EditorFramework/Shell/PathPickerMode.h>

namespace rocks::editor::test {

// 답을 시험이 정하는 경로 대화상자와 오류 창이다. 마지막 질문과 오류의 글자를 남긴다.
//
// 사용 예:
//   auto dialogs = SharedPtr<ScriptedAssetDialogs>::TryMake(allocator, allocator);
//   ... 단추를 누른다 ...
//   CHECK(dialogs.Value()->asked == 1);
//   dialogs.Value()->Confirm("/Game/Rock");
class ScriptedAssetDialogs final : public NewAssetDialogs {
public:
    explicit ScriptedAssetDialogs(Allocator& allocator) noexcept
        : title(allocator), folder(allocator), name(allocator), error(allocator) {
    }

    Result<void> AskPath(const ui::Element& from, const ShellPathDialogArgs& args,
                         PathDialogCallback&& done) noexcept override {
        (void)from;
        ++asked;
        mode = args.mode;
        if (!title.TryAssign(args.title.SourcePattern()) || !folder.TryAssign(args.defaultFolder) ||
            !name.TryAssign(args.defaultName)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (askError != ErrorCode::None) {
            return Result<void>::Failure(askError);
        }

        answer = Move(done);
        return Result<void>::Success();
    }

    Result<void> ShowError(const ui::Element& from, Text&& message) noexcept override {
        (void)from;
        ++errors;
        return error.TryAssign(message.SourcePattern());
    }

    // 사용자가 path로 확인했다. 창처럼 콜백을 놓고 부른다.
    void Confirm(StringView path) noexcept {
        PathDialogCallback done = Move(answer);
        done.ExecuteIfBound(path);
    }

    String title;
    String folder;
    String name;
    String error;
    PathPickerMode mode = PathPickerMode::Folder;
    PathDialogCallback answer;
    ErrorCode askError = ErrorCode::None;
    uint32 asked = 0;
    uint32 errors = 0;
};

} // namespace rocks::editor::test
