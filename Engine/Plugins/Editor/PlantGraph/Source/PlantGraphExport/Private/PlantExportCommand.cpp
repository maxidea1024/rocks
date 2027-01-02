// plant-export 명령이다(Docs/Design/Foliage 19.7절).
#include "PlantExportArguments.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetCommandlets/ContinueCommand.h>
#include <AssetDatabase/AssetIndex.h>
#include <Core/Move.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraphInstance.generated.h>
#include <PlantGraphExport/PlantExportCommand.h>
#include <PlantGraphExport/PlantExporter.h>

namespace rocks::commandlet_host {

namespace PlantExportCommand_cpp {

namespace {

using namespace plant;

constexpr int32 Failed = 1;
constexpr int32 UsageError = 2;

constexpr StringView Usage =
    "usage: plant-export [options] <plant graph or folder>...\n"
    "  Make the meshes of the Export nodes of plant graphs. A graph is a path such as\n"
    "  /Game/Trees/Oak or an AssetId. A folder stands for the graphs below it; end a path with /\n"
    "  to name a folder that has the same name as an asset. A plant whose content did not change\n"
    "  since the last export is not written. The bark sheets that the meshes use are baked first.\n"
    "  A plant graph instance is exported like a graph, with its own values and its own assets.\n"
    "  --force    write the meshes even when nothing changed\n"
    "  --check    write nothing; show what would be made\n"
    "  --project  the project (default: found from the current folder)\n"
    "  --wait     seconds to wait for the project write lock\n"
    "exit codes: 0 every node is exported, unchanged or skipped, 1 something failed, 2 usage\n";

struct Totals {
    usize failed = 0;
    usize written = 0;
    usize planned = 0;
    usize kept = 0;
};

class ExportCommand {
public:
    ExportCommand(EditSession& session, const PlantExportArguments& arguments,
                  CommandletOutput& output) noexcept
        : session_(session), arguments_(arguments), output_(output),
          allocator_(*session.context->allocator), graphs_(allocator_), items_(allocator_) {
    }

    Result<int32> Run() noexcept {
        // 타입이 없으면 폴더에서 아무것도 나오지 않는다. 그 까닭을 알린다.
        if (auto type = session_.types.Types().Acquire(GeneratedType<PlantGraph>::Id()); !type) {
            return Fail(output_, allocator_, PlantExportName, Failed,
                        "the project does not enable the PlantGraph plugin");
        }

        for (const StringView source : arguments_.sources) {
            auto code = Collect(source);
            if (!code || code.Value() != ContinueCommand) {
                return code;
            }
        }

        CookWorkScheduler workers(allocator_, session_.context->workerLimit);
        PlantExportOptions options;
        options.isForced = arguments_.isForced;
        options.isCheck = arguments_.isCheck;
        // 작업 스레드를 띄우지 못하면 이 스레드가 모두 계산한다.
        options.scheduler = workers.Get();
        auto ran =
            ExportPlantGraphs(*session_.service, arguments_.isCheck ? nullptr : &session_.lock,
                              graphs_.View(), options, items_);
        auto code = Report();
        if (!code || !ran) {
            return ran ? Move(code) : Result<int32>::Failure(ran.Error());
        }

        if (arguments_.isCheck) {
            return code;
        }

        auto flushed = FlushCache(output_, allocator_, PlantExportName, session_);
        return flushed ? Move(code) : Move(flushed);
    }

private:
    Result<int32> Add(AssetId graph) noexcept {
        auto added = graphs_.TryPushBack(graph);
        return added ? Result<int32>::Success(ContinueCommand)
                     : Result<int32>::Failure(added.Error());
    }

    Result<int32> Collect(StringView source) noexcept {
        const AssetIndex& index = session_.service->Index();
        const bool endsWithSlash =
            source != "/" && source.EndsWith("/", StringComparison::CaseSensitive);
        bool isFolder = endsWithSlash;
        if (!isFolder && source.StartsWith("/", StringComparison::CaseSensitive)) {
            auto path = session_.layout.ParsePath(source);
            if (!path && path.Error() == ErrorCode::OutOfMemory) {
                return Result<int32>::Failure(path.Error());
            }

            // "/Game" 같은 마운트의 이름은 에셋의 경로가 아니다.
            isFolder = !path || index.FindByPath(path.Value()).Error() == ErrorCode::NotFound;
        }

        if (isFolder) {
            const usize before = graphs_.Size();
            const StringView folder =
                source.SliceBytes(0, source.ByteCount() - (endsWithSlash ? 1 : 0));
            Array<const AssetIndexEntry*> entries(allocator_);
            if (auto listed = index.ListUnder(folder, true, entries);
                !listed && listed.Error() == ErrorCode::OutOfMemory) {
                return Result<int32>::Failure(listed.Error());
            }

            for (const AssetIndexEntry* const entry : entries) {
                if (entry->type != GeneratedType<PlantGraph>::Id() &&
                    entry->type != GeneratedType<PlantGraphInstance>::Id()) {
                    continue;
                }

                if (auto added = Add(entry->id); !added) {
                    return added;
                }
            }

            if (graphs_.Size() > before) {
                return Result<int32>::Success(ContinueCommand);
            }

            if (endsWithSlash || !entries.IsEmpty()) {
                return Fail(output_, allocator_, PlantExportName, Failed,
                            "NotFound: {}: no folder with plant graphs", source);
            }

            // 옮긴 그래프의 옛 경로일 수 있다. 아래에서 풀거나 알린다.
        }

        AssetId graph;
        auto failure = Result<int32>::Success(Failed);
        if (!ResolveAssetArgument(output_, allocator_, PlantExportName, session_, source, graph,
                                  failure)) {
            return failure;
        }

        return Add(graph);
    }

