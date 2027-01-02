#include "BakeHlodRun.h"

#include "BakeHlodCommand.h"
#include "BakeHlodInputs.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Base/TypeTraits.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetWriteScope.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorFramework/Shell/ShellCommandletLevel.h>
#include <Hlod/HlodLayerAsset.generated.h>
#include <Hlod/HlodLayerAsset.h>
#include <Hlod/HlodLayerProblem.h>
#include <HlodBuild/DeleteLevelHlod.h>
#include <HlodBuild/HlodJobChoice.h>
#include <HlodBuild/HlodLevelBake.h>
#include <HlodBuild/HlodLevelBakeDesc.h>
#include <HlodBuild/HlodPartialProblem.h>
#include <HlodBuild/HlodStandInFailure.h>
#include <HlodBuild/HlodUndeletedAsset.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Thread.h>
#include <Progress/CommandProgress.h>
#include <Progress/ProgressBinding.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressScope.h>
#include <Progress/ProgressTaskHandle.h>
#include <TargetProfiles/TargetProfile.h>
#include <World/World.h>
#include <WorldStreamingEditor/HlodGridPlanner.h>

namespace rocks {

namespace {

constexpr TextLiteral BakeHlodTitle = Loc("HlodEditor.Progress.Bake", "Baking HLOD");
constexpr ContextId BakeHlodDraftContext{0x42414b45484c4f44ull, 1};
constexpr uint32 BakeHlodRetryMilliseconds = 100;
constexpr uint64 BakeHlodNanosecondsPerMillisecond = 1'000'000;
constexpr StringView BakeHlodEngineMount = "/Engine/";

StringView LayerProblemText(HlodLayerProblem problem) noexcept {
    switch (problem) {
    case HlodLayerProblem::None:
        break;
    case HlodLayerProblem::ValueOutOfRange:
        return "one of its values is out of range";
    case HlodLayerProblem::MissingCustomBuilder:
        return "it uses a custom builder but names none";
    case HlodLayerProblem::LockedBordersWithTriangleLimit:
        return "locked borders and a triangle limit cannot be used together";
    case HlodLayerProblem::EmptyReplacement:
        return "a material replacement is empty";
    case HlodLayerProblem::RepeatedReplacement:
        return "a material is replaced twice";
    case HlodLayerProblem::ParentCycle:
        return "its parent layers form a loop";
    case HlodLayerProblem::TooManyStages:
        return "it has too many parent layers";
    case HlodLayerProblem::ParentKeepsSourceMaterials:
        return "its parent layer needs source materials, but this layer bakes them";
    }

    return "it is not valid";
}

StringView GridProblemText(HlodGridProblem problem) noexcept {
    return problem == HlodGridProblem::TwoStages
               ? StringView("its HLOD grid is used by two stages; give each stage its own grid")
               : StringView("the cells of its HLOD grid are too large; set a smaller grid");
}

StringView PartialProblemText(HlodPartialProblem problem) noexcept {
    switch (problem) {
    case HlodPartialProblem::None:
        break;
    case HlodPartialProblem::NothingChosen:
        return "nothing matches --cell and --layer";
    case HlodPartialProblem::NoResult:
        return "the level has no saved HLOD yet";
    case HlodPartialProblem::GridsChanged:
        return "the streaming grids changed since the last bake";
    case HlodPartialProblem::CellsChanged:
        return "the streaming cells changed since the last bake";
    case HlodPartialProblem::ResultLost:
        return "the saved HLOD level cannot be read";
    case HlodPartialProblem::AssetLost:
        return "the saved HLOD uses an asset that cannot be read";
    }

    return "the last result cannot be kept";
}

// 진단의 이름과 까닭이다(Docs/Design/Hlod 3.8절).
struct StandInProblemText {
    StringView code;
    StringView reason;
};

StandInProblemText TextOfStandInProblem(HlodStandInProblem problem) noexcept {
    switch (problem) {
    case HlodStandInProblem::LayerUnreadable:
        return {"InvalidHlodSetup", "the layer cannot be opened"};
    case HlodStandInProblem::BuilderMissing:
        return {"HlodBuilderMissing", "the builder is not registered"};
    case HlodStandInProblem::SourceMissing:
        return {"HlodSourceMissing", "a mesh cannot be read"};
    case HlodStandInProblem::SourceChanged:
        return {"HlodSourceChanged", "a mesh was saved during the bake; bake again"};
    case HlodStandInProblem::None:
    case HlodStandInProblem::BuildFailed:
        break;
    }

    return {"HlodBakeFailed", "the builder failed"};
}

// 하던 일을 두는 폴더다.
Result<String> HlodJobRoot(Allocator& allocator, const ProjectLayout& layout,
                           const AssetId& level) noexcept {
    return TryFormat(allocator, "{}/Hlod/{}", layout.IntermediateDirectory(), level.value);
}

} // namespace

BakeHlodRun::BakeHlodRun(const BakeHlodInputs& inputs, editor::ShellCommandletContext& context,
                         const BakeHlodOptions& options) noexcept
    : inputs_(inputs), context_(context), options_(options), allocator_(context.allocator) {
}

CommandletStream BakeHlodRun::Notes() const noexcept {
    return options_.progress.mode == CommandProgressMode::Jsonl ? CommandletStream::Error
                                                                : CommandletStream::Output;
}

template <typename... Args>
Result<void> BakeHlodRun::Line(CommandletStream stream, StringView format,
                               const Args&... args) const noexcept {
    constexpr usize LineBytes = 256;
    StringBuilder<LineBytes> line(allocator_);
    auto made = line.TryAppendFormat("{}: ", BakeHlodCommandName);
    made = made ? line.TryAppendFormat(format, args...) : Move(made);
    made = made ? line.TryAppend("\n") : Move(made);
    return made ? context_.output.write(context_.output.context, stream, line.View()) : Move(made);
}

template <typename... Args>
Result<int32> BakeHlodRun::End(int32 code, StringView format, const Args&... args) const noexcept {
    auto printed = Line(code == 0 ? Notes() : CommandletStream::Error, format, args...);
    return printed ? Result<int32>::Success(code) : Result<int32>::Failure(printed.Error());
}

bool BakeHlodRun::IsStopped() const noexcept {
    return context_.IsStopRequested() || cancel_.IsCancellationRequested();
}

StringView BakeHlodRun::PathOf(const AssetId& asset) const noexcept {
    auto entry = context_.assets.Service().Index().FindById(asset);
    return entry ? entry.Value()->path.View() : StringView();
}

bool BakeHlodRun::WaitForLock(uint64 startNanoseconds) const noexcept {
    const uint64 waited =
        (platform::MonotonicNanoseconds() - startNanoseconds) / BakeHlodNanosecondsPerMillisecond;
    if (waited >= options_.waitMilliseconds || IsStopped()) {
        return false;
    }

    platform::SleepFor(BakeHlodRetryMilliseconds);
    return true;
}

template <class Work>
auto BakeHlodRun::WithWriteLock(Work&& work) noexcept {
    using Out = decltype(work(DeclVal<const AssetDatabaseLock&>()));
    const uint64 start = platform::MonotonicNanoseconds();
    for (;;) {
        auto done = Out::Failure(ErrorCode::Busy);
        {
            auto scope = context_.assets.BeginWrite();
            done = scope ? work(scope.Value().Lock()) : Out::Failure(scope.Error());
        }

        if (done || done.Error() != ErrorCode::Busy || !WaitForLock(start)) {
            return done;
        }
    }
}

Result<int32> BakeHlodRun::Run() noexcept {
    if (options_.isDeleting) {
        return Delete();
    }

    auto opened = editor::OpenCommandletLevel(context_, BakeHlodCommandName, options_.level);
    if (!opened) {
        return Result<int32>::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Result<int32>::Success(BakeHlodRefused);
    }

    level_ = context_.levels.LevelId();
    using Step = Result<int32> (BakeHlodRun::*)() noexcept;
    constexpr Step Steps[] = {&BakeHlodRun::CheckLevel, &BakeHlodRun::LockLevel,
                              &BakeHlodRun::FinishPendingEdits};
    for (const Step step : Steps) {
        auto code = (this->*step)();
        if (!code || code.Value() != 0) {
            return code;
        }
    }

    CommandProgressDesc desc;
    desc.terminationContext = &context_;
    desc.terminationRequested = [](void* context) noexcept {
        return static_cast<editor::ShellCommandletContext*>(context)->IsStopRequested();
    };
    CommandProgress progress;
    if (auto started = progress.Start(allocator_, options_.progress, desc); !started) {
        return End(BakeHlodRefused, "cannot start the progress output ({})",
                   ErrorCodeName(started.Error()));
    }

    // 작업과 묶음은 progress보다 먼저 끝난다.
    auto code = Bake();
    cancel_ = CancelToken();
    progress.Flush();
    progress.Stop();
    return code;
}

Result<int32> BakeHlodRun::RefuseEngineLevel() noexcept {
    return PathOf(level_).StartsWith(BakeHlodEngineMount, StringComparison::IgnoreAsciiCase)
               ? End(BakeHlodRefused, "{} belongs to the engine, so its HLOD cannot be changed",
                     options_.level)
               : Result<int32>::Success(0);
}

Result<int32> BakeHlodRun::FindLevel() noexcept {
    auto path = context_.assets.Layout().ParsePath(options_.level, nullptr);
    if (!path) {
        return path.Error() == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(path.Error())
                   : End(BakeHlodRefused, "'{}' is not a content path; use /Game/<folder>/<name>",
                         options_.level);
    }

    auto entry = context_.assets.Service().Index().FindByPath(path.Value());
    if (!entry || entry.Value()->type != GeneratedType<LevelAsset>::Id()) {
        return End(BakeHlodRefused, "the level {} was not found", options_.level);
    }

    level_ = entry.Value()->id;
    return Result<int32>::Success(0);
}

Result<int32> BakeHlodRun::Delete() noexcept {
    using Step = Result<int32> (BakeHlodRun::*)() noexcept;
    constexpr Step Steps[] = {&BakeHlodRun::FindLevel, &BakeHlodRun::RefuseEngineLevel,
                              &BakeHlodRun::LockLevel};
    for (const Step step : Steps) {
        auto code = (this->*step)();
        if (!code || code.Value() != 0) {
            return code;
        }
    }

    auto jobRoot = HlodJobRoot(allocator_, context_.assets.Layout(), level_);
    if (!jobRoot) {
        return Result<int32>::Failure(jobRoot.Error());
    }

    Array<HlodUndeletedAsset> undeleted(allocator_);
    auto deleted = WithWriteLock([&](const AssetDatabaseLock& lock) noexcept {
        undeleted.Clear();
        return DeleteLevelHlod(allocator_, context_.assets.Service(), lock, level_,
                               platform::PhysicalFileSystem(), jobRoot.Value().View(), undeleted);
    });
    if (!deleted) {
        return deleted.Error() == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(deleted.Error())
                   : End(BakeHlodSaveFailed,
                         "the HLOD of {} could not be deleted ({}); see the log", options_.level,
                         ErrorCodeName(deleted.Error()));
    }

    if (!deleted.Value()) {
        return End(0, "{} has no saved HLOD", options_.level);
    }

    if (auto reported = ReportUndeleted(undeleted.View()); !reported) {
        return Result<int32>::Failure(reported.Error());
    }

    return undeleted.IsEmpty()
               ? End(0, "deleted the HLOD of {}", options_.level)
               : End(BakeHlodSaveFailed,
                     "the level {} no longer uses its HLOD, but {} files are left; run the same "
                     "command again after fixing the problems above",
                     options_.level, undeleted.Size());
}

Result<void> BakeHlodRun::ReportUndeleted(Span<const HlodUndeletedAsset> undeleted) noexcept {
    for (const HlodUndeletedAsset& asset : undeleted) {
        const StringView user =
            asset.referencers.IsEmpty() ? StringView("nothing") : asset.referencers[0].View();
        if (auto printed = Line(CommandletStream::Error,
                                "warning: the old HLOD asset {} could not be deleted ({}, used by "
                                "{})",
                                asset.path.View(), ErrorCodeName(asset.error), user);
            !printed) {
            return printed;
        }
    }

    return Result<void>::Success();
}

Result<int32> BakeHlodRun::CheckLevel() noexcept {
    const editor::EditorLevelSession& levels = context_.levels;
    if (auto refused = RefuseEngineLevel(); !refused || refused.Value() != 0) {
        return refused;
    }

    // 까닭은 레벨을 연 쪽이 경고 로그로 남겼다.
    if (levels.IsReadOnly() || levels.OpenResult().failedPlacements != 0) {
        return End(BakeHlodRefused,
                   "{} did not open completely, so its HLOD would miss objects; see the log",
                   options_.level);
    }

    const EditorPackageSet& packages = context_.assets.Packages();
    const EditorPackageInfo* package = packages.Find(level_);
    const PackageUnresolvedImport* lost =
        package != nullptr ? packages.FirstUnresolved(*package) : nullptr;
    if (lost != nullptr) {
        return End(BakeHlodRefused,
                   "{} refers to assets that could not be found (first {}); save it once in the "
                   "editor",
                   options_.level, lost->target);
    }

    return Result<int32>::Success(0);
}

Result<int32> BakeHlodRun::LockLevel() noexcept {
    auto held = levelLock_.TryAcquire(context_.assets.Layout().IntermediateDirectory(), level_);
    if (!held) {
        return held.Error() == ErrorCode::OutOfMemory
                   ? Result<int32>::Failure(held.Error())
                   : End(BakeHlodRefused, "cannot lock {} for baking ({})", options_.level,
                         ErrorCodeName(held.Error()));
    }

    return held.Value()
               ? Result<int32>::Success(0)
               : End(BakeHlodRefused, "another bake of the HLOD or the lighting of {} is running",
                     options_.level);
}

Result<void> BakeHlodRun::ListActors(Array<Guid>& out) noexcept {
    World& world = *context_.levels.GetWorld();
    auto done = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        done = done ? out.TryPushBack(world.GetEntityId(actor)) : Move(done);
    });
    return done;
}

