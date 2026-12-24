#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <DesktopDialogs/OpenFileDialog.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <UiCore/SystemModalService.h>

// 파일 열기 대화상자 시험의 대역이다(ImportFileDialogTests.cpp·ShellAssetReimportTests.cpp): 맡긴
// 시스템 모달 task를 시험이 청할 때 돌리는 서비스와, OS 대화상자 대신 정해 둔 답을 주는 함수.
namespace rocks::import_dialog_test {

// 맡긴 task를 쌓아 두었다가 RunAll이 창 호스트처럼 차례로 돌린다(task → 이어짐).
class QueuedSystemModal final : public ui::SystemModalService {
public:
    explicit QueuedSystemModal(Allocator& allocator) noexcept : entries_(allocator) {
    }

    using SystemModalService::Post;
    Result<void> Post(ui::SystemModalTask&& task, ui::SystemModalDone&& then) noexcept override {
        if (fail != ErrorCode::None) {
            return Result<void>::Failure(fail);
        }

        return entries_.TryPushBack(Entry{Move(task), Move(then)});
    }

    usize Count() const noexcept {
        return entries_.Size();
    }

    void RunAll() noexcept {
        Array<Entry> running = Move(entries_);
        for (Entry& entry : running) {
            (void)entry.task.ExecuteIfBound(ui::SystemModalOwner{});
            (void)entry.then.ExecuteIfBound();
        }
    }

    // None이 아니면 맡기기가 이 오류로 실패한다.
    ErrorCode fail = ErrorCode::None;

private:
    struct Entry {
        ui::SystemModalTask task;
        ui::SystemModalDone then;
    };

    Array<Entry> entries_;
};

// OS 대화상자의 정해 둔 답과 받은 인자다.
struct ScriptedFileDialog {
    explicit ScriptedFileDialog(Allocator& allocator) noexcept
        : pick(allocator), title(allocator), directory(allocator) {
    }

    editor::ImportFileDialog::Presenter Presenter() noexcept {
        ScriptedFileDialog* self = this;
        return editor::ImportFileDialog::Presenter::CreateLambda(
            [self](Allocator& allocator, const desktop_dialogs::OpenFileDialogArgs& args,
                   Array<String>& files) noexcept -> Result<bool> {
                ++self->shown;
                self->filters = args.filters.Size();
                self->multiple = args.multiple;
                if (!self->title.TryAssign(args.title) ||
                    !self->directory.TryAssign(args.initialDirectory)) {
                    return Result<bool>::Failure(ErrorCode::OutOfMemory);
                }

                (void)self->whileOpen.ExecuteIfBound();
                if (self->fail != ErrorCode::None) {
                    return Result<bool>::Failure(self->fail);
                }

                if (self->pick.IsEmpty()) {
                    return Result<bool>::Success(false);
                }

                String file(allocator);
                if (!file.TryAssign(self->pick.View()) || !files.TryPushBack(Move(file))) {
                    return Result<bool>::Failure(ErrorCode::OutOfMemory);
                }

                return Result<bool>::Success(true);
            });
    }

    // 고를 파일이다(비면 취소).
    String pick;
    ErrorCode fail = ErrorCode::None;
    // 대화상자가 떠 있는 동안 부른다.
    Delegate<void()> whileOpen;
    int shown = 0;
    String title;
    String directory;
    usize filters = 0;
    bool multiple = false;
};

} // namespace rocks::import_dialog_test
