#include <UiFramework/Text/RichText/RichText.h>

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Text/RichText/RichTextMarkup.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogRichText{"UiFramework.RichText"};
// 인라인 객체 자리 문자(U+FFFC)다.
constexpr StringView RichTextObjectText = "\xEF\xBF\xBC";

// 태그 판정이다.
enum class RichTagMode : uint8 {
    Unknown,
    Style,
    Object
};

} // namespace

RichText::RichText(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), styles_(allocator),
      decorators_(allocator), plain_(allocator), accessible_(allocator), altText_(allocator),
      resolved_(allocator), segments_(allocator), objects_(allocator), warned_(allocator) {
}

RichText::~RichText() noexcept = default;

Result<void> RichText::Initialize(const TextStyle& style) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!math::IsFinite(style.font.size) || style.font.size <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    auto icons = SharedPtr<RichTextIconDecorator>::TryMake(allocator_);
    if (!label || !icons) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = styles_.AddDefaults();
    if (ready) {
        ready = Element::TryAddChild(label.Value());
    }

    if (!ready) {
        return ready;
    }

    label_ = label.Value();
    iconDecorator_ = icons.Value();
    style_ = style;
    label_->SetColor(style.color);
    initialized_ = true;
    return Rebuild();
}

Result<void> RichText::SetText(const Text& markup) noexcept {
    auto copy = markup.IsValid() ? markup.DeepClone(allocator_) : Result<Text>::Success(Text{});
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    Text previous = Move(text_);
    text_ = Move(copy.Value());
    warned_.Clear();
    auto rebuilt = Rebuild();
    if (!rebuilt) {
        text_ = Move(previous);
    }

    return rebuilt;
}

const Text& RichText::GetText() const noexcept {
    return text_;
}

StringView RichText::GetPlainText() const noexcept {
    return plain_.View();
}

Result<void> RichText::SetTextStyle(const TextStyle& style) noexcept {
    if (!math::IsFinite(style.font.size) || style.font.size <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    style_ = style;
    if (label_) {
        label_->SetColor(style.color);
    }

    return Refresh();
}

RichTextStyleSet& RichText::Styles() noexcept {
    return styles_;
}

Result<void> RichText::AddDecorator(const SharedPtr<RichTextDecorator>& decorator) noexcept {
    if (!decorator) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return decorators_.TryPushBack(decorator);
}

void RichText::ClearDecorators() noexcept {
    decorators_.Clear();
}

Result<void> RichText::Refresh() noexcept {
    return initialized_ ? Rebuild() : Result<void>::Success();
}

Result<void> RichText::SetLayoutOptions(float wrapWidth, text::TextAlignment alignment,
                                        bool autoWrap, text::TextWrapPolicy policy) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return label_->SetLayoutOptions(wrapWidth, alignment, autoWrap, policy);
}

Result<void> RichText::SetOverflow(TextOverflow overflow) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (overflow != TextOverflow::Clip && shaper_) {
        auto marker = shaper_->ShapeEllipsis(allocator_, style_.font.size);
        if (!marker) {
            return Result<void>::Failure(marker.Error());
        }

        label_->SetEllipsisMarker(Move(marker.Value()));
    }

    overflow_ = overflow;
    label_->SetOverflow(overflow);
    return Result<void>::Success();
}

TextLabel* RichText::Label() const noexcept {
    return label_.Get();
}

usize RichText::ObjectCount() const noexcept {
    return objects_.Size();
}

RichTextObjectKind RichText::ObjectKind(usize index) const noexcept {
    return index < objects_.Size() ? objects_[index].kind : RichTextObjectKind::Element;
}

void RichText::WarnOnce(StringView name, StringView message) noexcept {
    for (const String& seen : warned_) {
        if (seen.View() == name) {
            return;
        }
    }

    String copy(allocator_);
    // 기록하지 못해도 경고는 남긴다(다음에 한 번 더 나올 뿐이다).
    if (copy.TryAssign(name)) {
        if (auto added = warned_.TryPushBack(Move(copy)); !added) {
            Log::Warning(LogRichText, "The rich text warning list could not grow");
        }
    }

    Log::Warning(LogRichText, "Rich text tag <{Name}>: {Message}", name, message);
}