Result<int32> BakeHlodRun::FinishPendingEdits() noexcept {
    Array<Guid> before(allocator_);
    Array<Guid> after(allocator_);
    auto listed = ListActors(before);
    context_.worldServices.NotifySaving(context_.levels.LevelId(), false);
    listed = listed ? ListActors(after) : Move(listed);
    if (!listed) {
        return Result<int32>::Failure(listed.Error());
    }

    bool isSame = before.Size() == after.Size();
    for (usize index = 0; isSame && index < before.Size(); ++index) {
        isSame = before[index] == after[index];
    }

    // 저장된 레벨을 굽는다. 여는 동안 고쳐진 레벨은 저장된 것과 다르고, 연결을 저장할 수도 없다.
    const EditorPackageInfo* package = context_.assets.Packages().Find(level_);
    isSame = isSame && (package == nullptr || !package->dirty);
    return isSame
               ? Result<int32>::Success(0)
               : End(BakeHlodRefused, "opening {} changed it; open and save it in the editor first",
                     options_.level);
}

Result<int32> BakeHlodRun::Bake() noexcept {
    TargetProfile profile(allocator_);
    if (auto read = inputs_.readProfile.Execute(context_.assets, profile); !read) {
        return End(BakeHlodRefused, "the host target profile cannot be read ({})",
                   ErrorCodeName(read.Error()));
    }

    auto jobRoot = HlodJobRoot(allocator_, context_.assets.Layout(), level_);
    if (!jobRoot) {
        return Result<int32>::Failure(jobRoot.Error());
    }

    World& world = *context_.levels.GetWorld();
    EditorLevelWorldDesc draft;
    draft.packages = &context_.assets.Packages();
    draft.types = &context_.assets.Types();
    draft.names = &context_.assets.Names();
    draft.settings = world.Settings();
    draft.name = "HlodLevel";
    draft.context = BakeHlodDraftContext;
    platform::FileSystem& files = platform::PhysicalFileSystem();
    HlodLevelBake bake(allocator_, HlodLevelBakeDesc{context_.assets.Service(), files, world,
                                                     context_.levels.Level(), level_,
                                                     inputs_.sources, inputs_.builders, profile,
                                                     files, jobRoot.Value().View(), draft});

    // 진행을 끄면 작업이 열리지 않는다. 굽기는 그대로 한다.
    const Text title = BakeHlodTitle;
    ProgressTaskDesc taskDesc;
    taskDesc.title = &title;
    taskDesc.cancel = ProgressCancel::UserCancellable;
    ProgressTaskHandle task;
    if (auto begun = ProgressHub::Get().Begin(taskDesc)) {
        task = Move(begun.Value());
        cancel_ = task.Token();
    }

    Result<int32> code = Open(bake);
    if (code && code.Value() == 0) {
        auto binding = ProgressBinding::Bind(task.Id(), ProgressBindingRole::Primary);
        code = options_.isChecking ? CheckStandIns(bake) : BakeStandIns(bake);
    }

    if (code && code.Value() == 0 && !options_.isChecking) {
        code = Publish(bake);
    }

    const bool isCancelled = code && code.Value() == CommandletCancelledExitCode;
    if (task.IsValid()) {
        (void)task.Finish(isCancelled                 ? ProgressOutcome::Cancelled
                          : code && code.Value() == 0 ? ProgressOutcome::Succeeded
                                                      : ProgressOutcome::Failed);
    }

    if (!isCancelled) {
        return code;
    }

    return options_.isChecking
               ? End(CommandletCancelledExitCode, "stopped the check of {}", options_.level)
               : End(CommandletCancelledExitCode,
                     "stopped; run the same command again to continue the bake of {}",
                     options_.level);
}

