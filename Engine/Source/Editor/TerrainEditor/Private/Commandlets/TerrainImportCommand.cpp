// terrain-import 명령(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainTransferCommands.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainFileTransfer.h"
#include "../Import/TerrainImportReach.h"
#include "../Mode/TerrainEditText.h"
#include "../Mode/TerrainLayerBlock.h"
#include "TerrainCommandFiles.h"
#include "TerrainCommandImport.h"
#include "TerrainCommandReport.h"
#include "TerrainCommandTarget.h"
#include "TerrainImportOptions.h"

#include <Core/Error.h>
#include <Core/Math/Rect.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <EditorFramework/Shell/ShellCommandletLevel.h>
#include <Localization/Text.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainImportPlacement.h>
#include <World/World.h>

namespace rocks {

namespace {

// 열린 레벨의 target에 넣고 저장한다. files는 연 파일들이다.
Result<int32> ImportIntoLevel(const TerrainCommandReport& report,
                              editor::ShellCommandletContext& context, TerrainCommandTarget& target,
                              const TerrainImportOptions& options,
                              TerrainCommandImport& files) noexcept {
    TerrainToolTarget& tool = target.Tool();
    if (const TerrainEditBlock block = TerrainLayerBlock(tool); block != TerrainEditBlock::None) {
        return report.FailedText(TerrainEditBlockText(block));
    }

    const Optional<TerrainBrushSpace> space =
        TerrainBrushSpace::Of(*tool.Subsystem(), tool.TerrainGuid());
    if (!space) {
        return report.Failed("the terrain '{}' has no component", target.TerrainName());
    }

    const TerrainFileSize terrain{.width = space->extent.max.x - space->extent.min.x,
                                  .height = space->extent.max.y - space->extent.min.y};
    if (auto read = files.Read(report, terrain);
        !read || read.Value() != TerrainCommandReport::Success) {
        return read;
    }

    String names(TerrainAllocator());
    if (auto listed = ListTerrainCommandFiles(options.file, options.weights.View(), names);
        !listed) {
        return Result<int32>::Failure(listed.Error());
    }

    // 인자의 자리는 편집기의 도구처럼 지형의 최소 모서리에서 센다.
    TerrainImportPlacement placement = options.placement;
    placement.position = space->extent.min + placement.position;
    if (!ReachesTerrain(*space, placement, files.Size())) {
        return report.FailedText(TerrainImportOutsideText());
    }

    const Result<IntRect> changed =
        ApplyTerrainImport(tool, files.Heights(), files.Weights(), placement);
    if (!changed) {
        return report.Failed("the files could not be imported ({}); the level was not saved",
                             ErrorCodeName(changed.Error()));
    }

    if (tool.Subsystem()->HasMergeRequests(tool.TerrainGuid())) {
        return report.Failed("the edit layers could not be merged; the level was not saved");
    }

    const TerrainFileSize& file = files.Size();
    if (changed.Value().IsEmpty()) {
        return report.Done("the layer '{}' of '{}' ({} x {}) already has the values of {} ({} x "
                           "{}); the level was not saved",
                           target.LayerName(), target.TerrainName(), terrain.width, terrain.height,
                           names.View(), file.width, file.height);
    }

    auto saved = editor::SaveCommandletLevel(context, report.Command(), options.level);
    if (!saved) {
        return Result<int32>::Failure(saved.Error());
    }

    if (!saved.Value()) {
        return Result<int32>::Success(TerrainCommandReport::Failure);
    }

    return report.Done("imported {} ({} x {}) into the layer '{}' of '{}' ({} x {}) and saved {}",
                       names.View(), file.width, file.height, target.LayerName(),
                       target.TerrainName(), terrain.width, terrain.height, options.level);
}

} // namespace

Result<int32> RunTerrainImportCommand(TerrainEditorWorldService& service,
                                      editor::ShellCommandletContext& context,
                                      Span<const StringView> args) noexcept {
    const TerrainCommandReport report(context, TerrainImportCommandName);
    TerrainImportOptions options;
    const auto wrong = TerrainImportOptions::Read(args, options);
    if (!wrong) {
        return Result<int32>::Failure(wrong.Error());
    }

    if (wrong.Value()) {
        return report.Misused(*wrong.Value(), TerrainImportOptions::Usage);
    }

    // 레벨을 여는 것보다 싸다. 틀린 파일이면 바로 끝낸다.
    TerrainCommandImport files;
    if (auto read = files.Open(report, options, service.FileFormats());
        !read || read.Value() != TerrainCommandReport::Success) {
        return read;
    }

    auto opened = OpenCommandletLevel(context, report.Command(), options.level);
    if (!opened) {
        return Result<int32>::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Result<int32>::Success(TerrainCommandReport::Failure);
    }

    if (context.levels.IsReadOnly()) {
        return report.Failed("the level {} is read-only", options.level);
    }

    TerrainCommandTarget target(*context.levels.GetWorld(), service,
                                context.levels.Document()->History());
    auto chosen = target.Choose(report, options.terrain, options.layer);
    if (chosen && chosen.Value() == TerrainCommandReport::Success) {
        chosen = files.ChooseLayers(report, options, target);
    }

    return chosen && chosen.Value() == TerrainCommandReport::Success
               ? ImportIntoLevel(report, context, target, options, files)
               : Move(chosen);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
