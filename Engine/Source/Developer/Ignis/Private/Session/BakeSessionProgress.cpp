#include "BakeSessionProgress.h"

#include <Localization/Loc.h>
#include <Progress/ProgressHub.h>

namespace rocks::bake_session {

namespace BakeSessionProgress_cpp {

namespace {

constexpr TextLiteral ExtractTitle =
    Loc("Ignis.Progress.Extract", "Reading the scene to build lighting");
constexpr TextLiteral BuildTitle = Loc("Ignis.Progress.Build", "Building lighting");
constexpr TextLiteral PreparingText = Loc("Ignis.Progress.PreparePreview", "Preparing preview");
constexpr TextLiteral UpdatingText = Loc("Ignis.Progress.UpdateScene", "Updating the scene");

// 배경 작업의 하위 작업이다.
struct ChildDesc {
    BakeSessionStage stage;
    TextLiteral title;
    // 전체 시간에서 차지하는 몫의 어림이다. 계산이 거의 전부다.
    double weight;
};

constexpr ChildDesc ChildDescs[] = {
    {BakeSessionStage::Bake, Loc("Ignis.Progress.Compute", "Computing lighting"), 95.0},
    {BakeSessionStage::Assemble, Loc("Ignis.Progress.Assemble", "Saving lightmaps"), 4.0},
    {BakeSessionStage::Publish, Loc("Ignis.Progress.Publish", "Updating levels"), 1.0},
};

Text TextOf(BakeProgressMessage message) noexcept {
    switch (message) {
    case BakeProgressMessage::PreparingPreview:
        return PreparingText;
    case BakeProgressMessage::UpdatingScene:
        return UpdatingText;
    case BakeProgressMessage::None:
        break;
    }

    return Text();
}

ProgressTaskHandle BeginTask(TextLiteral literal, ProgressTaskDesc desc) noexcept {
    const Text title = literal;
    desc.title = &title;
    auto begun = ProgressHub::Get().Begin(desc);
    return begun ? Move(begun.Value()) : ProgressTaskHandle();
}

} // namespace

} // namespace BakeSessionProgress_cpp

CancelToken BakeSessionProgress::BeginExtract(const CancelToken& cancel,
                                              ProgressPresentation presentation) noexcept {
    using namespace BakeSessionProgress_cpp;
    ProgressTaskDesc desc;
    desc.presentation = presentation;
    desc.cancel = ProgressCancel::UserCancellable;
    desc.externalCancel = cancel;
    ProgressTaskHandle& task = stages_[static_cast<uint32>(BakeSessionStage::Extract)];
    task = BeginTask(ExtractTitle, desc);
    return task.IsValid() ? task.Token() : cancel;
}

CancelToken BakeSessionProgress::BeginBake(const CancelToken& cancel) noexcept {
    using namespace BakeSessionProgress_cpp;
    FinishStage(BakeSessionStage::Extract);
    (void)Finish(ProgressOutcome::Cancelled);
    message_ = BakeProgressMessage::None;
    ProgressTaskDesc desc;
    desc.presentation = ProgressPresentation::Background;
    desc.cancel = ProgressCancel::UserCancellable;
    desc.externalCancel = cancel;
    // 진행은 하위 작업만 보고한다.
    desc.selfWeight = 0.0;
    task_ = BeginTask(BuildTitle, desc);
    if (!task_.IsValid()) {
        return cancel;
    }

    // 비율이 뒤로 가지 않도록 하위 작업을 처음에 모두 만든다.
    for (const ChildDesc& item : ChildDescs) {
        ProgressTaskDesc child;
        child.parent = task_.Id();
        child.presentation = ProgressPresentation::Background;
        child.weightInParent = item.weight;
        stages_[static_cast<uint32>(item.stage)] = BeginTask(item.title, child);
    }

    return task_.Token();
}

void BakeSessionProgress::ShowMessage(BakeProgressMessage message) noexcept {
    if (message == message_) {
        return;
    }

    message_ = message;
    if (task_.IsValid()) {
        (void)task_.SetMessage(BakeSessionProgress_cpp::TextOf(message));
    }
}

void BakeSessionProgress::Report(BakeSessionStage stage, uint64 done, uint64 total) noexcept {
    ProgressTaskHandle& task = stages_[static_cast<uint32>(stage)];
    if (task.IsValid() && total != 0) {
        const double fraction = static_cast<double>(done) / static_cast<double>(total);
        (void)task.SetExternalProgress(ProgressShape::Count, fraction, done, total);
    }
}

void BakeSessionProgress::FinishStage(BakeSessionStage stage) noexcept {
    ProgressTaskHandle& task = stages_[static_cast<uint32>(stage)];
    if (task.IsValid()) {
        (void)task.Finish(ProgressOutcome::Succeeded);
        task = ProgressTaskHandle();
    }
}

ProgressTaskId BakeSessionProgress::Finish(ProgressOutcome outcome) noexcept {
    const ProgressTaskId top = task_.IsValid() ? task_.Id() : Task(BakeSessionStage::Extract);
    for (ProgressTaskHandle& stage : stages_) {
        if (stage.IsValid()) {
            (void)stage.Finish(outcome);
            stage = ProgressTaskHandle();
        }
    }

    if (task_.IsValid()) {
        (void)task_.Finish(outcome);
        task_ = ProgressTaskHandle();
    }

    return top;
}

} // namespace rocks::bake_session