Result<int32> BakeHlodRun::RefuseSetup(const HlodLevelBake& bake) noexcept {
    const HlodLayerSet& layers = bake.Layers();
    if (layers.error != ErrorCode::None) {
        return End(
            BakeHlodRefused, "InvalidHlodSetup: the HLOD layer {} '{}' cannot be opened ({})",
            layers.problemLayer.value, PathOf(layers.problemLayer), ErrorCodeName(layers.error));
    }

    if (layers.problem != HlodLayerProblem::None) {
        return End(BakeHlodRefused, "InvalidHlodSetup: the HLOD layer {}: {}",
                   PathOf(layers.problemLayer), LayerProblemText(layers.problem));
    }

    return End(BakeHlodRefused, "InvalidHlodSetup: the HLOD layer {}: {}",
               PathOf(bake.Plan().problemLayer), GridProblemText(bake.Plan().problem));
}

Result<int32> BakeHlodRun::ReadChoice(HlodJobChoice& choice) noexcept {
    choice.force = options_.isForced;
    Array<StringView> cells(allocator_);
    Array<StringView> layers(allocator_);
    auto done = ListBakeHlodValues(options_, "--cell", cells);
    done = done ? ListBakeHlodValues(options_, "--layer", layers) : Move(done);
    for (usize index = 0; done && index < cells.Size(); ++index) {
        done = choice.TryAddCell(cells[index]);
    }

    for (usize index = 0; done && index < layers.Size(); ++index) {
        auto path = context_.assets.Layout().ParsePath(layers[index], nullptr);
        if (!path && path.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(path.Error());
        }

        auto entry = path ? context_.assets.Service().Index().FindByPath(path.Value())
                          : Result<const AssetIndexEntry*>::Failure(path.Error());
        if (!entry || entry.Value()->type != GeneratedType<HlodLayerAsset>::Id()) {
            return End(BakeHlodRefused, "the HLOD layer {} was not found", layers[index]);
        }

        done = choice.TryAddLayer(entry.Value()->id);
    }

    return done ? Result<int32>::Success(0) : Result<int32>::Failure(done.Error());
}

