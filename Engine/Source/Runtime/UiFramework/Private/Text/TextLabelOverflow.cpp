#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

// 받은 영역과 원하는 크기를 비교할 때 무시하는 오차(px)다 — 배치 반올림으로 생기는 소수 차이를
// 넘침으로 보지 않는다.
constexpr float OverflowTolerance = 0.01f;

// 흐려지는 끝(TextOverflow::Fade)의 폭이다. 줄 높이에 곱한다.
constexpr float FadeLineShare = 1.25f;
// 칸의 폭에서 흐려지는 부분이 차지할 수 있는 몫이다.
constexpr float FadeWidthShare = 0.6f;

// 한 줄을 자른 결과다: 시각 순서 왼쪽 앞부분 leftCount개와 오른쪽 뒷부분 rightCount개를 남기고 그
// 사이에 표지를 둔다(둘 중 하나는 0일 수 있다).
struct LineCut {
    usize leftCount = 0;
    usize rightCount = 0;
    float leftWidth = 0;
    float rightWidth = 0;
};

enum class CutSide : uint8 {
    Left,
    Right,
    Both
};

// 시각 클러스터 advance 목록에서 available 폭 안에 남길 앞·뒤를 고른다. Both는 남긴 폭이 작은
// 쪽부터 번갈아 더한다(가운데 말줄임).
LineCut CutLine(Span<const text::VisualCluster> visual, float available, CutSide side) noexcept {
    LineCut cut;
    const usize count = visual.Size();
    if (side == CutSide::Left) {
        while (cut.leftCount < count &&
               cut.leftWidth + visual[cut.leftCount].advance <= available) {
            cut.leftWidth += visual[cut.leftCount++].advance;
        }

        return cut;
    }

    if (side == CutSide::Right) {
        while (cut.rightCount < count &&
               cut.rightWidth + visual[count - 1 - cut.rightCount].advance <= available) {
            cut.rightWidth += visual[count - 1 - cut.rightCount++].advance;
        }

        return cut;
    }

    while (cut.leftCount + cut.rightCount < count) {
        const float nextLeft = visual[cut.leftCount].advance;
        const float nextRight = visual[count - 1 - cut.rightCount].advance;
        const float used = cut.leftWidth + cut.rightWidth;
        const bool leftFits = used + nextLeft <= available;
        const bool rightFits = used + nextRight <= available;
        if (!leftFits && !rightFits) {
            break;
        }

        // 남긴 폭이 작은 쪽(같으면 앞)을 늘린다. 그쪽이 안 들어가면 다른 쪽.
        const bool preferLeft = cut.leftWidth <= cut.rightWidth;
        if ((preferLeft && leftFits) || !rightFits) {
            cut.leftWidth += nextLeft;
            ++cut.leftCount;
        } else {
            cut.rightWidth += nextRight;
            ++cut.rightCount;
        }
    }

    return cut;
}

} // namespace

void TextLabel::SetOverflow(TextOverflow overflow) noexcept {
    if (overflow_ != overflow) {
        overflow_ = overflow;
        // 말줄임 표는 배치에서 만든다(Docs/Design/UiToolkit 27.9절).
        InvalidateArrangement();
    }
}

TextOverflow TextLabel::GetOverflow() const noexcept {
    return overflow_;
}

bool TextLabel::IsTruncated() const noexcept {
    // 가로는 보이는 폭으로 본다 — soft line 끝에 걸친 공백만 넘친 줄은 숨은 글자가 없다(말줄임
    // 판정 PlanElision의 줄별 justifyWidth와 같은 기준, UI 툴킷 49.3절).
    const Vec2 size = GetGeometry().size;
    return layout_.VisibleWidth() > size.x + OverflowTolerance ||
           layout_.DesiredSize().y > size.y + OverflowTolerance;
}

bool TextLabel::IsElided() const noexcept {
    return elided_;
}

Span<const LabelVisibleRun> TextLabel::VisibleRuns() const noexcept {
    return visibleRuns_.View();
}

Result<void> TextLabel::SetFullTextToolTip(bool enabled) noexcept {
    if (enabled == fullTextToolTip_) {
        return Result<void>::Success();
    }

    auto set = SetOwnToolTipFactory(
        enabled ? ToolTipFactory::CreateLambda([this]() noexcept { return MakeFullTextToolTip(); })
                : ToolTipFactory{});
    if (set) {
        fullTextToolTip_ = enabled;
    }

    return set;
}

