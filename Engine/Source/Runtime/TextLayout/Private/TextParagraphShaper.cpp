// 글꼴이 섞인 문단 셰이핑이다(Docs/Design/UiToolkit 27.6절).
#include "ShapeDirectionalRun.h"

#include <TextLayout/TextParagraphShaper.h>
#include <TextLayout/Utf8.h>

namespace rocks::text {

namespace {

// 인라인 객체 자리 문자(U+FFFC)와 그 UTF-8 길이다.
constexpr char32_t ParagraphObjectCodePoint = 0xFFFC;
constexpr usize ParagraphObjectBytes = 3;
// 글꼴 metrics를 고를 때 쓰는 글자다(라틴 대문자 — DemoText와 같다).
constexpr uint32 ParagraphMetricsCodePoint = 'A';
constexpr char ParagraphLineFeed = '\n';

Result<FontMetrics> MetricsOf(ResolvedCompositeFont& font, StringView typeface, float size,
                              float scale) noexcept {
    const FontSelection selection =
        font.Select(ParagraphMetricsCodePoint, typeface, {}, FontFallback::None);
    if (selection.face == nullptr) {
        return Result<FontMetrics>::Failure(ErrorCode::NotFound);
    }

    return selection.face->Metrics(size, scale);
}

// 오름차순 경계 목록에 offset이 있는지다.
bool HasBoundary(Span<const usize> sorted, usize offset) noexcept {
    usize low = 0;
    usize high = sorted.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (sorted[middle] < offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < sorted.Size() && sorted[low] == offset;
}

// offset이 든 클러스터 번호다(끝 목록에서 offset보다 큰 첫 끝).
usize ClusterContaining(Span<const usize> ends, usize offset) noexcept {
    usize low = 0;
    usize high = ends.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ends[middle] <= offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < ends.Size() ? low : ends.Size() - 1;
}

bool IsObjectText(StringView utf8, usize start, usize end) noexcept {
    char32_t codePoint = 0;
    return end - start == ParagraphObjectBytes &&
           DecodeUtf8(utf8, start, codePoint) == ParagraphObjectBytes &&
           codePoint == ParagraphObjectCodePoint;
}

Result<void> ValidateRuns(StringView utf8, Span<const ParagraphRun> runs) noexcept {
    usize previous = 0;
    for (const ParagraphRun& run : runs) {
        if (run.byteEnd <= previous || run.byteEnd > utf8.ByteCount()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (run.object) {
            if (!IsObjectText(utf8, previous, run.byteEnd) || !math::IsFinite(run.objectAdvance) ||
                run.objectAdvance < 0 || !math::IsFinite(run.objectAscent) ||
                !math::IsFinite(run.objectDescent) || run.objectAscent + run.objectDescent < 0) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        } else if (!(run.size > 0.0f) || !math::IsFinite(run.size)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        previous = run.byteEnd;
    }

    return previous == utf8.ByteCount() ? Result<void>::Success()
                                        : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<void> ShapeParagraphRuns(TextBackend& backend, ResolvedCompositeFont& font, StringView utf8,
                                Span<const ParagraphRun> runs,
                                const ParagraphShapingOptions& options,
                                ShapedParagraph& out) noexcept {
    out.clusters.Clear();
    out.glyphs.Clear();
    out.clusterRuns.Clear();
    out.runMetrics.Clear();
    if (!(options.defaultSize > 0.0f) || !(options.scale > 0.0f) || !utf8.ValidateUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateRuns(utf8, runs); !valid) {
        return valid;
    }

    auto paragraph = MetricsOf(font, options.defaultTypeface, options.defaultSize, options.scale);
    if (!paragraph) {
        return Result<void>::Failure(paragraph.Error());
    }

    out.paragraph = paragraph.Value();
    for (const ParagraphRun& run : runs) {
        FontMetrics metrics{};
        if (!run.object) {
            auto made = MetricsOf(font, run.typeface, run.size, options.scale);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            metrics = made.Value();
        }

        if (auto added = out.runMetrics.TryPushBack(metrics); !added) {
            return added;
        }
    }

    if (utf8.ByteCount() == 0) {
        return Result<void>::Success();
    }

    Allocator& allocator = out.clusters.GetAllocator();
    const StringView culture = options.culture.ByteCount() != 0 ? options.culture : font.Culture();
    Array<usize> graphemes(allocator);
    Array<usize> lineBreaks(allocator);
    Array<BidiRun> bidiRuns(allocator);
    if (auto found = backend.FindBoundaries(TextBoundaryKind::Grapheme, utf8, culture, graphemes);
        !found) {
        return found;
    }

    if (auto found = backend.FindBoundaries(TextBoundaryKind::Line, utf8, culture, lineBreaks);
        !found) {
        return found;
    }

    if (auto resolved = backend.ResolveBidi(utf8, options.direction, bidiRuns); !resolved) {
        return resolved;
    }

    // 클러스터 끝: grapheme 끝 중 객체 안이 아닌 것 + 객체 앞뒤(객체는 한 클러스터, 뒤따르는
    // 결합 문자는 독립 클러스터).
    Array<usize> ends(allocator);
    const auto insideObject = [&](usize offset) noexcept {
        usize start = 0;
        for (const ParagraphRun& run : runs) {
            if (run.object && offset > start && offset < run.byteEnd) {
                return true;
            }

            start = run.byteEnd;
        }

        return false;
    };
    for (const usize end : graphemes) {
        if (!insideObject(end)) {
            if (auto added = ends.TryPushBack(end); !added) {
                return added;
            }
        }
    }

    usize runStart = 0;
    for (const ParagraphRun& run : runs) {
        if (run.object) {
            const usize edges[] = {runStart, run.byteEnd};
            for (const usize edge : edges) {
                if (edge != 0 && !HasBoundary(ends.View(), edge)) {
                    usize slot = ends.Size();
                    if (auto added = ends.TryPushBack(edge); !added) {
                        return added;
                    }

                    while (slot > 0 && ends[slot - 1] > edge) {
                        ends[slot] = ends[slot - 1];
                        --slot;
                    }

                    ends[slot] = edge;
                }
            }
        }

        runStart = run.byteEnd;
    }

    if (ends.IsEmpty() || ends[ends.Size() - 1] != utf8.ByteCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 클러스터마다 run(첫 byte의 run — 글자 run 경계를 grapheme 시작으로 옮긴 것과 같다)과
    // 방향이다.
    const auto runAt = [&](usize offset) noexcept {
        usize index = 0;
        while (index + 1 < runs.Size() && runs[index].byteEnd <= offset) {
            ++index;
        }

        return index;
    };
    const auto rightToLeftAt = [&](usize offset) noexcept {
        for (const BidiRun& bidi : bidiRuns) {
            if (offset >= bidi.start && offset < bidi.start + bidi.length) {
                return bidi.rightToLeft;
            }
        }

        return false;
    };
    if (auto reserved = out.clusters.TryReserve(ends.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.clusterRuns.TryReserve(ends.Size()); !reserved) {
        return reserved;
    }

    usize start = 0;
    for (const usize end : ends) {
        const usize runIndex = runAt(start);
        const ParagraphRun& run = runs[runIndex];
        const FontMetrics& metrics = out.runMetrics[runIndex];
        TextCluster cluster;
        cluster.byteEnd = end;
        cluster.bidiLevel = rightToLeftAt(start) ? 1 : 0;
        cluster.hardBreak = utf8.Data()[end - 1] == ParagraphLineFeed;
        cluster.hasMetrics = true;
        if (run.object) {
            cluster.advance = run.objectAdvance;
            cluster.ascent = run.objectAscent;
            cluster.descent = run.objectDescent;
        } else {
            cluster.ascent = metrics.ascender;
            cluster.descent = metrics.lineHeight - metrics.ascender;
        }

        // 객체 앞뒤는 늘 줄바꿈 기회다(Docs/Design/UiToolkit 27.6절).
        const bool beforeObject = end < utf8.ByteCount() && runs[runAt(end)].object;
        cluster.breakAfter = cluster.hardBreak ||
                             (end < utf8.ByteCount() &&
                              (HasBoundary(lineBreaks.View(), end) || run.object || beforeObject));
        // 용량을 위에서 확보했다 — 실패하지 않는다.
        (void)out.clusters.TryPushBack(cluster);
        (void)out.clusterRuns.TryPushBack(runIndex);
        start = end;
    }

    // 세그먼트 = 같은 글자 run·같은 방향의 이웃 클러스터. 방향을 고정해 문맥과 함께 셰이핑한다.
    Array<ShapedGlyph> shaped(allocator);
    Array<float> pens(allocator);
    if (auto sized = pens.TryResize(ends.Size()); !sized) {
        return sized;
    }

    for (float& pen : pens) {
        pen = 0.0f;
    }

    usize first = 0;
    while (first < ends.Size()) {
        const usize runIndex = out.clusterRuns[first];
        const bool rightToLeft = out.clusters[first].bidiLevel != 0;
        usize last = first + 1;
        while (last < ends.Size() && out.clusterRuns[last] == runIndex &&
               (out.clusters[last].bidiLevel != 0) == rightToLeft) {
            ++last;
        }

        const ParagraphRun& run = runs[runIndex];
        if (!run.object) {
            const usize segmentStart = first == 0 ? 0 : ends[first - 1];
            const usize segmentEnd = ends[last - 1];
            ShapeOptions shape;
            shape.size = run.size;
            shape.scale = options.scale;
            shape.typeface = run.typeface;
            shape.fallback = options.fallback;
            shape.method = options.method;
            shape.letterSpacing = run.letterSpacing;
            shaped.Clear();
            if (auto made = detail::ShapeDirectionalRun(backend, font, utf8, segmentStart,
                                                        segmentEnd, rightToLeft, graphemes.View(),
                                                        shape, culture, true, shaped);
                !made) {
                return made;
            }

            for (const ShapedGlyph& glyph : shaped) {
                const usize cluster = ClusterContaining(ends.View(), glyph.cluster);
                // 강제 줄바꿈 클러스터는 그리지 않고 폭도 없다(TextLabel은 그 글리프를 받지
                // 않는다).
                if (out.clusters[cluster].hardBreak) {
                    continue;
                }

                if (auto added = out.glyphs.TryPushBack({cluster, runIndex, pens[cluster], glyph});
                    !added) {
                    return added;
                }

                pens[cluster] += glyph.advance;
                out.clusters[cluster].advance += glyph.advance;
            }
        }

        first = last;
    }

    // 글리프를 클러스터 순으로 둔다(같은 클러스터 안 시각 순서는 유지 — 안정 삽입 정렬).
    for (usize index = 1; index < out.glyphs.Size(); ++index) {
        const ParagraphGlyph moving = out.glyphs[index];
        usize slot = index;
        while (slot > 0 && out.glyphs[slot - 1].cluster > moving.cluster) {
            out.glyphs[slot] = out.glyphs[slot - 1];
            --slot;
        }

        out.glyphs[slot] = moving;
    }

    return Result<void>::Success();
}

} // namespace rocks::text