    Result<int32> Report() noexcept {
        Totals totals;
        StringBuilder<LineBytes> text(allocator_);
        for (const PlantExportItem& item : items_) {
            text.Clear();
            auto step = Describe(item, text, totals);
            for (const String& warning : item.warnings) {
                if (step) {
                    step = text.TryAppendFormat("  warning: {}\n", warning);
                }
            }

            if (step) {
                step = output_.write(output_.context, CommandletStream::Output, text.View());
            }

            if (!step) {
                return Result<int32>::Failure(step.Error());
            }
        }

        text.Clear();
        auto step = arguments_.isCheck
                        ? text.TryAppendFormat("{} to export, {} unchanged or skipped, {} failed\n",
                                               totals.planned, totals.kept, totals.failed)
                        : text.TryAppendFormat("{} exported, {} unchanged or skipped, {} failed\n",
                                               totals.written, totals.kept, totals.failed);
        return step ? Write(output_, CommandletStream::Output, text.View(),
                            totals.failed > 0 ? Failed : 0)
                    : Result<int32>::Failure(step.Error());
    }

    static Result<void> Describe(const PlantExportItem& item, StringBuilder<LineBytes>& text,
                                 Totals& totals) noexcept {
        if (item.IsBarkSheet() && item.state != PlantExportState::Failed) {
            return DescribeSheet(item, text);
        }

        switch (item.state) {
        case PlantExportState::Failed:
            ++totals.failed;
            return text.TryAppendFormat("failed: {}: {}\n", item.graphPath, item.problem);
        case PlantExportState::Written:
            ++totals.written;
            return DescribeMesh("exported", item, text);
        case PlantExportState::Planned:
            ++totals.planned;
            return DescribeMesh("would export", item, text);
        case PlantExportState::Unchanged:
            ++totals.kept;
            return text.TryAppendFormat("unchanged: {} -> {}\n", item.graphPath, item.meshPath);
        case PlantExportState::Skipped:
            ++totals.kept;
            return text.TryAppendFormat("skipped: {} -> {} is already there\n", item.graphPath,
                                        item.meshPath);
        case PlantExportState::NoExportNode:
            return text.TryAppendFormat("nothing to export: {} has no Export node\n",
                                        item.graphPath);
        case PlantExportState::NotChosen:
            break;
        }

        return Result<void>::Success();
    }

    static Result<void> DescribeSheet(const PlantExportItem& item,
                                      StringBuilder<LineBytes>& text) noexcept {
        const auto line = [&](StringView what) noexcept {
            return text.TryAppendFormat("{}: {} -> {} ({} textures)\n", what, item.graphPath,
                                        item.sheetPath, item.textures);
        };
        switch (item.state) {
        case PlantExportState::Written:
            return line("baked");
        case PlantExportState::Planned:
            return line("would bake");
        case PlantExportState::Unchanged:
            return line("unchanged");
        default:
            return text.TryAppendFormat("not baked: {} -> {}: no mesh that uses it is exported\n",
                                        item.graphPath, item.sheetPath);
        }
    }

    static Result<void> DescribeMesh(StringView what, const PlantExportItem& item,
                                     StringBuilder<LineBytes>& text) noexcept {
        return text.TryAppendFormat("{}: {} -> {} ({} triangles, {} bones, {} attachments, {} "
                                    "capsules, {} bodies)\n",
                                    what, item.graphPath, item.meshPath, item.triangles, item.bones,
                                    item.attachments, item.capsules, item.bodies);
    }

    EditSession& session_;
    const PlantExportArguments& arguments_;
    CommandletOutput& output_;
    Allocator& allocator_;
    Array<AssetId> graphs_;
    Array<PlantExportItem> items_;
};

} // namespace

} // namespace PlantExportCommand_cpp

Result<int32> RunPlantExportCommand(void* context, Span<const StringView> args,
                                    CommandletOutput& output) noexcept {
    using namespace PlantExportCommand_cpp;
    const auto* const command = static_cast<const AssetCommandContext*>(context);
    if (command == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    PlantExportArguments arguments(*command->allocator);
    auto parsed = ParsePlantExportArguments(args, arguments);
    if (!parsed) {
        return Result<int32>::Failure(parsed.Error());
    }

    if (!parsed.Value()) {
        return Write(output, CommandletStream::Error, Usage, UsageError);
    }

    if (arguments.isHelp) {
        return Write(output, CommandletStream::Output, Usage, 0);
    }

    EditSession session(*command);
    auto failure = Result<int32>::Success(Failed);
    if (!OpenSession(output, *command->allocator, PlantExportName, arguments.project,
                     command->engineDirectory, arguments.wait, !arguments.isCheck, session,
                     failure)) {
        return failure;
    }

    ExportCommand run(session, arguments, output);
    return run.Run();
}

} // namespace rocks::commandlet_host