Result<SharedPtr<Element>> TextLabel::MakeFullTextToolTip() noexcept {
    // 잘리지 않았으면 툴팁이 없다(Application은 실패한 factory를 띄우지 않는다). 드러내는 중에도
    // 없다 — 아직 나오지 않은 글자가 툴팁으로 먼저 보이지 않게 한다(53.9.4절).
    if (!IsTruncated() || IsPartlyRevealed()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    auto copy = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!copy || !tip) {
        return Result<SharedPtr<Element>>::Failure(!copy ? copy.Error() : tip.Error());
    }

    // 묶인 레이블은 같은 문구·양식·변환으로 묶는다 — 툴팁(트리 안)이 열린 채 언어·글꼴 언어가
    // 바뀌어도 스스로 다시 풀어 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4). 묶이지 않은
    // 레이블은 이미 셰이핑한 원문·클러스터·글리프를 복사한다(셰이퍼를 모른다 — 열 때의 글리프다).
    // 어느 쪽이든 툴팁 줄바꿈 폭으로 다시 나눈다.
    Result<void> made = Result<void>::Success();
    if (boundText_.IsValid()) {
        made = copy.Value()->SetTransformPolicy(transformPolicy_);
        if (made) {
            made = copy.Value()->BindText(boundText_, boundShaper_, boundStyle_);
        }
    } else {
        made =
            copy.Value()->SetShapedText(source_.View(), clusters_.View(), glyphs_.View(),
                                        lineHeight_, rightToLeft_, decorations_.View(), baseline_);
    }

    if (made) {
        made = copy.Value()->SetLayoutOptions(0, alignment_, true, policy_);
    }

    if (made) {
        made = tip.Value()->Construct({.text = Move(copy.Value())});
    }

    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    return Result<SharedPtr<Element>>::Success(Move(tip.Value()));
}

Result<void> TextLabel::PlanElision() noexcept {
    visibleRuns_.Clear();
    markers_.Clear();
    elided_ = false;
    elisionWaitsForMarker_ = false;
    // 표지를 쓰는 넘침 정책이고 영역을 넘쳤을 때만 자른다(Clip은 그대로 — UE Clip).
    const bool fades = overflow_ == TextOverflow::Fade;
    if ((!ellipsisMarker_ && !fades) || overflow_ == TextOverflow::Clip || !IsTruncated()) {
        return Result<void>::Success();
    }

    // 표지의 폭을 아직 모르면 자르기만 한다(Docs/Design/UiToolkit 53.21.4절).
    if (!fades && ellipsisMarker_->textPending_) {
        elisionWaitsForMarker_ = true;
        return Result<void>::Success();
    }

    elided_ = true;
    const auto& area = GetGeometry();
    // 그림자·외곽선 여백은 배치와 같은 공용 값이다(45.2절 4항).
    const Vec4 ink = glyphs_.IsEmpty() ? Vec4{} : CurrentInkMargin();
    const float left = metrics_.margin.x + ink.x;
    const float width = area.size.x - left - metrics_.margin.z - ink.z;
    const float bottom = area.size.y - metrics_.margin.w - ink.w;
    const auto lines = layout_.Lines();
    if (width <= 0 || lines.IsEmpty() || lines[0].y >= bottom) {
        return Result<void>::Success();
    }

    // 첫 줄이 일부만 보여도 표시하되, 다음 줄이 반쯤 보일 때는 마지막 온전한 줄에서 생략한다.
    usize visible = 1;
    while (visible < lines.Size() && lines[visible].y + lines[visible].height <= bottom) {
        ++visible;
    }

    if (fades) {
        return PlanFade(left, width, visible);
    }

    const auto visual = layout_.VisualClusters();
    const float markerWidth = ellipsisMarker_->layout_.DesiredSize().x;
    // 폭을 넘는 줄의 자르는 쪽이다(시각 순서). 논리 끝은 LTR이면 오른쪽, RTL이면 왼쪽이다.
    const CutSide wideSide = overflow_ == TextOverflow::Middle                    ? CutSide::Both
                             : (overflow_ == TextOverflow::Start) != rightToLeft_ ? CutSide::Right
                                                                                  : CutSide::Left;
    // 높이를 넘을 때 마지막 줄은 늘 논리 끝(숨은 글자가 이어지는 쪽)에 표지를 둔다.
    const CutSide lastSide = rightToLeft_ ? CutSide::Right : CutSide::Left;
    const bool markHidden = overflow_ != TextOverflow::End && visible < lines.Size();
    for (usize row = 0; row < visible; ++row) {
        const auto& line = lines[row];
        // 넘침은 정렬 폭으로 본다(soft line 끝에 걸친 공백은 보이는 글자가 아니다 — 49.3절 UO2a).
        const bool wide = line.justifyWidth > width;
        const bool hiddenAfter = markHidden && row + 1 == visible;
        if (!wide && !hiddenAfter) {
            auto added = visibleRuns_.TryPushBack({row, 0, line.visualCount, 0});
            if (!added) {
                return added;
            }

            continue;
        }

        if (markerWidth > width) {
            continue;
        }

        // soft line 끝에 걸친 공백은 자르기 후보에서 뺀다(문단 방향의 시각 끝 — LTR 문단이면
        // 오른쪽, RTL 문단이면 왼쪽).
        const usize skip = rightToLeft_ ? line.hangingCount : 0;
        const usize count = line.visualCount - line.hangingCount;
        const Span<const text::VisualCluster> clusters{visual.Data() + line.firstVisual + skip,
                                                       count};
        const usize firstRun = visibleRuns_.Size();
        const LineCut cut =
            CutLine(clusters, width - markerWidth, hiddenAfter ? lastSide : wideSide);
        const float total = cut.leftWidth + markerWidth + cut.rightWidth;
        const float spare = math::Max(0.0f, width - total);
        float anchor = left;
        if (alignment_ == text::TextAlignment::Right) {
            anchor += spare;
        } else if (alignment_ == text::TextAlignment::Center) {
            anchor += spare * 0.5f;
        }

        if (cut.leftCount != 0) {
            auto added =
                visibleRuns_.TryPushBack({row, skip, cut.leftCount, anchor - clusters[0].x});
            if (!added) {
                return added;
            }
        }

        const float markerX = anchor + cut.leftWidth;
        if (cut.rightCount != 0) {
            const usize first = count - cut.rightCount;
            auto added = visibleRuns_.TryPushBack(
                {row, skip + first, cut.rightCount, markerX + markerWidth - clusters[first].x});
            if (!added) {
                return added;
            }
        }

        auto marked = markers_.TryPushBack({row, markerX, FirstElidedCluster(line, firstRun)});
        if (!marked) {
            return marked;
        }
    }

    return Result<void>::Success();
}

