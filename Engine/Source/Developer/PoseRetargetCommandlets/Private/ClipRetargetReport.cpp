#include "ClipRetargetReport.h"

#include "ClipRetargetExitCode.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>

namespace rocks::commandlet_host {

namespace ClipRetargetReport_cpp {

namespace {

StringView DescribeIssue(ClipRetargetIssue issue) noexcept {
    switch (issue) {
    case ClipRetargetIssue::None:
        return "no problem";
    case ClipRetargetIssue::NotFound:
        return "no such asset";
    case ClipRetargetIssue::Unreadable:
        return "the asset cannot be opened";
    case ClipRetargetIssue::UnsupportedType:
        return "only clips and compositions can be retargeted";
    case ClipRetargetIssue::OtherSkeleton:
        return "it uses another skeleton than the source mesh";
    case ClipRetargetIssue::InvalidPath:
        return "the new path is not a valid asset path";
    case ClipRetargetIssue::IsSource:
        return "the new path is one of the originals; give a folder, prefix or suffix";
    case ClipRetargetIssue::SameTarget:
        return "two assets would be written to this path";
    case ClipRetargetIssue::PathTaken:
        return "another kind of asset or an alias is at the new path";
    case ClipRetargetIssue::AlreadyExists:
        return "an asset is already there; --overwrite replaces it";
    case ClipRetargetIssue::Imported:
        return "the asset at the new path is imported; importing it again would undo the change";
    case ClipRetargetIssue::TargetSkeleton:
        return "the asset at the new path uses another skeleton than the target mesh";
    case ClipRetargetIssue::UnsavedEdits:
        return "the asset at the new path has unsaved edits";
    case ClipRetargetIssue::NotWritable:
        return "the new path cannot be written";
    case ClipRetargetIssue::TargetOpen:
        return "the composition at the new path is open";
    case ClipRetargetIssue::BaseClipCycle:
        return "the base clips of the additive clips refer to each other";
    case ClipRetargetIssue::DependencyFailed:
        return "a clip it needs is missing or cannot be made";
    case ClipRetargetIssue::RetargetFailed:
        return "the calculation failed";
    case ClipRetargetIssue::WriteFailed:
        return "the asset cannot be written";
    }

    return "unknown problem";
}

// 만든 컴포지션을 다시 열어 보지 못했는지다.
bool IsUnchecked(const ClipRetargetItem& item) noexcept {
    return item.kind == ClipRetargetKind::Composition && item.state == ClipRetargetState::Written &&
           item.diagnostic.error != ErrorCode::None;
}

} // namespace

} // namespace ClipRetargetReport_cpp

ClipRetargetReport::ClipRetargetReport(CommandletOutput& output, Allocator& allocator,
                                       NamePool& names, const ClipRetargetSources& sources,
                                       bool isCheck) noexcept
    : output_(&output), allocator_(&allocator), names_(&names), sources_(&sources),
      isCheck_(isCheck) {
}

Result<void> ClipRetargetReport::WriteLine(StringView line) noexcept {
    return output_->write(output_->context, CommandletStream::Output, line);
}

ClipRetargetReport::Outcome ClipRetargetReport::Judge(const ClipRetargetItem& item) const noexcept {
    if (item.issue == ClipRetargetIssue::OtherSkeleton && sources_->IsFromFolder(item.source)) {
        return Outcome::Skipped;
    }

    if (item.issue != ClipRetargetIssue::None) {
        return Outcome::Failed;
    }

    switch (item.state) {
    case ClipRetargetState::Written:
        return Outcome::Made;
    case ClipRetargetState::Reused:
        return Outcome::Reused;
    case ClipRetargetState::Planned:
        return isCheck_ ? Outcome::Made : Outcome::Failed;
    case ClipRetargetState::Failed:
    case ClipRetargetState::Removed:
        break;
    }

    return Outcome::Failed;
}

Result<void> ClipRetargetReport::AppendState(StringBuilderBase& line, const ClipRetargetItem& item,
                                             Outcome outcome) const noexcept {
    using namespace ClipRetargetReport_cpp;
    switch (outcome) {
    case Outcome::Made: {
        const StringView verb = item.overwrites ? "overwritten" : "written";
        if (isCheck_) {
            return line.TryAppendFormat("will be {}", verb);
        }

        if (IsUnchecked(item)) {
            return line.TryAppendFormat("{}, but it cannot be checked ({})", verb,
                                        ErrorCodeName(item.diagnostic.error));
        }

        return item.compositionIssues.IsEmpty()
                   ? line.TryAppend(verb)
                   : line.TryAppendFormat("{}, but it cannot play", verb);
    }
    case Outcome::Reused:
        return line.TryAppend("used as it is");
    case Outcome::Skipped:
        return line.TryAppend("skipped: it uses another skeleton");
    case Outcome::Failed:
        break;
    }

    // 다른 까닭으로 실행이 멈춰 만들지 않았거나 지운 것이다.
    if (item.issue == ClipRetargetIssue::None) {
        return line.TryAppend(item.state == ClipRetargetState::Removed ? "removed" : "not made");
    }

    if (auto named = line.TryAppendFormat("{}: {}", ClipRetargetIssueName(item.issue),
                                          DescribeIssue(item.issue));
        !named) {
        return named;
    }

    if (item.diagnostic.code != AssetDiagnosticCode::None) {
        return line.TryAppendFormat(" ({}, {})", ErrorCodeName(item.diagnostic.error),
                                    AssetDiagnosticName(item.diagnostic.code));
    }

    return item.diagnostic.error == ErrorCode::None
               ? Result<void>::Success()
               : line.TryAppendFormat(" ({})", ErrorCodeName(item.diagnostic.error));
}

Result<void> ClipRetargetReport::WriteItem(const ClipRetargetItem& item) noexcept {
    using namespace ClipRetargetReport_cpp;
    const Outcome outcome = Judge(item);
    switch (outcome) {
    case Outcome::Made:
        ++made_;
        break;
    case Outcome::Reused:
        ++reused_;
        break;
    case Outcome::Skipped:
        ++skipped_;
        break;
    case Outcome::Failed:
        ++failed_;
        break;
    }

    hasBroken_ = hasBroken_ || !item.compositionIssues.IsEmpty() || IsUnchecked(item);
    StringBuilder<LineBytes> line(*allocator_);
    auto step = item.sourcePath.IsEmpty() ? line.TryAppendFormat("{}", item.source)
                                          : line.TryAppend(item.sourcePath.View());
    if (step && !item.targetPath.IsEmpty()) {
        step = line.TryAppendFormat(" -> {}", item.targetPath);
    }

    if (step) {
        step = line.TryAppend(": ");
    }

    if (step) {
        step = AppendState(line, item, outcome);
    }

    if (step) {
        step = line.TryAppend("\n");
    }

    return step ? WriteLine(line.View()) : Move(step);
}

Result<void> ClipRetargetReport::WriteItems(const ClipRetargetPlan& plan) noexcept {
    for (const ClipRetargetItem& item : plan.items) {
        if (auto written = WriteItem(item); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> ClipRetargetReport::WriteSkeletonChange(StringView what, Name name) noexcept {
    auto text = names_->Acquire(name);
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    StringBuilder<LineBytes> line(*allocator_);
    auto formatted = line.TryAppendFormat("target skeleton: {} the {} {}\n",
                                          isCheck_ ? "will get" : "got", what, text.Value().View());
    return formatted ? WriteLine(line.View()) : Move(formatted);
}

Result<void> ClipRetargetReport::WriteSkeletonChanges(const ClipRetargetPlan& before,
                                                      const ClipRetargetPlan& after) noexcept {
    if (before.addsRetargetSource && (isCheck_ || !after.addsRetargetSource)) {
        if (auto written = WriteSkeletonChange("pose", before.retargetSource); !written) {
            return written;
        }
    }

    for (const RetargetSlot& slot : before.newSlots) {
        bool isLeft = false;
        for (const RetargetSlot& left : after.newSlots) {
            isLeft = isLeft || left.slot == slot.slot;
        }

        if (!isCheck_ && isLeft) {
            continue;
        }

        if (auto written = WriteSkeletonChange("slot", slot.slot); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<int32> ClipRetargetReport::WriteTotals() noexcept {
    StringBuilder<LineBytes> line(*allocator_);
    if (auto formatted = line.TryAppendFormat(
            "{} {}, {} used as they are, {} skipped, {} failed\n", made_,
            isCheck_ ? StringView("to write") : StringView("written"), reused_, skipped_, failed_);
        !formatted) {
        return Result<int32>::Failure(formatted.Error());
    }

    if (auto written = WriteLine(line.View()); !written) {
        return Result<int32>::Failure(written.Error());
    }

    const bool isEverythingMade = failed_ == 0 && !hasBroken_ && made_ + reused_ != 0;
    return Result<int32>::Success(isEverythingMade ? 0 : ClipRetargetFailed);
}

} // namespace rocks::commandlet_host
