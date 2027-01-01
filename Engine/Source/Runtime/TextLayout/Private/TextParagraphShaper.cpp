// 글꼴이 섞인 문단 셰이핑이다(Docs/Design/UiToolkit 27.6절).
#include "ShapeDirectionalRun.h"

#include <TextLayout/LineBreaks.h>
#include <TextLayout/LostFaceRetry.h>
#include <TextLayout/TextParagraphShaper.h>
#include <TextLayout/Utf8.h>
#include <TextLayout/Whitespace.h>

namespace rocks::text {

namespace {

// 인라인 객체 자리 문자(U+FFFC)와 그 UTF-8 길이다.
constexpr char32_t ParagraphObjectCodePoint = 0xFFFC;
constexpr usize ParagraphObjectBytes = 3;
// 짝·홀 두 수준만 쓰는 BiDi 수준이다(27.6절): RTL 글자, RTL 문단 안의 LTR 글자.
constexpr uint8 RightToLeftLevel = 1;
constexpr uint8 LeftToRightInRightToLeftLevel = 2;
constexpr char ParagraphLineFeed = '\n';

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

Result<void> ValidateRuns(const FontFaceCache& faces, StringView utf8,
                          Span<const ParagraphRun> runs) noexcept {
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
        } else if (!(run.size > 0.0f) || !math::IsFinite(run.size) || !(run.spaceBefore >= 0.0f) ||
                   !math::IsFinite(run.spaceBefore) || !(run.spaceAfter >= 0.0f) ||
                   !math::IsFinite(run.spaceAfter)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        } else if (run.font != nullptr && &run.font->Faces() != &faces) {
            // face 번호와 "잃은 face 다시 하기"가 cache 단위라 섞을 수 없다.
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        previous = run.byteEnd;
    }