Result<int32> BakeHlodRun::Open(HlodLevelBake& bake) noexcept {
    HlodJobChoice choice(allocator_);
    if (auto read = ReadChoice(choice); !read || read.Value() != 0) {
        return read;
    }

    auto refusal = bake.Collect();
    const bool isCollected = refusal && refusal.Value() == HlodBakeRefusal::None;
    if (isCollected) {
        if (auto reported = ReportSkipped(bake); !reported) {
            return Result<int32>::Failure(reported.Error());
        }

        if (IsStopped()) {
            return Result<int32>::Success(CommandletCancelledExitCode);
        }

        refusal = options_.isChecking ? bake.OpenCheck()
                                      : WithWriteLock([&](const AssetDatabaseLock& lock) noexcept {
                                            return bake.Open(lock, choice, options_.isDiscarding);
                                        });
    }

    if (!refusal) {
        if (refusal.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(refusal.Error());
        }

        if (refusal.Error() == ErrorCode::Busy) {
            return IsStopped()
                       ? Result<int32>::Success(CommandletCancelledExitCode)
                       : End(BakeHlodSaveFailed, "another process keeps saving the project; use "
                                                 "--wait=<seconds>");
        }

        if (isCollected && options_.isChecking) {
            return End(BakeHlodRefused, "the saved HLOD of {} cannot be read ({}); see the log",
                       options_.level, ErrorCodeName(refusal.Error()));
        }

        return isCollected
                   ? End(BakeHlodSaveFailed, "the HLOD of {} cannot be saved ({}); see the log",
                         options_.level, ErrorCodeName(refusal.Error()))
                   : End(BakeHlodRefused, "the objects of {} cannot be collected ({}); see the log",
                         options_.level, ErrorCodeName(refusal.Error()));
    }

    switch (refusal.Value()) {
    case HlodBakeRefusal::None:
        return Result<int32>::Success(0);
    case HlodBakeRefusal::NoCells:
        return End(BakeHlodRefused,
                   "{} has no streaming cells; turn on Enable Streaming in its World Settings and "
                   "save it",
                   options_.level);
    case HlodBakeRefusal::LayerUnreadable:
    case HlodBakeRefusal::LayerInvalid:
    case HlodBakeRefusal::GridInvalid:
        return RefuseSetup(bake);
    case HlodBakeRefusal::DataUnreadable:
        for (const String& file : bake.Target().unreadFiles) {
            if (auto printed = Line(CommandletStream::Error, "HlodDataUnreadable: {}", file.View());
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        return End(BakeHlodRefused,
                   "the saved HLOD of {} may be in a file that cannot be read; restore or repair "
                   "the files above first",
                   options_.level);
    case HlodBakeRefusal::PartialRefused:
        return End(
            BakeHlodRefused,
            bake.Partial().problem == HlodPartialProblem::NothingChosen
                ? StringView("HlodPartialRefused: {} was not baked: {}")
                : StringView("HlodPartialRefused: cannot bake only a part of {}: {}; bake it "
                             "without --cell and --layer"),
            options_.level, PartialProblemText(bake.Partial().problem));
    case HlodBakeRefusal::JobPending:
        return End(BakeHlodRefused,
                   "HlodJobPending: an unfinished bake of {} covered {} and {}; finish it with the "
                   "same options or throw it away with --discard",
                   options_.level,
                   bake.Job().PendingChoice().IsPartial() ? StringView("only some cells or layers")
                                                          : StringView("the whole level"),
                   bake.Job().PendingChoice().force ? StringView("used --force")
                                                    : StringView("did not use --force"));
    }

    return Result<int32>::Failure(ErrorCode::InvalidArgument);
}

Result<void> BakeHlodRun::ReportSkipped(const HlodLevelBake& bake) noexcept {
    const HlodCollectedSources& collected = bake.Collected();
    for (const AssetId& parent : bake.Plan().unusedParents) {
        if (auto printed = Line(CommandletStream::Error,
                                "warning: the parent of the HLOD layer {} is not used, because "
                                "the results of the layer are always loaded",
                                PathOf(parent));
            !printed) {
            return printed;
        }
    }

    uint32 unsupported = 0;
    for (const HlodUnsupportedType& type : collected.unsupported) {
        unsupported += type.components;
    }

    for (const HlodMissingSource& missing : collected.missing) {
        if (auto printed = Line(CommandletStream::Error,
                                "HlodSourceMissing: the mesh {} '{}' of component {} of actor {} "
                                "cannot be read ({})",
                                missing.mesh.value, PathOf(missing.mesh), missing.component.View(),
                                missing.actor, ErrorCodeName(missing.error));
            !printed) {
            return printed;
        }
    }

    if (unsupported == 0 && collected.movable == 0 && collected.withoutLayer == 0) {
        return Result<void>::Success();
    }

    return Line(Notes(),
                "HlodSourceSkipped: left out {} movable components, {} components of types without "
                "HLOD and {} components without an HLOD layer",
                collected.movable, unsupported, collected.withoutLayer);
}

StringView BakeHlodRun::CellOf(const HlodLevelBake& bake, uint32 index) noexcept {
    const HlodDataValues& data = bake.Plan().data;
    for (const HlodCellRecord& candidate : data.cells) {
        if (candidate.cell == data.actors[index].sourceCell) {
            return candidate.name.View();
        }
    }

    return StringView();
}

Result<void> BakeHlodRun::ReportFailure(const HlodLevelBake& bake, uint32 index,
                                        const HlodStandInFailure& failure) noexcept {
    const HlodActorRecord& record = bake.Plan().data.actors[index];
    const StandInProblemText text = TextOfStandInProblem(failure.problem);
    const StringView subject =
        failure.asset.IsNull() ? failure.builder.View() : PathOf(failure.asset);
    return Line(CommandletStream::Error, "{}: cell {}, layer {}: {} ({}, {})", text.code,
                CellOf(bake, index), PathOf(record.layer.asset), text.reason, subject,
                ErrorCodeName(failure.error));
}

Result<int32> BakeHlodRun::BakeStandIns(HlodLevelBake& bake) noexcept {
    HlodStandInRun& run = bake.Run();
    uint32 counts[static_cast<uint32>(HlodStandInOutcome::Kept) + 1] = {};
    ProgressScope scope(static_cast<double>(run.Count()));
    for (uint32 index = 0; index < run.Count(); ++index) {
        if (IsStopped()) {
            return Result<int32>::Success(CommandletCancelledExitCode);
        }

        scope.EnterStep();
        HlodStandInFailure failure(allocator_);
        auto outcome = run.Step(index, failure);
        if (!outcome) {
            return outcome.Error() == ErrorCode::OutOfMemory
                       ? Result<int32>::Failure(outcome.Error())
                       : End(BakeHlodBakeFailed, "the bake of {} stopped ({}); see the log",
                             options_.level, ErrorCodeName(outcome.Error()));
        }

        ++counts[static_cast<uint32>(outcome.Value())];
        if (run.IsLastEmpty()) {
            if (auto printed =
                    Line(CommandletStream::Error,
                         "HlodEmptyResult: cell {}, layer {}: warning: nothing is left "
                         "to draw, so the cell disappears when it is far away",
                         CellOf(bake, index), PathOf(bake.Plan().data.actors[index].layer.asset));
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        if (outcome.Value() == HlodStandInOutcome::Failed) {
            if (auto reported = ReportFailure(bake, index, failure); !reported) {
                return Result<int32>::Failure(reported.Error());
            }
        }
    }

    const auto count = [&counts](HlodStandInOutcome outcome) noexcept {
        return counts[static_cast<uint32>(outcome)];
    };
    if (!run.IsComplete()) {
        return End(BakeHlodBakeFailed,
                   "{} of {} stand-ins of {} failed, {} were not started and {} sources could not "
                   "be read, so nothing was published; fix the problems above and bake again",
                   count(HlodStandInOutcome::Failed), run.Count(), options_.level,
                   count(HlodStandInOutcome::Blocked), bake.Collected().missing.Size());
    }

    return End(0, "{} stand-ins: {} baked, {} continued, {} unchanged, {} not chosen", run.Count(),
               count(HlodStandInOutcome::Baked), count(HlodStandInOutcome::Resumed),
               count(HlodStandInOutcome::Reused), count(HlodStandInOutcome::Kept));
}

Result<int32> BakeHlodRun::CheckStandIns(HlodLevelBake& bake) noexcept {
    HlodStandInRun& run = bake.Run();
    uint32 stale = 0;
    uint32 undecided = 0;
    uint32 failed = 0;
    ProgressScope scope(static_cast<double>(run.Count()));
    for (uint32 index = 0; index < run.Count(); ++index) {
        if (IsStopped()) {
            return Result<int32>::Success(CommandletCancelledExitCode);
        }

        scope.EnterStep();
        HlodStandInFailure failure(allocator_);
        auto outcome = run.Step(index, failure);
        if (!outcome) {
            return outcome.Error() == ErrorCode::OutOfMemory
                       ? Result<int32>::Failure(outcome.Error())
                       : End(BakeHlodRefused, "the check of {} stopped ({}); see the log",
                             options_.level, ErrorCodeName(outcome.Error()));
        }

        auto printed = Result<void>::Success();
        const StringView layer = PathOf(bake.Plan().data.actors[index].layer.asset);
        switch (outcome.Value()) {
        case HlodStandInOutcome::Stale:
            ++stale;
            printed = Line(Notes(), "cell {}, layer {}: out of date", CellOf(bake, index), layer);
            break;
        case HlodStandInOutcome::MayBeStale:
            ++undecided;
            printed = Line(Notes(), "cell {}, layer {}: may change with the cells it stands for",
                           CellOf(bake, index), layer);
            break;
        case HlodStandInOutcome::Failed:
            ++failed;
            printed = ReportFailure(bake, index, failure);
            break;
        case HlodStandInOutcome::Blocked:
            ++failed;
            break;
        case HlodStandInOutcome::Reused:
        case HlodStandInOutcome::Resumed:
        case HlodStandInOutcome::Baked:
        case HlodStandInOutcome::Kept:
            break;
        }

        if (!printed) {
            return Result<int32>::Failure(printed.Error());
        }
    }

    const usize missing = bake.Collected().missing.Size();
    if (failed != 0 || missing != 0) {
        return End(BakeHlodBakeFailed,
                   "{} of {} stand-ins of {} cannot be baked and {} sources cannot be read; fix "
                   "the problems above",
                   failed, run.Count(), options_.level, missing);
    }

    if (bake.IsUpToDate()) {
        return End(0, "the HLOD of {} is up to date ({} stand-ins)", options_.level, run.Count());
    }

    // 대신은 모두 맞아도 격자, 셀의 행, 없어진 대신이나 레벨의 연결이 다를 수 있다.
    auto printed =
        stale + undecided != 0
            ? Line(Notes(),
                   "the HLOD of {} is out of date: {} of {} stand-ins, and {} that may "
                   "change with them",
                   options_.level, stale, run.Count(), undecided)
            : Line(Notes(), "the HLOD of {} is out of date: its cells or its settings changed",
                   options_.level);
    return printed ? Result<int32>::Success(BakeHlodOutOfDate)
                   : Result<int32>::Failure(printed.Error());
}

Result<int32> BakeHlodRun::Publish(HlodLevelBake& bake) noexcept {
    Array<HlodUndeletedAsset> undeleted(allocator_);
    auto published = WithWriteLock([&](const AssetDatabaseLock& lock) noexcept {
        undeleted.Clear();
        return bake.Publish(lock, undeleted);
    });
    if (!published) {
        if (published.Error() == ErrorCode::OutOfMemory) {
            return Result<int32>::Failure(published.Error());
        }

        return published.Error() == ErrorCode::Busy && IsStopped()
                   ? Result<int32>::Success(CommandletCancelledExitCode)
                   : End(BakeHlodSaveFailed,
                         "the HLOD of {} was baked but could not be saved ({}); run the same "
                         "command again to save it",
                         options_.level, ErrorCodeName(published.Error()));
    }

    if (auto reported = ReportUndeleted(undeleted.View()); !reported) {
        return Result<int32>::Failure(reported.Error());
    }

    return End(0, "saved the HLOD of {} to {}", options_.level, bake.Target().dataPath.View());
}

} // namespace rocks
