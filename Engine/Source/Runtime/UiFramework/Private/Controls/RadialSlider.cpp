#include <UiFramework/Controls/RadialSlider.h>

namespace rocks::ui {

namespace {

// 원형 슬라이더 기본 크기·한 바퀴 각도다.
constexpr Vec2 RadialDefaultSize{48, 48};
constexpr float FullTurnDegrees = 360;
// 손잡이·선 굵기 상한과 크기 대비 비율이다.
constexpr float MaxThumbSize = 9.0f;
constexpr float ThumbSizeRatio = 0.25f;
constexpr float MaxArcWidth = 4.0f;
constexpr float ArcWidthRatio = 0.12f;
// 호를 나누는 마디 길이(px)와 마디 수 범위다. 마디가 짧을수록 마이터 접합 꺾은선이 원에 붙는다.
constexpr float ArcSegmentLength = 2.0f;
constexpr float MinArcSegments = 8.0f;
constexpr float MaxArcSegments = 256.0f;
// 진행·트랙 꺾은선 하나의 점 상한이다(마디 수 + 시작점 + 손잡이 점).
constexpr usize MaxArcPoints = static_cast<usize>(MaxArcSegments) + 2;
// 바늘(손 표시) 굵기 비율이다(호 굵기 대비).
constexpr float HandWidthRatio = 0.6f;

Vec2 PointOnArc(Vec2 center, float radius, float degrees) noexcept {
    const float angle = math::DegreesToRadians(degrees);
    return center + Vec2(-math::Sin(angle), math::Cos(angle)) * radius;
}

// 안티에일리어싱 꺾은선 하나를 기록한다(UE MakeLines — 30.2절).
Result<void> DrawPolyline(PaintList& list, const Geometry& area, Span<const Vec2> points,
                          float width, LinearColor color, int32 layer) noexcept {
    return list.TryAddLines(area, points, {.color = color, .thickness = width, .antialias = true},
                            layer);
}

} // namespace

RadialSlider::RadialSlider(Allocator& allocator) noexcept : Slider(allocator) {
    SetDesiredSize(RadialDefaultSize);
    SetColor(DefaultThemeColors().Get(ThemeSlot::Input));
    SetFillColor(DefaultThemeColors().Get(ThemeSlot::Primary));
    SetHandleColor(DefaultThemeColors().Get(ThemeSlot::Foreground));
}

Result<void> RadialSlider::Construct(Args&& args) noexcept {
    if (!args.track.IsFinite() || !args.progress.IsFinite() || !args.handle.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto ready = SetRange(args.minimum, args.maximum);
    if (ready) {
        ready = SetStep(args.step);
    }

    if (ready) {
        ready = SetArc(args.startAngle, args.endAngle, args.angularOffset);
    }

    if (ready) {
        ready = SetValue(args.value);
    }

    if (!ready) {
        return ready;
    }

    SetColor(args.track);
    SetFillColor(args.progress);
    SetHandleColor(args.handle);
    SetSnapToStep(args.snapToStep);
    SetHandVisibility(args.showHandle, args.showHand);
    SetOnChanged(Move(args.onChanged));
    return Result<void>::Success();
}

bool RadialSlider::IsValidArc(float start, float end, float offset) noexcept {
    return math::IsFinite(start) && math::IsFinite(end) && math::IsFinite(offset) && start >= 0 &&
           end <= FullTurnDegrees && end > start;
}

Result<void> RadialSlider::SetArc(float start, float end, float offset) noexcept {
    if (!IsValidArc(start, end, offset)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    offset = math::UnwindDegrees(offset);
    if (start_ != start || end_ != end || offset_ != offset) {
        start_ = start;
        end_ = end;
        offset_ = offset;
        hasAngle_ = false;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

void RadialSlider::SetHandVisibility(bool handle, bool hand) noexcept {
    if (showHandle_ != handle || showHand_ != hand) {
        showHandle_ = handle;
        showHand_ = hand;
        InvalidatePaint();
    }
}

void RadialSlider::SetHandleColor(LinearColor color) noexcept {
    if (handleColor_ != color) {
        handleColor_ = color;
        InvalidatePaint();
    }
}

KeyReply RadialSlider::OnKeyEvent(const KeyEvent& key) noexcept {
    const input::InputEvent& event = key.input;
    if (event.type == input::InputEventType::KeyDown) {
        if (event.key == input::Key::Home || event.key == input::Key::End) {
            SetInteractiveValue(event.key == input::Key::Home ? Minimum() : Maximum());
            return KeyReply::Handled();
        }

        // 위·아래는 값 증감이다(오른쪽·왼쪽으로 바꿔 넘긴다). Slider는 navigation 방향으로 값을
        // 바꾸므로(UiToolkit 20.8절) 키와 함께 방향도 바꾼다.
        if (event.key == input::Key::Up || event.key == input::Key::Down) {
            const bool up = event.key == input::Key::Up;
            auto mapped = event;
            mapped.key = up ? input::Key::Right : input::Key::Left;
            const KeyEvent remapped{key.user, mapped, key.chord,
                                    up ? FocusDirection::Right : FocusDirection::Left, key.action};
            return Slider::OnKeyEvent(remapped);
        }
    }

    return Slider::OnKeyEvent(key);
}

void RadialSlider::UpdateFromPointer(Vec2 position, bool firstPoint) noexcept {
    if (firstPoint) {
        hasAngle_ = false;
    }

    const auto& area = GetGeometry();
    AffineTransform2D inverse;
    if (!area.render.TryInverse(inverse)) {
        return;
    }

    const Vec2 local = inverse.Apply(position) - area.size * 0.5f;
    if (!local.IsFinite() || local == Vec2{}) {
        return;
    }

    float angle =
        math::UnwindDegrees(math::RadiansToDegrees(math::Atan2(-local.x, local.y)) - offset_);
    if (angle < 0) {
        angle += FullTurnDegrees;
    }

    if (!hasAngle_) {
        const float distanceToStart = math::Abs(math::FindDeltaAngleDegrees(angle, start_));
        const float distanceToEnd = math::Abs(math::FindDeltaAngleDegrees(angle, end_));
        if (angle < start_ || angle > end_) {
            dragAngle_ = distanceToEnd < distanceToStart ? end_ : start_;
        } else if (angle == 0 && end_ == FullTurnDegrees &&
                   GetValue() - Minimum() > (Maximum() - Minimum()) * 0.5f) {
            dragAngle_ = end_;
        } else {
            dragAngle_ = angle;
        }

        hasAngle_ = true;
    } else {
        dragAngle_ = math::Clamp(dragAngle_ + math::FindDeltaAngleDegrees(previousAngle_, angle),
                                 start_, end_);
    }

    previousAngle_ = angle;
    SetInteractiveRatio((dragAngle_ - start_) / (end_ - start_));
}

Result<void> RadialSlider::OnPaint(PaintList& list, int32 layer) const noexcept {
    const auto& area = GetGeometry();
    const float size = math::Min(area.size.x, area.size.y);
    if (size <= 0) {
        return Result<void>::Success();
    }

    const Vec2 center = area.size * 0.5f;
    const float thumb = math::Min(MaxThumbSize, size * ThumbSizeRatio);
    const float width = math::Min(MaxArcWidth, size * ArcWidthRatio);
    const float radius = (size - thumb) * 0.5f;
    const float span = end_ - start_;
    const float active = start_ + span * ((GetValue() - Minimum()) / (Maximum() - Minimum()));
    // 반지름과 호 길이에 맞춰 마디 수를 고른다. 호는 손잡이 각도에서 진행(시작 → 손잡이)과
    // 트랙(손잡이 → 끝) 두 꺾은선으로 나눈다 — 이음매는 손잡이가 덮는다.
    const uint32 segments = static_cast<uint32>(
        math::Clamp(math::Ceil(radius * math::DegreesToRadians(math::Abs(span)) / ArcSegmentLength),
                    MinArcSegments, MaxArcSegments));
    const Vec2 handle = PointOnArc(center, radius, active + offset_);
    Vec2 fill[MaxArcPoints];
    Vec2 track[MaxArcPoints];
    usize fillCount = 0;
    usize trackCount = 0;
    fill[fillCount++] = PointOnArc(center, radius, start_ + offset_);
    const float progress = span == 0 ? 0.0f : (active - start_) / span;
    for (uint32 i = 1; i <= segments; ++i) {
        const float step = static_cast<float>(i) / static_cast<float>(segments);
        const Vec2 point = PointOnArc(center, radius, start_ + span * step + offset_);
        if (step < progress) {
            fill[fillCount++] = point;
            continue;
        }

        if (trackCount == 0) {
            fill[fillCount++] = handle;
            track[trackCount++] = handle;
        }

        // 손잡이와 같은 자리의 점은 되풀이하지 않는다.
        if (step != progress) {
            track[trackCount++] = point;
        }
    }

    if (trackCount == 0) {
        fill[fillCount++] = handle;
    }

    // 길이 없는 쪽(값이 끝에 있음)은 그리지 않는다 — 캡만 남은 점이 보이지 않게.
    Result<void> drawn = Result<void>::Success();
    if (trackCount > 1) {
        drawn = DrawPolyline(list, area, {track, trackCount}, width, GetColor(), layer);
    }

    if (drawn && progress > 0.0f) {
        drawn = DrawPolyline(list, area, {fill, fillCount}, width, FillColor(), layer);
    }

    if (drawn && showHand_) {
        const Vec2 hand[] = {center, handle};
        drawn = DrawPolyline(list, area, hand, width * HandWidthRatio, handleColor_, layer);
    }

    if (!drawn) {
        return drawn;
    }

    // 손잡이는 원이다(지름 = 손잡이 크기인 둥근 상자 — 둥근 상자 셰이더가 가장자리를 부드럽게
    // 한다).
    if (showHandle_) {
        PaintBox box{area.MakeChild({thumb, thumb},
                                    {1, 0, 0, 1, handle.x - thumb * 0.5f, handle.y - thumb * 0.5f},
                                    {}, {}),
                     handleColor_, layer};
        const float round = thumb * 0.5f;
        box.roundedBox = true;
        box.roundedSize = {thumb, thumb};
        box.cornerRadius = {round, round, round, round};
        return list.TryAddBox(box);
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
