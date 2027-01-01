#include "VolumeLightmapReport.h"

#include <AssetRuntime/AssetManager.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelLoader.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>

namespace sandbox {

using namespace rocks;

namespace VolumeLightmapReport_cpp {

namespace {

constexpr LogCategory LogVolumeLightmap{"Sandbox.VolumeLightmap"};

constexpr StringView LinePrefix = "[Sandbox.VolumeLightmap] Captured volume lightmap: ";

// text의 앞에 있는 name과 십진수를 읽고 그 뒤로 옮긴다.
bool TakeNumber(StringView& text, StringView name, uint32& value) noexcept {
    if (!text.StartsWith(name, StringComparison::CaseSensitive)) {
        return false;
    }

    constexpr uint64 Limit = NumericLimits<uint32>::Max();
    uint64 number = 0;
    usize index = name.ByteCount();
    const usize first = index;
    for (; index < text.ByteCount() && text.Data()[index] >= '0' && text.Data()[index] <= '9';
         ++index) {
        number = number * 10 + static_cast<uint64>(text.Data()[index] - '0');
        if (number > Limit) {
            return false;
        }
    }

    value = static_cast<uint32>(number);
    text = text.SliceBytes(index, text.ByteCount() - index);
    return index != first;
}

} // namespace

} // namespace VolumeLightmapReport_cpp

Result<void> CountStreamedBricks(World& world, VolumeLightmapReport& report) noexcept {
    report.cells = 0;
    report.brickCells = 0;
    report.loadedCellBricks = 0;
    if (const auto* registry = world.GetSubsystem<LevelLightingRegistry>()) {
        registry->ForEachVolume([&](const VolumeLightmapFound& found) noexcept {
            if (found.isCell) {
                report.loadedCellBricks +=
                    static_cast<uint32>(found.entry->data.subLevelBrickPositions.Size());
            }
        });
    }

    auto* loader = world.GetSubsystem<LevelLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        return Result<void>::Success();
    }

    // 에셋이 아닌 레벨(코드로 채운 맵)에는 쿠킹한 셀이 없다.
    auto map = world.GetLevelAsset(world.MainLevel());
    if (!map || map.Value() == AssetId{}) {
        return Result<void>::Success();
    }

    AssetManager& manager = *loader->Manager();
    auto lease = manager.AcquireResidentLease(map.Value());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto read = Result<void>::Success();
    auto opened = manager.With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager.Registry();
        auto asset = registry.Resolve<LevelAsset>(registry.OwnerAccess(), object);
        if (!asset) {
            read = Result<void>::Failure(asset.Error());
            return;
        }

        auto level = asset.Value().Get();
        if (!level) {
            read = Result<void>::Failure(level.Error());
            return;
        }

        for (const StreamingCellRow& cell : level.Value()->streamingCells.cells) {
            ++report.cells;
            report.brickCells += cell.lightingVolume == StreamingCellRow::NoBulk ? 0u : 1u;
        }
    });
    return opened ? Move(read) : Result<void>::Failure(opened.Error());
}

void LogVolumeLightmapReport(const VolumeLightmapReport& report) noexcept {
    using namespace VolumeLightmapReport_cpp;
    Log::Info(LogVolumeLightmap,
              "Captured volume lightmap: {Cells} cells, {BrickCells} with bricks, "
              "{LoadedCellBricks} loaded cell bricks, {Bricks} bricks, {CellParts} cell parts",
              report.cells, report.brickCells, report.loadedCellBricks, report.bricks,
              report.cellParts);
}

bool FindVolumeLightmapReport(StringView log, VolumeLightmapReport& report) noexcept {
    using namespace VolumeLightmapReport_cpp;
    const usize start = log.Find(LinePrefix, StringComparison::CaseSensitive);
    if (start == StringView::NotFound) {
        return false;
    }

    const usize offset = start + LinePrefix.ByteCount();
    StringView text = log.SliceBytes(offset, log.ByteCount() - offset);
    VolumeLightmapReport read;
    if (!TakeNumber(text, "", read.cells) || !TakeNumber(text, " cells, ", read.brickCells) ||
        !TakeNumber(text, " with bricks, ", read.loadedCellBricks) ||
        !TakeNumber(text, " loaded cell bricks, ", read.bricks) ||
        !TakeNumber(text, " bricks, ", read.cellParts) ||
        !text.StartsWith(" cell parts", StringComparison::CaseSensitive)) {
        return false;
    }

    report = read;
    return true;
}

} // namespace sandbox
