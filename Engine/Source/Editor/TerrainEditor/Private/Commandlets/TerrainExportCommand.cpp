// terrain-export 명령(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainTransferCommands.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainExportPath.h"
#include "../Import/TerrainHeightTransfer.h"
#include "../Mode/TerrainEditText.h"
#include "TerrainCommandReport.h"
#include "TerrainCommandTarget.h"
#include "TerrainExportOptions.h"

#include <Core/Error.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <EditorFramework/Shell/ShellCommandletLevel.h>
#include <Localization/Text.h>
#include <Platform/File.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainHeightFile.h>
#include <TerrainTools/Files/TerrainHeightImage.h>
#include <World/World.h>

namespace rocks {

Result<int32> RunTerrainExportCommand(TerrainEditorWorldService& service,
                                      editor::ShellCommandletContext& context,
                                      Span<const StringView> args) noexcept {
    const TerrainCommandReport report(context, TerrainExportCommandName);
    TerrainExportOptions options;
    if (const auto wrong = TerrainExportOptions::Read(args, options)) {
        return report.Misused(*wrong, TerrainExportOptions::Usage);
    }

    String path(TerrainAllocator());
    if (auto made = MakeTerrainExportPath(options.file, path); !made) {
        return Result<int32>::Failure(made.Error());
    }

    const TerrainHeightFormatRef format = service.FileFormats().FindHeight(path.View());
    if (!format || !format->CanWrite()) {
        return report.FailedText(TerrainExportFormatText());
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

    TerrainHeightImage image;
    if (auto read = ReadTerrainExportHeights(target.Tool(), !options.isMerged, image); !read) {
        return report.Failed("the heights of '{}' could not be read ({})", target.TerrainName(),
                             ErrorCodeName(read.Error()));
    }

    const TerrainFileReport written =
        TerrainHeightFile::Write(platform::PhysicalFileSystem(), path.View(), format, image);
    if (written.IsError()) {
        return report.FailedText(written.message);
    }

    if (written.outcome == TerrainFileOutcome::Warning) {
        if (auto noted = report.NoteText(written.message); !noted) {
            return Result<int32>::Failure(noted.Error());
        }
    }

    return options.isMerged
               ? report.Done("wrote the merged heights of '{}' ({} x {}) to {}",
                             target.TerrainName(), image.size.width, image.size.height, path.View())
               : report.Done("wrote the layer '{}' of '{}' ({} x {}) to {}", target.LayerName(),
                             target.TerrainName(), image.size.width, image.size.height,
                             path.View());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
