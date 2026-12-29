// render target 콘솔 명령(Docs/Design/Terrain 17.6절).
#include "TerrainTargetCommands.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainTargetArguments.h"
#include "TerrainTargetRequest.h"
#include "TerrainTargetTransfer.h"

#include <Config/CVarCommand.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

namespace {

constexpr StringView ExportHeightsUsage =
    "Write the terrain heights into a render target: terrain.render_target.export_heights <render "
    "target> [--terrain=<name>] [--layer=<edit layer>] [--red-only]";
constexpr StringView ImportHeightsUsage =
    "Read the terrain heights from a render target: terrain.render_target.import_heights <render "
    "target> [--terrain=<name>] [--layer=<edit layer>] [--red-only]";
constexpr StringView ExportWeightsUsage =
    "Write the weights of a paint layer into a render target: "
    "terrain.render_target.export_weights <render target> --paint=<paint layer> "
    "[--terrain=<name>] [--layer=<edit layer>]";
constexpr StringView ImportWeightsUsage =
    "Read the weights of a paint layer from a render target: "
    "terrain.render_target.import_weights <render target> --paint=<paint layer> "
    "[--terrain=<name>] [--layer=<edit layer>]";

constexpr StringView UsageOf(TerrainTargetOperation operation) noexcept {
    switch (operation) {
    case TerrainTargetOperation::ExportHeights:
        return ExportHeightsUsage;
    case TerrainTargetOperation::ImportHeights:
        return ImportHeightsUsage;
    case TerrainTargetOperation::ExportWeights:
        return ExportWeightsUsage;
    case TerrainTargetOperation::ImportWeights:
        break;
    }

    return ImportWeightsUsage;
}

// 콘솔에 한 줄을 쓴다.
Result<void> Answer(const cvar::CommandContext& context, StringView text) noexcept {
    StringBuilder<> line(context.GetAllocator());
    auto made = line.TryAppendFormat("{}: {}\n", context.Command(), text);
    return made ? context.Write(line.View()) : Move(made);
}

Result<void> AnswerMisuse(const cvar::CommandContext& context, TerrainTargetOperation operation,
                          const TerrainCommandUsage& wrong) noexcept {
    StringBuilder<> line(context.GetAllocator());
    auto made = line.TryAppendFormat("{}: {} ({})\n{}\n", context.Command(), wrong.reason,
                                     wrong.argument, UsageOf(operation));
    return made ? context.Write(line.View()) : Move(made);
}

// 설정 갱신 안에서 돈다. 여기서 World를 보지 않고 요청만 넣는다.
template <TerrainTargetOperation Operation>
Result<void> RunTerrainTargetCommand(cvar::CommandContext& context, StringView line) noexcept {
    Array<String> arguments(TerrainAllocator());
    TerrainTargetRequest request;
    auto wrong = SplitTerrainTargetLine(line, arguments);
    if (wrong && !wrong.Value()) {
        wrong = ReadTerrainTargetRequest(Operation, arguments, request);
    }

    if (!wrong) {
        return Result<void>::Failure(wrong.Error());
    }

    if (wrong.Value()) {
        return AnswerMisuse(context, Operation, *wrong.Value());
    }

    auto* const transfer = context.Target<TerrainTargetTransfer>();
    if (transfer == nullptr) {
        return Answer(context, "the terrain editor is not running");
    }

    // 결과는 끝난 뒤 로그에 남는다.
    return transfer->Start(Move(request))
               ? Answer(context, "started")
               : Answer(context, "another terrain render target command is still running");
}

constinit cvar::ConsoleCommand ExportHeightsCommand =
    cvar::Command<&RunTerrainTargetCommand<TerrainTargetOperation::ExportHeights>>(
        TerrainTargetCommandName(TerrainTargetOperation::ExportHeights))
        .Help(ExportHeightsUsage);

constinit cvar::ConsoleCommand ImportHeightsCommand =
    cvar::Command<&RunTerrainTargetCommand<TerrainTargetOperation::ImportHeights>>(
        TerrainTargetCommandName(TerrainTargetOperation::ImportHeights))
        .Help(ImportHeightsUsage);

constinit cvar::ConsoleCommand ExportWeightsCommand =
    cvar::Command<&RunTerrainTargetCommand<TerrainTargetOperation::ExportWeights>>(
        TerrainTargetCommandName(TerrainTargetOperation::ExportWeights))
        .Help(ExportWeightsUsage);

constinit cvar::ConsoleCommand ImportWeightsCommand =
    cvar::Command<&RunTerrainTargetCommand<TerrainTargetOperation::ImportWeights>>(
        TerrainTargetCommandName(TerrainTargetOperation::ImportWeights))
        .Help(ImportWeightsUsage);

const cvar::ConsoleCommand* const TargetCommands[] = {&ExportHeightsCommand, &ImportHeightsCommand,
                                                      &ExportWeightsCommand, &ImportWeightsCommand};

} // namespace

Result<void> RegisterTerrainTargetCommands(config::ConfigContext& context) noexcept {
    // Renderer와 Terrain 모듈도 같은 이름 공간을 쓴다.
    if (auto region = context.RegisterConsoleRegion("terrain");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(ExportHeightsCommand, ImportHeightsCommand, ExportWeightsCommand,
                            ImportWeightsCommand);
}

Result<void> BindTerrainTargetCommands(config::ConfigContext& context,
                                       TerrainTargetTransfer& transfer) noexcept {
    for (const cvar::ConsoleCommand* const command : TargetCommands) {
        if (auto bound = context.BindCommand(*command, transfer); !bound) {
            UnbindTerrainTargetCommands(context, transfer);
            return bound;
        }
    }

    return Result<void>::Success();
}

void UnbindTerrainTargetCommands(config::ConfigContext& context,
                                 TerrainTargetTransfer& transfer) noexcept {
    for (const cvar::ConsoleCommand* const command : TargetCommands) {
        // 묶지 못한 명령이면 그대로 지나간다.
        (void)context.UnbindCommand(*command, transfer);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
