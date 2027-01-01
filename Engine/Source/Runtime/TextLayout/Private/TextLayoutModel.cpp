#include <TextLayout/TextLayoutModel.h>
#include <Base/NumericLimits.h>

namespace rocks::text {

namespace {

usize ByteBegin(Span<const TextCluster> clusters, usize index) noexcept {
    return index == 0 ? 0 : clusters[index - 1].byteEnd;
}

// 클러스터의 기준선 위·아래 높이다(값이 없으면 문단 값 — Docs/Design/UiToolkit 27.5절).
struct ClusterExtent {
    double ascent;
    double descent;
};

ClusterExtent ExtentOf(const TextCluster& cluster, ClusterExtent paragraph) noexcept {
    return cluster.hasMetrics ? ClusterExtent{cluster.ascent, cluster.descent} : paragraph;
}

} // namespace

bool ParagraphMetrics::IsValid() const noexcept {
    return margin.IsFinite() && margin.x >= 0 && margin.y >= 0 && margin.z >= 0 && margin.w >= 0 &&
           math::IsFinite(lineHeightScale) && lineHeightScale > 0;
}

TextLayoutModel::TextLayoutModel(Allocator& allocator) noexcept
    : allocator_(&allocator), ends_(allocator), lines_(allocator), visual_(allocator) {
}

Result<void> TextLayoutModel::Layout(Span<const TextCluster> clusters, float wrapWidth,
                                     float lineHeight, TextAlignment alignment, bool rightToLeft,
                                     float alignmentWidth, TextWrapPolicy policy,
                                     const ParagraphMetrics& metrics, float baseline) noexcept {
    if (!metrics.IsValid() || !math::IsFinite(wrapWidth) || wrapWidth < 0 ||
        !math::IsFinite(lineHeight) || lineHeight <= 0 || !math::IsFinite(alignmentWidth) ||
        alignmentWidth < 0 || !math::IsFinite(baseline) || baseline < 0 || baseline > lineHeight ||
        (policy != TextWrapPolicy::Word && policy != TextWrapPolicy::WordOrCluster) ||
        (alignment != TextAlignment::Left && alignment != TextAlignment::Center &&
         alignment != TextAlignment::Right)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<usize> ends(*allocator_);
    Array<TextLine> lines(*allocator_);
    Array<VisualCluster> visual(*allocator_);
    auto reserved = ends.TryReserve(clusters.Size());
    if (!reserved) {
        return reserved;
    }

    reserved = visual.TryReserve(clusters.Size());
    if (!reserved) {
        return reserved;
    }

    usize previousEnd = 0;
    for (const auto& cluster : clusters) {
        if (!math::IsFinite(cluster.advance) || cluster.advance < 0 ||
            cluster.byteEnd <= previousEnd || cluster.bidiLevel > 126 ||
            (rightToLeft && cluster.bidiLevel == 0) ||
            (cluster.hasMetrics &&
             (!math::IsFinite(cluster.ascent) || !math::IsFinite(cluster.descent) ||
              cluster.ascent + cluster.descent < 0))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto added = ends.TryPushBack(cluster.byteEnd);
        if (!added) {
            return added;
        }

        previousEnd = cluster.byteEnd;
    }

    const double horizontal = static_cast<double>(metrics.margin.x) + metrics.margin.z;
    const double innerWrap = math::Max(0.0, wrapWidth - horizontal);
    // 원하는 폭은 float이고 부모가 여백을 더하고 뺀다. 자기 원하는 폭에 놓인 글이 반올림 때문에 한
    // 번 더 나뉘지 않게 한다.
    constexpr double WrapTolerance = 1.0 / 64.0;
    const double paragraphBaseline = baseline > 0 ? baseline : lineHeight;
    const ClusterExtent paragraph{paragraphBaseline, lineHeight - paragraphBaseline};
    // 줄마다 기준선 위·아래 최대다(UE FTextLayout MaxAboveBaseline·MaxBelowBaseline).
    Array<ClusterExtent> extents(*allocator_);
    float widest = 0;
    // 줄마다 "끝 공백을 뺀 폭 + 첫 끝 공백"의 최대다(UE WrappedWidth — TextLayout.cpp 475행).
    double wrappedWidest = 0;
    // 줄마다 정렬 폭(soft line은 끝 공백을 뺀 폭)의 최대다(가로 잘림 판정 — VisibleWidth).
    double justifiedWidest = 0;
    usize begin = 0;
    for (;;) {
        usize end = begin;
        usize lastBreak = begin;
        double width = 0;
        double breakWidth = 0;
        while (end < clusters.Size() && !clusters[end].hardBreak) {
            const double next = width + clusters[end].advance;
            // 공백은 폭을 넘어도 줄 끝에 걸친다(UE는 줄 끝 공백을 뺀 TrimmedWidth로 맞춤을 본다 —
            // TextLayout.cpp 623행). 공백 뒤 글자가 넘치면 그 공백 뒤에서 나눈다.
            if (wrapWidth > 0 && !clusters[end].whitespace && next > innerWrap + WrapTolerance &&
                end > begin && (lastBreak > begin || policy == TextWrapPolicy::WordOrCluster)) {
                if (lastBreak > begin) {
                    end = lastBreak;
                    width = breakWidth;
                }
                break;
            }

            width = next;
            if (clusters[end++].breakAfter) {
                lastBreak = end;
                breakWidth = width;
            }
        }

        if (width > NumericLimits<float>::Max()) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        usize trailing = end;
        double trailingWidth = 0;
        while (trailing > begin && clusters[trailing - 1].whitespace) {
            --trailing;
            trailingWidth += clusters[trailing].advance;
        }

        // 줄바꿈 폭에서 나뉜 줄(soft line)은 끝 공백을 빼고 정렬한다(UE JustifiedLineWidth —
        // TextLayout.cpp 766–773행). 강제 줄바꿈 앞·마지막 줄의 끝 공백은 명시한 글자라 넣는다.
        const bool softWrapped = end < clusters.Size() && !clusters[end].hardBreak;
        const double content = width - trailingWidth;
        const double justify = softWrapped ? content : width;
        // 원하는 크기용 폭은 내용 + 첫 끝 공백이다(UE WrappedLineWidth — 753–757행).
        const double wrapped = trailing < end ? content + clusters[trailing].advance : width;
        wrappedWidest = math::Max(wrappedWidest, wrapped);
        justifiedWidest = math::Max(justifiedWidest, justify);
        const float measured = static_cast<float>(width);
        widest = math::Max(widest, measured);
        const usize first = visual.Size();

        const auto levelAt = [&](usize i) noexcept -> uint8 {
            return i < trailing ? clusters[i].bidiLevel : static_cast<uint8>(rightToLeft);
        };
        uint8 highest = 0;
        uint8 lowestOdd = 127;
        for (usize i = begin; i < end; ++i) {
            const uint8 level = levelAt(i);
            highest = highest > level ? highest : level;
            if ((level & 1) != 0) {
                lowestOdd = lowestOdd < level ? lowestOdd : level;
            }

            auto added = visual.TryPushBack({i, 0, clusters[i].advance, (level & 1) != 0});
            if (!added) {
                return added;
            }
        }

        // BiDi 레벨을 높은 쪽부터 내리며 해당 레벨 이상의 연속 구간을 뒤집는다.
        for (int level = highest; level >= lowestOdd; --level) {
            usize i = first;
            while (i < visual.Size()) {
                if (levelAt(visual[i].logicalIndex) < level) {
                    ++i;
                    continue;
                }

                const usize start = i;
                while (i < visual.Size() && levelAt(visual[i].logicalIndex) >= level) {
                    ++i;
                }

                for (usize k = 0; k < (i - start) / 2; ++k) {
                    const auto tmp = visual[start + k];
                    visual[start + k] = visual[i - 1 - k];
                    visual[i - 1 - k] = tmp;
                }
            }
        }

        double x = 0;
        for (usize i = first; i < visual.Size(); ++i) {
            visual[i].x = static_cast<float>(x);
            x += visual[i].advance;
        }

        // 빈 줄은 바로 앞 클러스터(강제 줄바꿈 — 그 글꼴)의 값이다(첫 줄이면 그 줄을 끝내는
        // 강제 줄바꿈, 빈 문단이면 문단 값).
        ClusterExtent lineExtent = paragraph;
        if (begin == end) {
            if (begin > 0) {
                lineExtent = ExtentOf(clusters[begin - 1], paragraph);
            } else if (end < clusters.Size()) {
                lineExtent = ExtentOf(clusters[end], paragraph);
            }
        }

        for (usize i = begin; i < end; ++i) {
            const ClusterExtent own = ExtentOf(clusters[i], paragraph);
            lineExtent.ascent = i == begin ? own.ascent : math::Max(lineExtent.ascent, own.ascent);
            lineExtent.descent =
                i == begin ? own.descent : math::Max(lineExtent.descent, own.descent);
        }

        auto stored = extents.TryPushBack(lineExtent);
        if (!stored) {
            return stored;
        }

        auto pushed = lines.TryPushBack({ByteBegin(clusters, begin), ByteBegin(clusters, end),
                                         first, end - begin, 0, measured});
        if (!pushed) {
            return pushed;
        }

        lines[lines.Size() - 1].justifyWidth = static_cast<float>(justify);
        lines[lines.Size() - 1].hangingCount = softWrapped ? end - trailing : 0;

        if (end == clusters.Size()) {
            break;
        }

        begin = clusters[end].hardBreak ? end + 1 : end;
    }

    // 모든 줄을 측정한 뒤 정렬해야 지정 너비가 없는 여러 줄 문단도 긴 줄을 기준으로 맞춰진다.
    const double extent = alignmentWidth > 0 ? math::Max(0.0, alignmentWidth - horizontal)
                                             : (wrapWidth > 0 ? innerWrap : widest);
    // 줄 높이 = (최대 ascent + 최대 descent) × 배율(UE LineHeightPercentage — 마지막 줄은
    // scaleLastLine일 때만). 남는 공간은 기준선 아래다.
    //
    // centersLines면 남는 공간을 위아래에 반씩 둔다. 늘릴 때는 문단 글꼴의 줄 높이만 늘리고, 다른
    // 글꼴과 인라인 객체는 제 높이대로 그 안에 놓는다. 그래야 객체가 있는 줄이 옆줄보다 높아지지
    // 않고, 객체만 있는 줄도 옆 문단의 글과 가운데가 맞는다(CSS strut — UiToolkit 27.5a절).
    double y = metrics.margin.y;
    for (usize row = 0; row < lines.Size(); ++row) {
        auto& line = lines[row];
        ClusterExtent own = extents[row];
        const double scale =
            row + 1 == lines.Size() && !metrics.scaleLastLine ? 1.0 : metrics.lineHeightScale;
        double above = 0;
        double lineStride = (own.ascent + own.descent) * scale;
        if (metrics.centersLines && scale > 1) {
            const double half = (paragraph.ascent + paragraph.descent) * (scale - 1) * 0.5;
            own.ascent = math::Max(own.ascent, paragraph.ascent + half);
            own.descent = math::Max(own.descent, paragraph.descent + half);
            lineStride = own.ascent + own.descent;
        } else if (metrics.centersLines) {
            above = (lineStride - own.ascent - own.descent) * 0.5;
        }

        if (lineStride > NumericLimits<float>::Max() || y > NumericLimits<float>::Max()) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        // 보이는 부분(justifyWidth)을 정렬하고 soft line 끝에 걸친 공백은 그 바깥에 둔다(UE
        // JustifyLayout — TextLayout.cpp 495–527행: LTR 오른쪽 정렬은 JustificationWidth, 걸친
        // 공백이 시각 앞인 RTL은 그만큼 민다). 걸친 공백은 문단 방향의 시각 끝이다(UAX #9 L1 —
        // RTL 문단이면 왼쪽). 범위는 줄바꿈 폭(또는 정렬 폭)이다. UE는 max(그리기 폭, 보기 폭)이라
        // 한 줄의 끝 공백이 다른 줄의 정렬까지 보기 밖으로 민다(20.12절 의도한 차이).
        const double hangingLeft = rightToLeft ? line.width - line.justifyWidth : 0.0;
        const double spare = math::Max(0.0, extent - line.justifyWidth);
        const double placed = alignment == TextAlignment::Right
                                  ? spare
                                  : (alignment == TextAlignment::Center ? spare * 0.5 : 0.0);
        const double shift = placed - hangingLeft;
        line.x = static_cast<float>(metrics.margin.x + shift);
        line.y = static_cast<float>(y);
        line.height = static_cast<float>(lineStride);
        line.baseline = static_cast<float>(own.ascent + above);
        y += lineStride;
        if (line.x != 0) {
            for (usize i = 0; i < line.visualCount; ++i) {
                visual[line.firstVisual + i].x += line.x;
            }
        }
    }

    const double height = y + metrics.margin.w;
    const double drawWidth = horizontal + widest;
    const double width =
        horizontal + (wrapWidth > 0 && widest > innerWrap ? wrappedWidest : widest);
    if (height > NumericLimits<float>::Max() || drawWidth > NumericLimits<float>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    ends_ = Move(ends);
    lines_ = Move(lines);
    visual_ = Move(visual);
    size_ = {static_cast<float>(width), static_cast<float>(height)};
    drawWidth_ = static_cast<float>(drawWidth);
    visibleWidth_ = static_cast<float>(horizontal + justifiedWidest);
    rightToLeft_ = rightToLeft;
    return Result<void>::Success();
}

Vec2 TextLayoutModel::DesiredSize() const noexcept {
    return size_;
}

float TextLayoutModel::VisibleWidth() const noexcept {
    return visibleWidth_;
}

float TextLayoutModel::DrawWidth() const noexcept {
    return drawWidth_;
}

Span<const TextLine> TextLayoutModel::Lines() const noexcept {
    return lines_.View();
}

Span<const VisualCluster> TextLayoutModel::VisualClusters() const noexcept {
    return visual_.View();
}

usize TextLayoutModel::HitTest(Vec2 local) const noexcept {
    if (lines_.IsEmpty() || !local.IsFinite()) {
        return 0;
    }

    // 줄 y는 오름차순이다 — 아래 끝이 점보다 아래인 첫 줄을 찾는다(높이가 줄마다 다르다).
    usize low = 0;
    usize high = lines_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (lines_[middle].y + lines_[middle].height <= local.y) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    const usize index = low >= lines_.Size() ? lines_.Size() - 1 : low;
    const TextLine& line = lines_[index];
    for (usize i = 0; i < line.visualCount; ++i) {
        const auto& glyph = visual_[line.firstVisual + i];
        const usize begin = glyph.logicalIndex == 0 ? 0 : ends_[glyph.logicalIndex - 1];
        const usize end = ends_[glyph.logicalIndex];
        if (local.x < glyph.x + glyph.advance * 0.5f) {
            return glyph.rightToLeft ? end : begin;
        }

        if (local.x < glyph.x + glyph.advance || i + 1 == line.visualCount) {
            return glyph.rightToLeft ? begin : end;
        }
    }

    return line.byteBegin;
}

Result<Vec2> TextLayoutModel::CaretPosition(usize byteOffset, bool trailing) const noexcept {
    if (lines_.IsEmpty() || byteOffset > (ends_.IsEmpty() ? 0 : ends_[ends_.Size() - 1])) {
        return Result<Vec2>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize row = 0; row < lines_.Size(); ++row) {
        const TextLine& line = lines_[row];
        if (row + 1 < lines_.Size() &&
            (byteOffset > line.byteEnd || (!trailing && byteOffset == lines_[row + 1].byteBegin))) {
            continue;
        }

        const float y = line.y;
        for (usize i = 0; i < line.visualCount; ++i) {
            const auto& glyph = visual_[line.firstVisual + i];
            const usize first = glyph.logicalIndex == 0 ? 0 : ends_[glyph.logicalIndex - 1];
            const usize last = ends_[glyph.logicalIndex];
            if (byteOffset < first || byteOffset > last ||
                (byteOffset == first && trailing && byteOffset != line.byteBegin) ||
                (byteOffset == last && !trailing && byteOffset != line.byteEnd)) {
                continue;
            }

            const bool atEnd = byteOffset == last || (byteOffset != first && trailing);
            return Result<Vec2>::Success(
                {glyph.x + (atEnd != glyph.rightToLeft ? glyph.advance : 0), y});
        }

        return Result<Vec2>::Success({line.x + (rightToLeft_ ? line.width : 0), y});
    }

    return Result<Vec2>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::text