RichText::ResolvedStyle RichText::Resolve(const RichTextRunStyle& style) const noexcept {
    ResolvedStyle resolved;
    resolved.font = style_.font;
    if (style.typeface) {
        resolved.font.typeface = *style.typeface;
    }

    // 기울임은 굵기 쪽 typeface의 짝으로 합성한다(27.3절). 짝이 없으면 그대로다(Rebuild가
    // 경고한다).
    if (style.italic && *style.italic) {
        if (const Optional<Typeface> italic = ItalicTypeface(resolved.font.typeface)) {
            resolved.font.typeface = *italic;
        }
    }

    if (style.size) {
        resolved.font.size = *style.size;
    }

    if (style.letterSpacing) {
        resolved.font.letterSpacing = *style.letterSpacing;
    }

    resolved.color = style.color;
    resolved.highlight = style.highlight;
    resolved.underline = style.underline && *style.underline;
    resolved.strikeThrough = style.strikeThrough && *style.strikeThrough;
    return resolved;
}

void RichText::ObjectExtent(const ObjectRecord& object, Vec2 size, float& ascent,
                            float& descent) const noexcept {
    if (object.baselineOffset) {
        ascent = size.y - *object.baselineOffset;
        descent = *object.baselineOffset;
        return;
    }

    // 글자 상자 가운데(27.5절): 문단 A·D, 높이 h면 ascent = (A − D)/2 + h/2.
    const float paragraphAscent = label_ ? label_->Baseline() : size.y;
    const float paragraphDescent = label_ ? label_->LineHeight() - paragraphAscent : 0.0f;
    const float middle = (paragraphAscent - paragraphDescent) * 0.5f;
    ascent = middle + size.y * 0.5f;
    descent = size.y * 0.5f - middle;
}