    return previous == utf8.ByteCount() ? Result<void>::Success()
                                        : Result<void>::Failure(ErrorCode::InvalidArgument);
}

// run의 양 끝 클러스터에 빈 폭을 둔다(ParagraphRun::spaceBefore). 글리프를 놓기 전에 부른다.
void PlaceRunSpaces(Span<const ParagraphRun> runs, ShapedParagraph& out,
                    Span<float> pens) noexcept {
    usize first = 0;
    while (first < out.clusters.Size()) {
        const ParagraphRun& run = runs[out.clusterRuns[first]];
        usize last = first;
        while (last + 1 < out.clusters.Size() &&
               out.clusterRuns[last + 1] == out.clusterRuns[first]) {
            ++last;
        }

        const auto place = [&](usize index, float space, bool before) noexcept {
            TextCluster& cluster = out.clusters[index];
            if (run.object || cluster.hardBreak || space == 0.0f) {
                return;
            }

            const bool rightToLeft = (cluster.bidiLevel & 1) != 0;
            const bool left = before != rightToLeft;
            (left ? cluster.spaceLeft : cluster.spaceRight) = space;
            cluster.advance += space;
            pens[index] += left ? space : 0.0f;
        };
        place(first, run.spaceBefore, true);
        place(last, run.spaceAfter, false);
        first = last + 1;
    }
}

// 글자 run을 셰이핑할 조합 글꼴이다.
ResolvedCompositeFont& RunFont(ResolvedCompositeFont& paragraph, const ParagraphRun& run) noexcept {
    return run.font != nullptr ? *run.font : paragraph;
}

// 문단을 한 번 셰이핑한다. 실패하면 out에 일부만 있을 수 있다.
Result<void> ShapeParagraphOnce(TextBackend& backend, ResolvedCompositeFont& font, StringView utf8,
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

    if (auto valid = ValidateRuns(font.Faces(), utf8, runs); !valid) {
        return valid;
    }

    auto paragraph = font.LineMetrics(options.defaultTypeface, options.defaultSize, options.scale);
    if (!paragraph) {
        return Result<void>::Failure(paragraph.Error());
    }

    out.paragraph = paragraph.Value();
    for (const ParagraphRun& run : runs) {
        FontMetrics metrics{};
        if (!run.object) {
            auto made = RunFont(font, run).LineMetrics(run.typeface, run.size, options.scale);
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

    if (auto found = FindLineBreaks(backend, utf8, culture, options.hangulWrapping, lineBreaks);
        !found) {
        return found;
    }

    if (auto resolved = backend.ResolveBidi(utf8, options.direction, bidiRuns, out.rightToLeft);
        !resolved) {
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
    // 방향이다. 클러스터는 원문 순서라 위치가 늘기만 한다 — run·방향 구간은 앞으로만 가는 커서로
    // 찾는다(긴 문단에서 클러스터 × run 탐색을 피한다). 방향 run은 시각 순서로 오므로 시작 위치로
    // 정렬해 둔다.
    const auto runAtFrom = [&](usize& cursor, usize offset) noexcept {
        while (cursor + 1 < runs.Size() && runs[cursor].byteEnd <= offset) {
            ++cursor;
        }

        return cursor;
    };
    Array<BidiRun> logicalBidi(allocator);
    if (auto copied = logicalBidi.TryAppend(bidiRuns.View()); !copied) {
        return copied;
    }

    for (usize index = 1; index < logicalBidi.Size(); ++index) {
        const BidiRun moving = logicalBidi[index];
        usize slot = index;
        while (slot > 0 && logicalBidi[slot - 1].start > moving.start) {
            logicalBidi[slot] = logicalBidi[slot - 1];
            --slot;
        }

        logicalBidi[slot] = moving;
    }

    usize bidiCursor = 0;
    const auto rightToLeftAt = [&](usize offset) noexcept {
        while (bidiCursor < logicalBidi.Size() &&
               logicalBidi[bidiCursor].start + logicalBidi[bidiCursor].length <= offset) {
            ++bidiCursor;
        }

        return bidiCursor < logicalBidi.Size() && offset >= logicalBidi[bidiCursor].start &&
               logicalBidi[bidiCursor].rightToLeft;
    };
    usize runCursor = 0;
    usize nextRunCursor = 0;
    if (auto reserved = out.clusters.TryReserve(ends.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = out.clusterRuns.TryReserve(ends.Size()); !reserved) {
        return reserved;
    }

    usize start = 0;
    for (const usize end : ends) {
        const usize runIndex = runAtFrom(runCursor, start);
        const ParagraphRun& run = runs[runIndex];
        const FontMetrics& metrics = out.runMetrics[runIndex];
        TextCluster cluster;
        cluster.byteEnd = end;
        // 수준은 RTL 1, LTR은 LTR 문단이면 0·RTL 문단이면 2다(UAX #9 — 문단 수준보다 낮을 수 없다).
        cluster.bidiLevel = rightToLeftAt(start) ? RightToLeftLevel
                            : out.rightToLeft    ? LeftToRightInRightToLeftLevel
                                                 : 0;
        cluster.hardBreak = utf8.Data()[end - 1] == ParagraphLineFeed;
        cluster.hasMetrics = true;
        // 공백뿐인 클러스터는 줄 끝에 걸친다(Docs/Design/UiToolkit 49.3절 UO2a — UE TrimmedWidth).
        cluster.whitespace = !run.object && IsWhitespaceCluster(utf8, start, end);
        if (run.object) {
            cluster.advance = run.objectAdvance;
            cluster.ascent = run.objectAscent;
            cluster.descent = run.objectDescent;
        } else {
            cluster.ascent = metrics.ascender;
            cluster.descent = metrics.lineHeight - metrics.ascender;
        }

        // 객체 앞뒤는 늘 줄바꿈 기회다(Docs/Design/UiToolkit 27.6절).
        const bool beforeObject =
            end < utf8.ByteCount() && runs[runAtFrom(nextRunCursor, end)].object;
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

    PlaceRunSpaces(runs, out, pens.View());

    usize first = 0;
    while (first < ends.Size()) {
        const usize runIndex = out.clusterRuns[first];
        const bool rightToLeft = (out.clusters[first].bidiLevel & 1) != 0;
        usize last = first + 1;
        while (last < ends.Size() && out.clusterRuns[last] == runIndex &&
               ((out.clusters[last].bidiLevel & 1) != 0) == rightToLeft) {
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
            if (auto made = detail::ShapeDirectionalRun(
                    backend, RunFont(font, run), utf8, segmentStart, segmentEnd, rightToLeft,
                    graphemes.View(), shape, culture, true, shaped);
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

    // 글리프를 클러스터 순으로 둔다(같은 클러스터 안 시각 순서는 유지 — 클러스터별 계수 정렬,
    // RTL 세그먼트가 거꾸로 와도 O(n)).
    Array<usize> starts(allocator);
    Array<ParagraphGlyph> ordered(allocator);
    if (auto sized = starts.TryResize(ends.Size() + 1); !sized) {
        return sized;
    }

    if (auto sized = ordered.TryResize(out.glyphs.Size()); !sized) {
        return sized;
    }

    for (usize& slot : starts) {
        slot = 0;
    }

    for (const ParagraphGlyph& glyph : out.glyphs) {
        ++starts[glyph.cluster + 1];
    }

    for (usize index = 1; index < starts.Size(); ++index) {
        starts[index] += starts[index - 1];
    }

    for (const ParagraphGlyph& glyph : out.glyphs) {
        ordered[starts[glyph.cluster]++] = glyph;
    }

    out.glyphs = Move(ordered);
    return Result<void>::Success();
}

} // namespace

Result<void> ShapeParagraphRuns(TextBackend& backend, ResolvedCompositeFont& font, StringView utf8,
                                Span<const ParagraphRun> runs,
                                const ParagraphShapingOptions& options,
                                ShapedParagraph& out) noexcept {
    // 셰이핑 도중에 face를 잃으면 줄 metric과 고른 face가 모두 달라지므로 문단 처음부터 다시 한다.
    return RetryLostFaces(font.Faces(), [&]() noexcept -> Result<void> {
        return ShapeParagraphOnce(backend, font, utf8, runs, options, out);
    });
}

} // namespace rocks::text
