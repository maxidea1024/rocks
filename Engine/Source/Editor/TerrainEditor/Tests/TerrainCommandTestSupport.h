#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <Object/AssetId.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainSampleFile.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainWeightExport.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "../../EditorFramework/Tests/ShellCommandletTestSupport.h"
#include "../Private/Commandlets/TerrainCommandUsage.h"
#include "../Private/Commandlets/TerrainTransferCommands.h"
#include "TerrainEditorServiceTestSupport.h"
#include "TerrainImportTestFolder.h"

// 저장한 레벨에 지형 명령을 부르는 장면이다(Docs/Design/Terrain 8.9.8절 명령줄).
namespace rocks::test::terrain_editor::command_support {

using namespace service_support;
using editor::ShellCommandletContext;
using editor_level_session_test::MainLevelPath;
using import_support::ImportTestFolder;
using shell_commandlet_test::CommandletCapture;

inline constexpr StringView CommandLevel("--level=/Game/Maps/Main");
inline constexpr StringView CommandLabel("Alps");
inline constexpr StringView CommandOtherLabel("Andes");
inline constexpr int32 CommandDone = 0;
inline constexpr int32 CommandFailed = 1;
inline constexpr int32 CommandMisused = 2;
inline constexpr uint16 CommandHeight = 41000;
inline constexpr usize CommandArgumentBytes = 320;

// 지형이 있는 레벨을 저장하고 닫은 프로젝트다. 명령은 그 레벨을 연다.
struct CommandScene : ServiceTerrainScene {
    explicit CommandScene(AssetEnv& env) noexcept
        : ServiceTerrainScene(env), capture(env.allocator) {
    }

    bool StartEmpty(AssetEnv& env) noexcept {
        return folder.created && Start(env, false) && Register() && OpenLevel();
    }

    bool StartSaved(AssetEnv& env) noexcept {
        return StartEmpty(env) && SpawnTerrain(false) && Label(spawned.owner, CommandLabel) &&
               SaveAndClose();
    }

    // 최소 모서리가 (0, 0)이 아닌 지형이다: 왼쪽 위에 component를 더한다.
    bool StartSavedBeforeOrigin(AssetEnv& env) noexcept {
        if (!StartEmpty(env) || !SpawnTerrain(false) || !Label(spawned.owner, CommandLabel)) {
            return false;
        }

        {
            auto unrecorded = History().BeginUnrecorded();
            TerrainDiscardChangeSink sink;
            Array<ObjectHandle> added(level.allocator);
            const IntVec2 keys[] = {IntVec2(-1, 0), IntVec2(-1, -1), IntVec2(0, -1)};
            if (!unrecorded ||
                !AddTerrainComponents(GetWorld(), OpsTerrainGuid(), keys, sink, added)) {
                return false;
            }
        }

        return SaveAndClose();
    }

    bool Label(ObjectHandle terrain, StringView label) noexcept {
        auto set = GetWorld().With<TerrainProxy>(
            terrain, [label](TerrainProxy& proxy) noexcept { return proxy.SetLabel(label); });
        return set.IsOk();
    }

    bool SaveAndClose() noexcept {
        return level.SaveSettled() && level.levels->Close(true).IsOk();
    }

    // 명령을 부르고 종료 코드를 돌려준다. 레벨은 셸처럼 버리고 닫는다.
    template <typename... Args>
    int32 Import(const Args&... args) noexcept {
        const StringView given[] = {args...};
        return Run(&RunTerrainImportCommand, Span<const StringView>(given));
    }

    template <typename... Args>
    int32 Export(const Args&... args) noexcept {
        const StringView given[] = {args...};
        return Run(&RunTerrainExportCommand, Span<const StringView>(given));
    }