Result<void> RichText::Rebuild() noexcept {
    if (!initialized_ || !label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 셰이퍼가 없으면 빈 글자만 둔다(줄 높이는 글꼴 크기).
    if (!shaper_) {
        if (text_.IsValid()) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        return label_->SetShapedText({}, {}, {}, style_.font.size, false);
    }

    String source(allocator_);
    if (text_.IsValid()) {
        if (auto resolved = shaper_->Resolve(text_, source); !resolved) {
            return resolved;
        }
    }

    RichTextMarkup markup(allocator_);
    if (auto parsed = markup.Parse(source.View()); !parsed) {
        return parsed;
    }

    // 태그마다 판정한다(연 순서 — 부모가 먼저다): 앱 데코레이터 → 아이콘 → 스타일 집합 → 알 수
    // 없음.
    const auto tags = markup.Tags();
    Array<RichTagMode> modes(allocator_);
    Array<RichTextRunStyle> composed(allocator_);
    Array<bool> insideObject(allocator_);
    Array<usize> tagObjects(allocator_);
    Array<ObjectRecord> objects(allocator_);
    String altText(allocator_);
    for (usize i = 0; i < tags.Size(); ++i) {
        const RichTextMarkup::Tag& tag = tags[i];
        const bool hasParent = tag.parent != RichTextMarkup::NoParent;
        const RichTextRunStyle parent = hasParent ? composed[tag.parent] : RichTextRunStyle{};
        const bool hidden =
            hasParent && (modes[tag.parent] == RichTagMode::Object || insideObject[tag.parent]);
        RichTagMode mode = RichTagMode::Unknown;
        RichTextRunStyle own{};
        usize objectIndex = 0;
        const RichTextTagView view(markup, tag);
        if (!hidden) {
            RichTextDecorator* decorator = nullptr;
            for (const auto& candidate : decorators_) {
                if (candidate->Supports(view)) {
                    decorator = candidate.Get();
                    break;
                }
            }

            if (!decorator && iconDecorator_->Supports(view)) {
                decorator = iconDecorator_.Get();
            }

            if (decorator) {
                auto decoration = decorator->Decorate(allocator_, view, Resolve(parent).font);
                const bool validObject = decoration && decoration.Value().object &&
                                         (decoration.Value().kind != RichTextObjectKind::Element ||
                                          decoration.Value().element) &&
                                         decoration.Value().size.IsFinite() &&
                                         decoration.Value().size.x >= 0 &&
                                         decoration.Value().size.y >= 0;
                if (!decoration) {
                    Log::Warning(LogRichText,
                                 "Rich text tag <{Name}> could not be decorated: {Error}",
                                 view.Name(), ErrorCodeName(decoration.Error()));
                } else if (!decoration.Value().object) {
                    mode = RichTagMode::Style;
                    own = decoration.Value().style;
                } else if (!validObject) {
                    Log::Warning(LogRichText,
                                 "Rich text tag <{Name}> gave an inline object without content",
                                 view.Name());
                } else {
                    const RichTextDecoration& value = decoration.Value();
                    ObjectRecord object;
                    object.kind = value.kind;
                    object.element = value.element;
                    object.icon = value.icon;
                    object.color = value.color;
                    object.image = value.image;
                    object.size = value.kind == RichTextObjectKind::Element
                                      ? value.element->GetDesiredSize()
                                      : value.size;
                    object.baselineOffset = value.baselineOffset;
                    object.textColor = Resolve(parent).color;
                    object.altOffset = altText.View().ByteCount();
                    if (auto stored = altText.TryAppend(value.alt); !stored) {
                        return stored;
                    }

                    object.altLength = value.alt.ByteCount();
                    objectIndex = objects.Size();
                    if (auto added = objects.TryPushBack(Move(object)); !added) {
                        return added;
                    }

                    mode = RichTagMode::Object;
                }
            } else if (const RichTextRunStyle* found = styles_.Find(view.Name())) {
                mode = RichTagMode::Style;
                own = *found;
            } else {
                WarnOnce(view.Name(), tag.selfClosing ? "unknown self-closing tag, nothing inserted"
                                                      : "unknown tag, content kept");
            }
        }

        const RichTextRunStyle merged = parent.Overlaid(own);
        if (merged.italic && *merged.italic) {
            const Typeface weight = merged.typeface ? *merged.typeface : style_.font.typeface;
            if (!ItalicTypeface(weight)) {
                WarnOnce(view.Name(), "italic has no pair for this typeface, kept upright");
            }
        }

        auto stored = modes.TryPushBack(mode);
        if (stored) {
            stored = composed.TryPushBack(merged);
        }

        if (stored) {
            stored = insideObject.TryPushBack(hidden);
        }

        if (stored) {
            stored = tagObjects.TryPushBack(objectIndex);
        }

        if (!stored) {
            return stored;
        }
    }

    // 원문 구간을 만든다: 경계(태그 시작·끝)마다 그 자리 객체를 넣고, 구간 글자는 가장 안쪽 태그의
    // 합성 스타일이다. 객체 태그 안 글자는 버린다.
    const StringView markupPlain = markup.Plain();
    Array<usize> bounds(allocator_);
    const auto addBound = [&](usize value) noexcept -> Result<void> {
        usize slot = bounds.Size();
        for (usize i = 0; i < bounds.Size(); ++i) {
            if (bounds[i] == value) {
                return Result<void>::Success();
            }
        }

        auto added = bounds.TryPushBack(value);
        if (!added) {
            return added;
        }

        while (slot > 0 && bounds[slot - 1] > value) {
            bounds[slot] = bounds[slot - 1];
            --slot;
        }

        bounds[slot] = value;
        return Result<void>::Success();
    };
    auto bounded = addBound(0);
    if (bounded) {
        bounded = addBound(markupPlain.ByteCount());
    }

    for (usize i = 0; bounded && i < tags.Size(); ++i) {
        bounded = addBound(tags[i].begin);
        if (bounded) {
            bounded = addBound(tags[i].end);
        }
    }

    if (!bounded) {
        return bounded;
    }

    String plain(allocator_);
    Array<ResolvedStyle> resolved(allocator_);
    Array<Segment> segments(allocator_);
    Array<usize> tagResolved(allocator_);
    if (auto sized = tagResolved.TryResize(tags.Size() + 1); !sized) {
        return sized;
    }

    for (usize& index : tagResolved) {
        index = MaxSize;
    }

    // 태그 번호(없으면 tags.Size() — 바깥)의 해석 스타일 번호다.
    const auto styleIndex = [&](usize tag) noexcept -> Result<usize> {
        if (tagResolved[tag] == MaxSize) {
            auto added = resolved.TryPushBack(
                Resolve(tag == tags.Size() ? RichTextRunStyle{} : composed[tag]));
            if (!added) {
                return Result<usize>::Failure(added.Error());
            }

            tagResolved[tag] = resolved.Size() - 1;
        }

        return Result<usize>::Success(tagResolved[tag]);
    };
    const auto pushSegment = [&](bool object, usize index) noexcept -> Result<void> {
        const usize end = plain.View().ByteCount();
        if (!object && !segments.IsEmpty() && !segments[segments.Size() - 1].object &&
            segments[segments.Size() - 1].index == index) {
            segments[segments.Size() - 1].end = end;
            return Result<void>::Success();
        }

        return segments.TryPushBack({end, object, index});
    };
    for (usize b = 0; b < bounds.Size(); ++b) {
        const usize at = bounds[b];
        for (usize i = 0; i < tags.Size(); ++i) {
            if (tags[i].begin != at || modes[i] != RichTagMode::Object || insideObject[i]) {
                continue;
            }

            ObjectRecord& object = objects[tagObjects[i]];
            object.byte = plain.View().ByteCount();
            auto appended = plain.TryAppend(RichTextObjectText);
            if (appended) {
                appended = pushSegment(true, tagObjects[i]);
            }

            if (!appended) {
                return appended;
            }
        }

        if (b + 1 == bounds.Size()) {
            break;
        }

        const usize next = bounds[b + 1];
        usize innermost = tags.Size();
        bool skipped = false;
        for (usize i = 0; i < tags.Size(); ++i) {
            if (tags[i].selfClosing || tags[i].begin > at || tags[i].end < next) {
                continue;
            }

            innermost = i;
            skipped = skipped || modes[i] == RichTagMode::Object || insideObject[i];
        }

        if (skipped) {
            continue;
        }

        auto index = styleIndex(innermost);
        if (!index) {
            return Result<void>::Failure(index.Error());
        }

        auto appended = plain.TryAppend(markupPlain.SliceBytes(at, next - at));
        if (appended) {
            appended = pushSegment(false, index.Value());
        }

        if (!appended) {
            return appended;
        }
    }

    // 셰이핑 run: 글꼴이 같은 이웃 글자 구간을 묶고, 객체는 따로다(중앙 정렬 객체는 우선 높이만큼
    // 기준선 위 — 셰이핑 뒤 문단 값으로 고친다).
    Array<TextShapeRun> runs(allocator_);
    for (const Segment& segment : segments) {
        TextShapeRun run;
        run.byteEnd = segment.end;
        if (segment.object) {
            const ObjectRecord& object = objects[segment.index];
            run.object = true;
            run.objectAdvance = object.size.x;
            run.objectAscent =
                object.baselineOffset ? object.size.y - *object.baselineOffset : object.size.y;
            run.objectDescent = object.baselineOffset ? *object.baselineOffset : 0.0f;
        } else {
            run.font = resolved[segment.index].font;
            if (!runs.IsEmpty() && !runs[runs.Size() - 1].object &&
                runs[runs.Size() - 1].font == run.font) {
                runs[runs.Size() - 1].byteEnd = run.byteEnd;
                continue;
            }
        }

        if (auto added = runs.TryPushBack(run); !added) {
            return added;
        }
    }

    Result<void> shaped = Result<void>::Success();
    if (plain.View().IsEmpty()) {
        auto height = shaper_->MeasureLineHeight(allocator_, style_.font.size);
        shaped = height ? label_->SetShapedText({}, {}, {}, height.Value(), false)
                        : Result<void>::Failure(height.Error());
    } else {
        shaped = shaper_->ShapeRuns(allocator_, *label_, plain.View(), runs.View(),
                                    {.defaultFont = style_.font});
    }

    if (!shaped) {
        Log::Warning(LogRichText, "Rich text could not be shaped: {Error}",
                     ErrorCodeName(shaped.Error()));
        return shaped;
    }

    // 객체 클러스터를 찾고(그 원문 위치에서 시작하는 클러스터), 가운데 정렬 객체를 문단 값으로
    // 고친다.
    const auto clusters = label_->ShapedClusters();
    for (ObjectRecord& object : objects) {
        usize start = 0;
        object.cluster = MaxSize;
        for (usize c = 0; c < clusters.Size(); ++c) {
            if (start == object.byte) {
                object.cluster = c;
                break;
            }

            start = clusters[c].byteEnd;
        }

        if (object.cluster == MaxSize) {
            Log::Warning(LogRichText, "A rich text inline object has no cluster at byte {Byte}",
                         object.byte);
            continue;
        }

        if (!object.baselineOffset) {
            float ascent = 0;
            float descent = 0;
            ObjectExtent(object, object.size, ascent, descent);
            if (auto set = label_->SetObjectMetrics(object.cluster, object.size.x, ascent, descent);
                !set) {
                Log::Warning(LogRichText, "A rich text inline object could not be placed: {Error}",
                             ErrorCodeName(set.Error()));
            }
        }
    }

    // 클러스터 장식: 셰이퍼가 채운 밑줄 자리 위에 구간 스타일의 색·바탕·밑줄·취소선을 입힌다.
    Array<LabelDecoration> decorations(allocator_);
    if (auto copied = decorations.TryAppend(label_->Decorations()); !copied) {
        return copied;
    }

    if (decorations.Size() != clusters.Size()) {
        decorations.Clear();
        if (auto sized = decorations.TryResize(clusters.Size()); !sized) {
            return sized;
        }
    }

    usize segment = 0;
    usize clusterStart = 0;
    for (usize c = 0; c < clusters.Size(); ++c) {
        while (segment + 1 < segments.Size() && segments[segment].end <= clusterStart) {
            ++segment;
        }

        if (!segments.IsEmpty() && !segments[segment].object) {
            const ResolvedStyle& style = resolved[segments[segment].index];
            LabelDecoration& decor = decorations[c];
            decor.color = style.color;
            decor.highlight = style.highlight;
            decor.underline = style.underline ? LabelUnderline::Solid : LabelUnderline::None;
            decor.strikeThrough = style.strikeThrough;
        }

        clusterStart = clusters[c].byteEnd;
    }

    if (auto decorated = label_->SetDecorations(decorations.View()); !decorated) {
        return decorated;
    }

    // 접근 글자: 객체 자리를 alt로 바꾼 원문이다.
    String accessible(allocator_);
    usize copied = 0;
    for (const ObjectRecord& object : objects) {
        auto appended = accessible.TryAppend(plain.View().SliceBytes(copied, object.byte - copied));
        if (appended) {
            appended =
                accessible.TryAppend(altText.View().SliceBytes(object.altOffset, object.altLength));
        }

        if (!appended) {
            return appended;
        }

        copied = object.byte + RichTextObjectText.ByteCount();
    }

    if (auto appended = accessible.TryAppend(
            plain.View().SliceBytes(copied, plain.View().ByteCount() - copied));
        !appended) {
        return appended;
    }

    // 자식 교체: 앞 인라인 Element를 떼고 새 것을 붙인다.
    for (const ObjectRecord& object : objects_) {
        if (object.element) {
            (void)Element::RemoveChild(*object.element);
        }
    }

    for (const ObjectRecord& object : objects) {
        if (object.element) {
            if (auto added = Element::TryAddChild(object.element); !added) {
                Log::Warning(LogRichText,
                             "A rich text inline element could not be attached: {Error}",
                             ErrorCodeName(added.Error()));
            }
        }
    }

    plain_ = Move(plain);
    accessible_ = Move(accessible);
    altText_ = Move(altText);
    resolved_ = Move(resolved);
    segments_ = Move(segments);
    objects_ = Move(objects);
    InvalidateLayout();
    return Result<void>::Success();
}

Optional<Box2<float>> RichText::ObjectBounds(usize index) const noexcept {
    if (index >= objects_.Size() || !label_ || objects_[index].cluster == MaxSize) {
        return {};
    }

    const ObjectRecord& object = objects_[index];
    const auto clusters = label_->ShapedClusters();
    if (object.cluster >= clusters.Size()) {
        return {};
    }

    const text::TextCluster& cluster = clusters[object.cluster];
    const auto lines = label_->Layout().Lines();
    const auto visual = label_->Layout().VisualClusters();
    for (usize row = 0; row < lines.Size(); ++row) {
        const text::TextLine& line = lines[row];
        for (usize v = 0; v < line.visualCount; ++v) {
            if (visual[line.firstVisual + v].logicalIndex != object.cluster) {
                continue;
            }

            float x = visual[line.firstVisual + v].x;
            // 말줄임 중이면 그리는 구간에 있어야 보이고, 그 이동량만큼 옮긴다.
            if (label_->IsElided()) {
                bool shown = false;
                for (const LabelVisibleRun& run : label_->VisibleRuns()) {
                    if (run.line == row && v >= run.first && v < run.first + run.count) {
                        x += run.shift;
                        shown = true;
                        break;
                    }
                }

                if (!shown) {
                    return {};
                }
            }

            const float top = line.y + line.baseline - cluster.ascent;
            return Box2<float>({x, top},
                               {x + cluster.advance, top + cluster.ascent + cluster.descent});
        }
    }

    return {};
}

StringView RichText::DefaultAccessibleText() const noexcept {
    return accessible_.View();
}

Result<void> RichText::TryAddChild(const SharedPtr<Element>&) noexcept {
    // 자식은 레이블과 데코레이터가 준 인라인 Element뿐이다.
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Vec2 RichText::ComputeDesiredSize(float) const noexcept {
    return label_ ? label_->GetDesiredSize() : Vec2{};
}

Result<void> RichText::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!label_) {
        return Result<void>::Success();
    }

    // 인라인 Element의 원하는 크기가 바뀌었으면 그 클러스터만 고친다(다시 셰이핑하지 않는다 — UE도
    // 배치마다 GetDesiredSize).
    for (ObjectRecord& object : objects_) {
        if (!object.element || object.cluster == MaxSize) {
            continue;
        }

        const Vec2 desired = object.element->GetDesiredSize();
        if (desired == object.size) {
            continue;
        }

        object.size = desired;
        float ascent = 0;
        float descent = 0;
        ObjectExtent(object, desired, ascent, descent);
        if (auto set = label_->SetObjectMetrics(object.cluster, desired.x, ascent, descent); !set) {
            Log::Warning(LogRichText, "A rich text inline element could not be resized: {Error}",
                         ErrorCodeName(set.Error()));
        }
    }

    auto arranged =
        label_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    for (usize i = 0; arranged && i < objects_.Size(); ++i) {
        const ObjectRecord& object = objects_[i];
        if (!object.element) {
            continue;
        }

        // 숨은 객체(말줄임)는 크기 0으로 놓는다 — 그리지도 누르지도 않는다.
        const Optional<Box2<float>> bounds = ObjectBounds(i);
        const Vec2 origin = bounds ? bounds->min : Vec2{};
        const Vec2 size = bounds ? bounds->max - bounds->min : Vec2{};
        arranged = object.element->ArrangeIfNeeded(
            geometry.MakeChild(size, {1, 0, 0, 1, origin.x, origin.y}, {}, {}));
    }

    return arranged;
}

