#include <Renderer/SubsurfaceProfileAtlasCache.h>

#include <Core/Diagnostics/Log.h>
#include <Renderer/RenderSubsurfaceProfileTable.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

SubsurfaceProfileAtlasCache::SubsurfaceProfileAtlasCache(Allocator& allocator) noexcept
    : allocator_(&allocator), values_(allocator) {
}

Result<void> SubsurfaceProfileAtlasCache::Update(RenderSubsurfaceProfileTable& table,
                                                 SubsurfaceSamplingChannel channel,
                                                 SubsurfaceAtlasEncoding encoding) noexcept {
    const uint32 rows = table.RowCount();
    if (rows == 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const uint32 height = rows > SubsurfaceAtlasMinRowCount ? rows : SubsurfaceAtlasMinRowCount;
    const auto buildRow = [&](Span<uint16> values, uint32 row) noexcept {
        // 크기가 맞으므로 실패하지 않는다. 자른 값은 UE와 다른 화면이므로 행마다 알린다(행을 다시
        // 계산할 때만 — profile이 바뀌거나 전체를 다시 만들 때).
        auto built = BuildSubsurfaceProfileRow(
            table.RowSettings(row), channel, encoding,
            values.Slice(static_cast<usize>(row) * SubsurfaceAtlasRowValues,
                         SubsurfaceAtlasRowValues));
        if (built && built.Value() != 0) {
            Log::Warning(
                LogRenderer,
                "Subsurface profile atlas row {Row} clamped {Count} values outside [0, 1] "
                "(a large mean free path times world unit scale saturates the kernel radius)",
                row, built.Value());
        }
    };

    const bool full =
        revision_ == 0 || channel != channel_ || encoding != encoding_ || height != height_;
    if (full) {
        // 새 배열에 다 만든 뒤 바꾼다(실패하면 옛 값이 그대로다). 표 밖 행은 0이다.
        Array<uint16> next(*allocator_);
        if (auto sized = next.TryResize(static_cast<usize>(height) * SubsurfaceAtlasRowValues);
            !sized) {
            return sized;
        }

        for (uint32 row = 0; row < rows; ++row) {
            buildRow(next.View(), row);
        }

        values_ = Move(next);
        rowsBuilt_ += rows;
    } else {
        const Span<const uint32> changed = table.ChangedRows();
        if (changed.IsEmpty()) {
            return Result<void>::Success();
        }

        for (const uint32 row : changed) {
            buildRow(values_.View(), row);
        }

        rowsBuilt_ += changed.Size();
    }

    height_ = height;
    channel_ = channel;
    encoding_ = encoding;
    ++revision_;
    table.ClearChangedRows();
    return Result<void>::Success();
}

} // namespace rocks::render
