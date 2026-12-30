// terrain-export 명령(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainTransferCommands.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainExport.h"
#include "../Import/TerrainExportFiles.h"
#include "../Import/TerrainExportPath.h"
#include "../Import/TerrainExportProblem.h"
#include "../Import/TerrainExportRequest.h"
#include "../Import/TerrainFileWriter.h"
#include "../Mode/TerrainEditText.h"
#include "TerrainCommandReport.h"
#include "TerrainCommandTarget.h"
#include "TerrainExportOptions.h"

#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <EditorFramework/Shell/ShellCommandletLevel.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Platform/File.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/World/TerrainExportTiles.h>
#include <TerrainTools/World/TerrainRegionGrid.h>
#include <World/World.h>

namespace rocks {

namespace {

// options의 파일들을 files에 담는다. 쓸 수 없으면 까닭을 쓰고 실패 코드를 돌려준다.
Result<int32> ListExportFiles(const TerrainCommandReport& report,
                              const TerrainExportOptions& options,
                              const TerrainFileFormatRegistry& formats,
                              TerrainExportFiles& files) noexcept {
    String base(TerrainAllocator());
    const auto nameOf = [&](StringView file) noexcept {
        return options.isPerRegion ? TerrainExportTiles::RemovePosition(file, base)
                                   : base.TryAssign(file);
    };
    auto listed = Result<void>::Success();
    if (!options.file.IsEmpty()) {
        listed = nameOf(options.file);
        if (listed) {
            listed = files.AddHeights(base.View(), formats);
        }
    }

    for (usize index = 0; listed && index < options.weights.Size(); ++index) {
        listed = nameOf(options.weights[index].value);
        if (listed) {
            listed = files.AddWeights(base.View(), formats);
        }
    }

    const auto problem =
        listed ? CheckTerrainExport(files) : Result<TerrainExportProblem>::Failure(listed.Error());
    if (!problem) {
        return Result<int32>::Failure(problem.Error());
    }

    return problem.Value() == TerrainExportProblem::None
               ? Result<int32>::Success(TerrainCommandReport::Success)
               : report.FailedText(TerrainExportProblemText(problem.Value()));
}

// 고른 지형에서 정해지는 것을 request에 담는다: 칠 layer(options.weights의 차례)와 region 격자.
Result<int32> ChooseExportValues(const TerrainCommandReport& report,
                                 const TerrainExportOptions& options, TerrainCommandTarget& target,
                                 TerrainExportRequest& request) noexcept {
    request.usesLayer = !options.isMerged;
    request.flipY = options.flipY;
    if (options.isPerRegion) {
        const Optional<int32> size = target.Tool().RegionGridSize();
        request.grid = TerrainRegionGrid{size ? *size : 0};
        if (!request.grid.HasRegions()) {
            return report.Failed("the terrain '{}' has no regions, export it without --per-region",
                                 target.TerrainName());
        }
    }

    for (const TerrainCommandPair& weight : options.weights) {
        AssetId layer;
        auto found = target.FindPaintLayer(report, weight.key, layer);
        if (!found || found.Value() != TerrainCommandReport::Success) {
            return found;
        }

        if (auto kept = request.layers.TryPushBack(layer); !kept) {
            return Result<int32>::Failure(kept.Error());
        }
    }

    return Result<int32>::Success(TerrainCommandReport::Success);
}

// request를 쓰고 결과를 알린다.
Result<int32> WriteExportFiles(const TerrainCommandReport& report,
                               const TerrainExportOptions& options, TerrainCommandTarget& target,
                               const TerrainExportRequest& request) noexcept {
    TerrainFileWriter writer(platform::PhysicalFileSystem());
    const auto started = StartTerrainExport(target.Tool(), request, writer);
    if (!started) {
        return report.Failed("the terrain '{}' could not be exported ({})", target.TerrainName(),
                             ErrorCodeName(started.Error()));
    }

    const IntVec2 size = started.Value();
    (void)writer.Finish();
    const TerrainFileReport& written = writer.Report();
    if (written.outcome != TerrainFileOutcome::Success) {
        const Text text = writer.Count() > 1
                              ? TerrainFileReasonText(TerrainFileDisplayName(writer.Path()),
                                                      written.message.Clone())
                              : written.message.Clone();
        if (written.IsError()) {
            return report.FailedText(text);
        }

        if (auto noted = report.NoteText(text); !noted) {
            return Result<int32>::Failure(noted.Error());
        }
    }

    constexpr usize NameBytes = 256;
    StringBuilder<NameBytes> names(TerrainAllocator());
    names.Append(writer.Path());
    if (writer.Count() > 1) {
        names.AppendFormat(" and {} more", writer.Count() - 1);
    }

    if (auto made = names.Status(); !made) {
        return Result<int32>::Failure(made.Error());
    }

    return options.isMerged
               ? report.Done("wrote the merged values of '{}' ({} x {}) to {}",
                             target.TerrainName(), size.x, size.y, names.View())
               : report.Done("wrote the layer '{}' of '{}' ({} x {}) to {}", target.LayerName(),
                             target.TerrainName(), size.x, size.y, names.View());
}

} // namespace

Result<int32> RunTerrainExportCommand(TerrainEditorWorldService& service,
                                      editor::ShellCommandletContext& context,
                                      Span<const StringView> args) noexcept {
    const TerrainCommandReport report(context, TerrainExportCommandName);
    TerrainExportOptions options;
    const auto wrong = TerrainExportOptions::Read(args, options);
    if (!wrong) {
        return Result<int32>::Failure(wrong.Error());
    }

    if (wrong.Value()) {
        return report.Misused(*wrong.Value(), TerrainExportOptions::Usage);
    }

    // 레벨을 여는 것보다 싸다. 쓸 수 없는 파일이면 바로 끝낸다.
    TerrainExportRequest request;
    if (auto listed = ListExportFiles(report, options, service.FileFormats(), request.files);
        !listed || listed.Value() != TerrainCommandReport::Success) {
        return listed;
    }

    auto opened = OpenCommandletLevel(context, report.Command(), options.level);
    if (!opened) {
        return Result<int32>::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Result<int32>::Success(TerrainCommandReport::Failure);
    }

    TerrainCommandTarget target(*context.levels.GetWorld(), service,
                                context.levels.Document()->History());
    auto chosen = target.Choose(report, options.terrain, options.layer);
    if (!chosen || chosen.Value() != TerrainCommandReport::Success) {
        return chosen;
    }

    if (auto ready = ChooseExportValues(report, options, target, request);
        !ready || ready.Value() != TerrainCommandReport::Success) {
        return ready;
    }

    return WriteExportFiles(report, options, target, request);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