Result<void> RichText::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    for (usize i = 0; i < objects_.Size(); ++i) {
        const ObjectRecord& object = objects_[i];
        if (object.kind == RichTextObjectKind::Element) {
            continue;
        }

        const Optional<Box2<float>> bounds = ObjectBounds(i);
        if (!bounds) {
            continue;
        }

        const Vec2 size = bounds->max - bounds->min;
        const Geometry area =
            GetGeometry().MakeChild(size, {1, 0, 0, 1, bounds->min.x, bounds->min.y}, {}, {});
        Result<void> painted = Result<void>::Success();
        if (object.kind == RichTextObjectKind::Icon) {
            StyleBrush brush = StyleBrush::SvgForeground(object.icon, size);
            brush.fill = object.color       ? *object.color
                         : object.textColor ? *object.textColor
                                            : label_->GetColor();
            painted = list.TryAddBrush(area, brush.Resolve(list.Theme(), list.ColorContext()),
                                       LinearColor{1, 1, 1, 1}, layer);
        } else {
            PaintGlyph glyph = object.image;
            glyph.position = {};
            glyph.size = size;
            painted = list.TryAddGlyphRun(area, {&glyph, 1}, LinearColor{1, 1, 1, 1}, layer);
        }

        // 등록되지 않은 아이콘 키는 그 객체만 그리지 않는다(27.4절) — 원인을 한 번 경고한다.
        if (!painted && !object.paintWarned) {
            object.paintWarned = true;
            Log::Warning(LogRichText,
                         "A rich text inline icon or image could not be drawn: {Error}",
                         ErrorCodeName(painted.Error()));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
