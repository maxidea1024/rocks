#include <EditorBackend/ProjectBuild/SparksDiagnosticList.h>

#include <Core/Move.h>

namespace rocks::editor {

SparksDiagnosticList::SparksDiagnosticList(Allocator& allocator) noexcept
    : allocator_(allocator), shown_(allocator), pending_(allocator) {
}

void SparksDiagnosticList::BeginCompile() noexcept {
    pending_.Clear();
    pendingIncomplete_ = false;
    if (!compiling_) {
        compiling_ = true;
        ++version_;
    }
}

Result<void> SparksDiagnosticList::Add(const SparksCompileDiagnosticView& diagnostic) noexcept {
    if (!compiling_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SparksDiagnostic copy(allocator_);
    copy.span = diagnostic.span;
    const bool copied =
        copy.code.TryAssign(diagnostic.code) && copy.name.TryAssign(diagnostic.name) &&
        copy.path.TryAssign(diagnostic.path) && copy.message.TryAssign(diagnostic.message) &&
        copy.explanation.TryAssign(diagnostic.explanation) && copy.fix.TryAssign(diagnostic.fix) &&
        copy.retireEntry.TryAssign(diagnostic.retireEntry) && pending_.TryPushBack(Move(copy));
    if (!copied) {
        pendingIncomplete_ = true;
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

void SparksDiagnosticList::MarkIncomplete() noexcept {
    if (compiling_) {
        pendingIncomplete_ = true;
    }
}

void SparksDiagnosticList::Commit() noexcept {
    if (!compiling_) {
        return;
    }

    shown_ = Move(pending_);
    pending_.Clear();
    shownIncomplete_ = pendingIncomplete_;
    pendingIncomplete_ = false;
    compiling_ = false;
    ++version_;
}

void SparksDiagnosticList::Abandon() noexcept {
    if (!compiling_) {
        return;
    }

    pending_.Clear();
    pendingIncomplete_ = false;
    compiling_ = false;
    ++version_;
}

} // namespace rocks::editor
