#include <Renderer/VirtualTextureStatisticsText.h>

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Renderer/MiniFont.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/VirtualTextureGpu.h>
#include <Renderer/VirtualTextureSystem.h>

namespace rocks::render {

namespace virtual_texture_statistics_text {

constexpr int32 Margin = 20;
constexpr int32 LineStep = 14;
constexpr usize LineBytes = 96;
// 제목과 수의 줄 다섯, 풀의 줄, 남은 풀의 줄이다.
constexpr usize MaxLines = 7 + VirtualTextureStatisticsMaxPools;
constexpr LinearColor TitleColor{1.0f, 1.0f, 0.0f, 1.0f};
constexpr LinearColor TextColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor WarningColor{1.0f, 0.4f, 0.0f, 1.0f};

// 줄을 모두 모은 뒤 가장 긴 줄에 맞춰 오른쪽에 붙인다.
class Lines {
public:
    template <class... Arguments>
    void Add(LinearColor color, StringView format, const Arguments&... arguments) noexcept {
        if (count_ == MaxLines) {
            return;
        }

        FixedStringBuilder line{Span<char>(texts_[count_])};
        if (!line.TryAppendFormat(format, arguments...)) {
            return;
        }

        lengths_[count_] = line.View().ByteCount();
        colors_[count_] = color;
        longest_ = math::Max(longest_, lengths_[count_]);
        ++count_;
    }

    uint32 Write(PostCanvasText& canvas, IntVec2 size) const noexcept {
        const int32 width = static_cast<int32>(longest_) * MiniFontCharacterSize;
        const int32 left = math::Max(size.x - width - Margin, 0);
        uint32 written = 0;
        for (usize index = 0; index < count_; ++index) {
            const int32 top = Margin + static_cast<int32>(index) * LineStep;
            const StringView text(texts_[index], lengths_[index]);
            written += canvas.AddShadowedString(left, top, text, colors_[index]) ? 1u : 0u;
        }

        return written;
    }

private:
    char texts_[MaxLines][LineBytes];
    usize lengths_[MaxLines] = {};
    LinearColor colors_[MaxLines];
    usize count_ = 0;
    usize longest_ = 0;
};

void AddPools(Lines& lines, const VirtualTextureStatisticsReport& report) noexcept {
    const Span<const VirtualTexturePoolStatistics> pools = report.pools;
    const usize shown = math::Min(pools.Size(), VirtualTextureStatisticsMaxPools);
    for (usize index = 0; index < shown; ++index) {
        const VirtualTexturePoolStatistics& pool = pools[index];
        lines.Add(pool.mipBias > 0.0f ? WarningColor : TextColor,
                  "Pool {}: {} px tiles, {} of {} used ({} locked), mip bias {:.2f}", index,
                  pool.layout.tileSize, pool.used, pool.tiles.x * pool.tiles.y, pool.locked,
                  pool.mipBias);
    }

    if (shown < report.poolCount) {
        lines.Add(TextColor, "{} more pools", report.poolCount - shown);
    }
}

} // namespace virtual_texture_statistics_text

uint32 AddVirtualTextureStatisticsText(PostCanvasText& canvas, IntVec2 size,
                                       const VirtualTextureStatisticsReport& report) noexcept {
    using namespace virtual_texture_statistics_text;
    Lines lines;
    lines.Add(TitleColor, "Runtime Virtual Textures");
    if (!report.isEnabled) {
        lines.Add(TextColor, "Off (render.virtual_texture.enabled)");
        return lines.Write(canvas, size);
    }

    if (!report.isSupported) {
        lines.Add(TextColor, "Not supported on this device");
        return lines.Write(canvas, size);
    }

    if (!report.hasShaders) {
        lines.Add(TextColor, "The shaders are not available (see the log)");
        return lines.Write(canvas, size);
    }

    const VirtualTextureStatistics none;
    const VirtualTextureStatistics& counts =
        report.statistics != nullptr ? *report.statistics : none;
    lines.Add(TextColor, "Textures {}, {} (clean feedback {} of {} frames)", report.textures,
              report.isSettled ? "settled" : "updating",
              math::Min(report.cleanFrames, report.cleanFramesNeeded), report.cleanFramesNeeded);
    lines.Add(TextColor, "Pages requested {}, missing {}", counts.requested, counts.missing);
    lines.Add(TextColor, "Pages drawn {}, redrawn {}, continuous {}", counts.produced,
              counts.redrawn, counts.continuous);
    lines.Add(TextColor, "Waiting to redraw {}, unfinished {}", counts.dirty,
              report.unfinishedPages);
    lines.Add(counts.rejected != 0 ? WarningColor : TextColor,
              "Dropped {}, evicted {}, not ready {}, no room {}", counts.dropped, counts.evicted,
              counts.pending, counts.rejected);
    if (counts.cellTableTexels != 0) {
        lines.Add(counts.cellsRefused != 0 ? WarningColor : TextColor,
                  "Adaptive cells {}, page tables {}% used, grown {}, shrunk {}, no room {}",
                  counts.cells, counts.cellTableTexelsUsed * 100 / counts.cellTableTexels,
                  counts.cellsGrown, counts.cellsShrunk, counts.cellsRefused);
    }

    AddPools(lines, report);
    return lines.Write(canvas, size);
}

} // namespace rocks::render
