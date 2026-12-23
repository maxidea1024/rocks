// terrain-export 명령(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainTransferCommands.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainExportFiles.h"
#include "../Import/TerrainExportPath.h"
#include "../Import/TerrainExportProblem.h"
#include "../Import/TerrainFileTransfer.h"
#include "../Import/TerrainFileWriter.h"
#include "../Mode/TerrainEditText.h"
#include "TerrainCommandReport.h"
#include "TerrainCommandTarget.h"
#include "TerrainExportOptions.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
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
#include <TerrainTools/Files/TerrainFileSize.h>
#include <World/World.h>

namespace rocks {

namespace {

// options의 파일들을 files에 담는다. 쓸 수 없으면 까닭을 쓰고 실패 코드를 돌려준다.
Result<int32> ListExportFiles(const TerrainCommandReport& report,
                              const TerrainExportOptions& options,
                              const TerrainFileFormatRegistry& formats,
                              TerrainExportFiles& files) noexcept {
    auto listed =
        options.file.IsEmpty() ? Result<void>::Success() : files.AddHeights(options.file, formats);
    for (usize index = 0; listed && index < options.weights.Size(); ++index) {
        listed = files.AddWeights(options.weights[index].value, formats);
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

// 고른 지형의 값을 files에 읽는다. files.weights는 options.weights와 차례가 같다.
Result<int32> ReadExportFiles(const TerrainCommandReport& report,
                              const TerrainExportOptions& options, TerrainCommandTarget& target,
                              TerrainExportFiles& files) noexcept {
    const bool usesLayer = !options.isMerged;
    const auto fail = [&](ErrorCode error) noexcept {
        return report.Failed("the values of '{}' could not be read ({})", target.TerrainName(),
                             ErrorCodeName(error));
    };
    // 이름부터 본다. 큰 값을 읽기 전에 끝낸다.
    Array<AssetId> layers(TerrainAllocator());
    for (const TerrainCommandPair& weight : options.weights) {
        AssetId layer;
        auto found = target.FindPaintLayer(report, weight.key, layer);
        if (!found || found.Value() != TerrainCommandReport::Success) {
            return found;
        }

        if (auto kept = layers.TryPushBack(layer); !kept) {
            return Result<int32>::Failure(kept.Error());
        }
    }

    for (TerrainSampleExport<uint16>& file : files.heights) {
        if (auto read = ReadTerrainExportHeights(target.Tool(), usesLayer, file.image); !read) {
            return fail(read.Error());
        }
    }

    for (usize index = 0; index < files.weights.Size(); ++index) {
        if (auto read = ReadTerrainExportWeights(target.Tool(), usesLayer, layers[index],
                                                 files.weights[index].image);
            !read) {
            return fail(read.Error());
        }
    }

    return Result<int32>::Success(TerrainCommandReport::Success);
}

// files를 쓰고 결과를 알린다.
Result<int32> WriteExportFiles(const TerrainCommandReport& report,
                               const TerrainExportOptions& options,
                               const TerrainCommandTarget& target,
                               TerrainExportFiles&& files) noexcept {
    const TerrainFileSize size =
        files.heights.IsEmpty() ? files.weights[0].image.size : files.heights[0].image.size;
    TerrainFileWriter writer(platform::PhysicalFileSystem());
    if (auto started = writer.Start(Move(files)); !started) {
        return Result<int32>::Failure(started.Error());
    }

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
                             target.TerrainName(), size.width, size.height, names.View())
               : report.Done("wrote the layer '{}' of '{}' ({} x {}) to {}", target.LayerName(),
                             target.TerrainName(), size.width, size.height, names.View());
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
    TerrainExportFiles files;
    if (auto listed = ListExportFiles(report, options, service.FileFormats(), files);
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

    if (auto read = ReadExportFiles(report, options, target, files);
        !read || read.Value() != TerrainCommandReport::Success) {
        return read;
    }

    return WriteExportFiles(report, options, target, Move(files));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