    int32 Run(Result<int32> (*command)(TerrainEditorWorldService&, ShellCommandletContext&,
                                       Span<const StringView>) noexcept,
              Span<const StringView> args) noexcept {
        capture.Clear();
        ShellCommandletContext context{.allocator = level.allocator,
                                       .assets = level.base.session,
                                       .levels = *level.levels,
                                       .worldServices = services,
                                       .output = capture.output};
        const auto ran = command(service, context, args);
        CHECK(ran);
        CHECK(!level.levels->IsOpen() || level.levels->Close(true));
        return ran ? ran.Value() : -1;
    }

    // "--file=<시험 폴더>/<name>"이다. 다음 호출까지 유효하다.
    StringView File(StringView name) noexcept {
        FixedStringBuilder builder{Span<char>(fileArgument)};
        (void)builder.TryAppendFormat("--file={}", folder.Path(name));
        return StringView(fileArgument, builder.ByteCount());
    }

    TerrainHeightImage ReadFile(StringView name) noexcept {
        const StringView path = folder.Path(name);
        TerrainHeightFile file;
        TerrainHeightImage image;
        TerrainFileReport report = file.Open(ImportTestFolder::Files(), path,
                                             service.FileFormats().FindHeight(path), false);
        CHECK(!report.IsError());
        if (!report.IsError()) {
            image.size = file.Sizes()[0];
            CHECK(!file.Read(ImportTestFolder::Files(), 0, image.values).IsError());
        }

        return image;
    }

    // 저장된 레벨을 다시 열어 읽은 layer의 높이다. 레벨은 닫는다.
    TerrainHeightImage SavedHeights(usize layer) noexcept {
        TerrainHeightImage image;
        CHECK(OpenLevel());
        CHECK(ReadTerrainLayerHeights(GetWorld(), OpsTerrainGuid(), OpsLayerGuid(layer), image));
        CHECK(level.levels->Close(true));
        return image;
    }

    TerrainWeightImage ReadWeightFile(StringView name) noexcept {
        const StringView path = folder.Path(name);
        TerrainWeightFile file;
        TerrainWeightImage image;
        TerrainFileReport report = file.Open(ImportTestFolder::Files(), path,
                                             service.FileFormats().FindWeight(path), false);
        CHECK(!report.IsError());
        if (!report.IsError()) {
            image.size = file.Sizes()[0];
            CHECK(!file.Read(ImportTestFolder::Files(), 0, image.values).IsError());
        }

        return image;
    }

    // 저장된 레벨을 다시 열어 읽은 첫 edit layer의 weight다. 레벨은 닫는다.
    TerrainWeightImage SavedWeights(const AssetId& layerInfo) noexcept {
        TerrainWeightImage image;
        CHECK(OpenLevel());
        CHECK(ReadTerrainLayerWeights(GetWorld(), OpsTerrainGuid(), OpsLayerGuid(OpsBase),
                                      layerInfo, image));
        CHECK(level.levels->Close(true));
        return image;
    }

    bool Said(StringView text) const noexcept {
        return capture.err.View().Contains(text, StringComparison::CaseSensitive);
    }

    ImportTestFolder folder;
    CommandletCapture capture;
    char fileArgument[CommandArgumentBytes]{};
};

inline bool IsAll(const TerrainHeightImage& image, uint16 height) noexcept {
    for (const uint16 value : image.values) {
        if (value != height) {
            return false;
        }
    }

    return image.IsValid();
}

template <typename Options, typename... Args>
Optional<TerrainCommandUsage> ReadOptions(Options& out, const Args&... args) noexcept {
    const StringView given[] = {args...};
    const auto wrong = Options::Read(Span<const StringView>(given), out);
    CHECK(wrong);
    return wrong ? wrong.Value() : Optional<TerrainCommandUsage>();
}

template <typename Options, typename... Args>
bool IsWrong(StringView argument, const Args&... args) noexcept {
    Options options;
    const auto wrong = ReadOptions(options, args...);
    return wrong && wrong->argument == argument && !wrong->reason.IsEmpty();
}

} // namespace rocks::test::terrain_editor::command_support

#endif // ROCKS_WITH_EDITOR_DATA