Result<void> TextLabel::PlanFade(float left, float width, usize visibleLines) noexcept {
    const auto lines = layout_.Lines();
    const auto visual = layout_.VisualClusters();
    // 글자 몇 개만 들어가는 칸에서도 앞 글자는 또렷하다.
    const float fadeWidth =
        math::Max(1.0f, math::Min(lineHeight_ * FadeLineShare, width * FadeWidthShare));
    for (usize row = 0; row < visibleLines; ++row) {
        const text::TextLine& line = lines[row];
        if (line.justifyWidth <= width || line.visualCount == 0) {
            if (auto added = visibleRuns_.TryPushBack({row, 0, line.visualCount}); !added) {
                return added;
            }

            continue;
        }

        // 논리 시작이 보이게 놓는다. LTR은 왼쪽 끝, RTL은 오른쪽 끝에 맞춘다.
        const text::VisualCluster& last = visual[line.firstVisual + line.visualCount - 1];
        const float shift = rightToLeft_ ? left + width - (last.x + last.advance)
                                         : left - visual[line.firstVisual].x;
        for (usize index = 0; index < line.visualCount; ++index) {
            const text::VisualCluster& cluster = visual[line.firstVisual + index];
            const float center = cluster.x + shift + cluster.advance * 0.5f - left;
            const float room = rightToLeft_ ? center : width - center;
            const float opacity = math::Clamp(room / fadeWidth, 0.0f, 1.0f);
            if (opacity <= 0) {
                continue;
            }

            // 흐리지 않은 이웃은 한 구간으로 모은다.
            LabelVisibleRun* const before =
                visibleRuns_.IsEmpty() ? nullptr : &visibleRuns_[visibleRuns_.Size() - 1];
            if (opacity == 1 && before != nullptr && before->line == row && before->opacity == 1 &&
                before->first + before->count == index) {
                ++before->count;
                continue;
            }

            if (auto added = visibleRuns_.TryPushBack({row, index, 1, shift, opacity}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

usize TextLabel::FirstElidedCluster(const text::TextLine& line, usize firstRun) const noexcept {
    const auto visual = layout_.VisualClusters();
    usize first = MaxSize;
    usize next = 0;
    for (usize v = 0; v < line.visualCount; ++v) {
        const usize logical = visual[line.firstVisual + v].logicalIndex;
        next = math::Max(next, logical + 1);
        bool shown = false;
        for (usize r = firstRun; r < visibleRuns_.Size() && !shown; ++r) {
            const LabelVisibleRun& run = visibleRuns_[r];
            shown = v >= run.first && v < run.first + run.count;
        }

        if (!shown) {
            first = math::Min(first, logical);
        }
    }

    return first != MaxSize ? first : next;
}

Result<void> TextLabel::PaintOverflow(PaintList& list, int32 layer) const noexcept {
    const auto& area = GetGeometry();
    const Vec2 shadow = shadowColor_.a > 0 && !glyphs_.IsEmpty() ? shadowOffset_ : Vec2{};
    const auto lines = layout_.Lines();
    const LinearColor color = color_.Resolve(list.Theme(), list.ColorContext());
    // 표지는 그 줄 기준선에 맞춘다(표지 글꼴 기준선 — 27.9절).
    const auto markerLines =
        ellipsisMarker_ ? ellipsisMarker_->layout_.Lines() : Span<const text::TextLine>();
    const float markerBaseline = markerLines.IsEmpty() ? 0.0f : markerLines[0].baseline;
    // 그림자는 한 번에, 글자는 단계(바탕 → 외곽선 → 채움)마다 모든 구간·표지를 그린다(45.2절
    // 7항). phase는 글자 pass에서만 쓴다.
    const auto pass = [&](bool isShadow, SpanPhase phase) noexcept -> Result<void> {
        const Vec2 offset = isShadow ? shadowOffset_ : Vec2{};
        const LinearColor tint = isShadow ? LinearColor(shadowColor_.r, shadowColor_.g,
                                                        shadowColor_.b, shadowColor_.a * color.a)
                                          : color;
        for (const LabelVisibleRun& run : visibleRuns_) {
            const auto& line = lines[run.line];
            if (run.count == 0) {
                continue;
            }

            auto content =
                area.MakeChild(area.size, {1, 0, 0, 1, run.shift + offset.x, offset.y}, {}, {});
            if (!isShadow) {
                auto drawn = PaintSpan(list, content, layer, line, run.first, run.count, color,
                                       run.opacity, phase);
                if (!drawn) {
                    return drawn;
                }

                continue;
            }

            LinearColor shade = tint;
            shade.a *= run.opacity;
            auto drawn = PaintShadowSpan(list, content, line, run.first, run.count, shade, layer);
            if (!drawn) {
                return drawn;
            }
        }

        // 표지는 이 레이블의 외곽선·그림자 규칙으로 그린다(UE는 같은 글꼴로 표지를 셰이핑한다 —
        // 45.2절 7항).
        if (markers_.IsEmpty() || (!isShadow && phase == SpanPhase::Background)) {
            return Result<void>::Success();
        }

        const auto markerGlyphs = ellipsisMarker_->positioned_.View();
        for (const MarkerPlace& place : markers_) {
            if (!IsClusterRevealed(place.cluster)) {
                continue;
            }

            const auto& line = lines[place.line];
            auto marker = area.MakeChild(area.size,
                                         {1, 0, 0, 1, place.x + offset.x,
                                          line.y + line.baseline - markerBaseline + offset.y},
                                         {}, {});
            auto drawn = isShadow ? PaintShadowGlyphs(list, marker, markerGlyphs, tint, layer)
                         : phase == SpanPhase::Outline
                             ? PaintOutlineGlyphs(list, marker, markerGlyphs, 1, layer)
                             : list.TryAddGlyphRun(marker, markerGlyphs, tint, layer);
            if (!drawn) {
                return drawn;
            }
        }

        return Result<void>::Success();
    };

    auto painted = list.PushClip(area);
    if (!painted) {
        return painted;
    }

    if (shadow != Vec2{}) {
        painted = pass(true, SpanPhase::Content);
    }

    const SpanPhase phases[] = {SpanPhase::Background, SpanPhase::Outline, SpanPhase::Content};
    for (const SpanPhase phase : phases) {
        if (!painted) {
            break;
        }

        painted = pass(false, phase);
    }

    list.PopClip();
    return painted;
}

} // namespace rocks::ui
