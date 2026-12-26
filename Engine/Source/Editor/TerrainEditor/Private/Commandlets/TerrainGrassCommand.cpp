// terrain-grass 명령(Docs/Design/Terrain 6.8.2절 "명령 terrain-grass").
#include "TerrainGrassCommand.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Grass/TerrainGrassReport.h"
#include "../Mode/TerrainEditChoice.h"
#include "TerrainCommandReport.h"
#include "TerrainGrassOptions.h"

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <EditorFramework/Shell/ShellCommandletLevel.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/Grass/TerrainGrassBuilder.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <World/World.h>

namespace rocks {

namespace {

// 만들지 못한 component를 지형의 이름과 함께 쓴다.
Result<void> ListOutdatedGrass(const TerrainCommandReport& report, World& world,
                               Span<const TerrainGrassOutdated> outdated) noexcept {
    Array<TerrainEditChoice> terrains(TerrainAllocator());
    if (auto collected = CollectTerrainChoices(world, terrains); !collected) {
        return collected;
    }

    for (usize index = 0; index < outdated.Size(); ++index) {
        if (index == MaxGrassReportLines) {
            return report.Line(CommandletStream::Error, "... and {} more", outdated.Size() - index);
        }

        const TerrainGrassOutdated& entry = outdated[index];
        StringView label;
        for (const TerrainEditChoice& terrain : terrains) {
            if (terrain.terrainGuid == entry.terrain) {
                label = terrain.label.View();
            }
        }

        if (auto printed =
                report.Line(CommandletStream::Error, "component ({}, {}) of '{}': {}", entry.cell.x,
                            entry.cell.y, label, TerrainGrassOutdatedText(entry.reason));
            !printed) {
            return printed;
        }
    }

    return Result<void>::Success();
}

// 새 map을 저장한 뒤 남은 것을 알린다.
Result<int32> ReportUnbuiltGrass(const TerrainCommandReport& report, World& world,
                                 const TerrainGrassBuilder& builder, StringView level,
                                 Span<const TerrainGrassOutdated> outdated) noexcept {
    if (!builder.CanRender()) {
        return report.Failed(
            "this process has no renderer that can draw grass maps; {} grass maps of {} were not "
            "built",
            outdated.Size(), level);
    }

    if (auto listed = ListOutdatedGrass(report, world, outdated); !listed) {
        return Result<int32>::Failure(listed.Error());
    }

    return report.Failed("{} grass maps of {} could not be built", outdated.Size(), level);
}

} // namespace

Result<int32> RunTerrainGrassCommand(TerrainEditorWorldService& service,
                                     editor::ShellCommandletContext& context,
                                     Span<const StringView> args) noexcept {
    const TerrainCommandReport report(context, TerrainGrassCommandName);
    TerrainGrassOptions options;
    const auto wrong = TerrainGrassOptions::Read(args, options);
    if (!wrong) {
        return Result<int32>::Failure(wrong.Error());
    }

    if (wrong.Value()) {
        return report.Misused(*wrong.Value(), TerrainGrassOptions::Usage);
    }

    auto opened = editor::OpenCommandletLevel(context, report.Command(), options.level);
    if (!opened) {
        return Result<int32>::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Result<int32>::Success(TerrainCommandReport::Failure);
    }

    if (context.levels.IsReadOnly()) {
        return report.Failed("the level {} is read-only", options.level);
    }

    World& world = *context.levels.GetWorld();
    TerrainGrassBuilder* builder = service.FindGrassBuilder(world);
    if (builder == nullptr) {
        return report.Failed("the level {} has no terrain service", options.level);
    }

    if (options.isRebuild) {
        builder->RebuildAll();
    }

    const TerrainGrassBuildSummary summary = service.BuildGrassMaps(world);
    if (summary.isUnknown) {
        return report.Failed("the terrains of {} could not be checked, see the log", options.level);
    }

    Array<TerrainGrassOutdated> outdated(TerrainAllocator());
    if (auto collected = builder->CollectOutdated(outdated); !collected) {
        return Result<int32>::Failure(collected.Error());
    }

    // 레벨을 열 때 맞춘 것(충돌, 남은 병합)도 저장한다. 그림은 맞고 충돌만 낡은 레벨을 쿠킹할 수
    // 있게 한다.
    usize updated = summary.unsaved;
    const bool isSaving = summary.unsaved != 0 || context.levels.IsDirty();
    if (isSaving) {
        const usize left = outdated.Size();
        auto saved = editor::SaveCommandletLevel(context, report.Command(), options.level);
        if (!saved) {
            return Result<int32>::Failure(saved.Error());
        }

        if (!saved.Value()) {
            return Result<int32>::Success(TerrainCommandReport::Failure);
        }

        // 저장은 남은 것을 다시 시도한다. 그때 만든 것도 만든 수에 넣는다.
        if (auto collected = builder->CollectOutdated(outdated); !collected) {
            return Result<int32>::Failure(collected.Error());
        }

        updated += left > outdated.Size() ? left - outdated.Size() : 0;
    }

    constexpr StringView Updated = "updated {} grass maps of {} and saved it";
    if (!outdated.IsEmpty()) {
        if (updated != 0) {
            auto printed = report.Line(CommandletStream::Output, Updated, updated, options.level);
            if (!printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        return ReportUnbuiltGrass(report, world, *builder, options.level, outdated.View());
    }

    if (updated != 0) {
        return report.Done(Updated, updated, options.level);
    }

    return isSaving ? report.Done("finished the terrain updates of {} and saved it", options.level)
                    : report.Done("the grass maps of {} are up to date; the level was not saved",
                                  options.level);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
