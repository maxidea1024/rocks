#include <UiFramework/Text/RichText/RichText.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/RichTextMarkup.h>
#include <TextLayout/FontFaceData.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>

#include "../RoundHighlight.h"
#include "RichTextLinkTarget.h"
#include "RichTextObjectText.h"

namespace rocks::ui {

namespace {

constexpr LogCategory LogRichText{"UiFramework.RichText"};
// 링크 글자에 덮는 스타일 집합 이름과 링크 태그의 스타일 속성 이름이다(27.7절).
constexpr StringView HyperlinkStyleName = "Hyperlink";
constexpr StringView LinkStyleAttribute = "style";

// 태그 판정이다.
enum class RichTagMode : uint8 {
    Unknown,
    Style,
    Object
};

} // namespace

RichText::RichText(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), styles_(allocator),
      decorators_(allocator), shownSource_(allocator), plain_(allocator), accessible_(allocator),
      altText_(allocator), resolved_(allocator), segments_(allocator), objects_(allocator),
      links_(allocator), clusterLinks_(allocator), baseDecorations_(allocator),
      highlights_(allocator), colors_(allocator), warned_(allocator) {
}

RichText::~RichText() noexcept {
    // 초점 자식이 이 요소보다 오래 남아도(밖에서 쥔 참조) 이 요소를 부르지 않게 끊는다. 자식
    // 목록 정리는 Element가 한다. 문맥 메뉴 생성기·통지도 끊는다.
    if (contextAnchor_) {
        contextAnchor_->DisconnectMenu();
    }

    for (LinkRecord& link : links_) {
        if (link.target) {
            link.target->Detach();
        }
    }
}

RichText::LinkRecord::LinkRecord(Allocator& allocator) noexcept
    : data(allocator), fields(allocator), text(allocator) {
}

Result<void> RichText::Initialize(const TextStyle& style) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!math::IsFinite(style.font.size) || style.font.size <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    auto icons = SharedPtr<RichTextIconDecorator>::TryMake(allocator_);
    auto links = SharedPtr<RichTextLinkDecorator>::TryMake(allocator_);
    if (!label || !icons || !links) {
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
    linkDecorator_ = links.Value();
    style_ = style;
    label_->SetColor(style.color);
    initialized_ = true;
    if (auto tip = InstallToolTip(); !tip) {
        return tip;
    }

    return Rebuild();
}

Result<void> RichText::SetText(const Text& markup) noexcept {
    Text copy = markup.Clone();

    Text previous = Move(text_);
    text_ = Move(copy);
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

    // 말줄임 표지는 기본 글꼴로 만든다 — 글꼴이 바뀌면 표지도 새로 만든다.
    SharedPtr<TextLabel> marker;
    if (label_ && shaper_ && overflow_ != TextOverflow::Clip &&
        !style.font.SameShaping(style_.font)) {
        auto shaped = MakeEllipsisMarker(allocator_, shaper_, style.font);
        if (!shaped) {
            return Result<void>::Failure(shaped.Error());
        }

        marker = Move(shaped.Value());
    }

    const TextStyle previous = style_;
    style_ = style;
    if (label_) {
        label_->SetColor(style.color);
    }

    auto refreshed = Refresh();
    if (!refreshed) {
        style_ = previous;
        if (label_) {
            label_->SetColor(previous.color);
        }
    } else if (marker) {
        label_->SetEllipsisMarker(Move(marker));
    }

    return refreshed;
}

void RichText::SetBaseRun(const RichTextRunStyle& style) noexcept {
    baseRun_ = style;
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

    // 표지 "…"는 셰이퍼로 만든다 — 셰이퍼가 없으면 조용히 Clip이 되지 않게 거절한다.
    if (overflow != TextOverflow::Clip && !shaper_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (overflow != TextOverflow::Clip) {
        auto marker = MakeEllipsisMarker(allocator_, shaper_, style_.font);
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

Result<void> RichText::SetRevealedClusters(Optional<usize> count) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const usize total = ClusterCount();
    const auto shown = [total](Optional<usize> value) noexcept {
        return value ? math::Min(*value, total) : total;
    };
    const usize before = shown(label_->RevealedClusters());
    const usize after = shown(count);
    label_->SetRevealedClusters(count);
    if (before == after) {
        return Result<void>::Success();
    }

    // 인라인 Element의 보이기와 링크 초점 자식의 자리는 배치에서 정한다. 바뀐 범위에 객체나 링크가
    // 있을 때만 다시 배치한다(보통 글자는 레이블만 다시 그린다).
    const usize begin = math::Min(before, after);
    const usize end = math::Max(before, after);
    bool affected = false;
    for (usize i = 0; i < objects_.Size() && !affected; ++i) {
        affected = objects_[i].cluster >= begin && objects_[i].cluster < end;
    }

    if (!links_.IsEmpty()) {
        for (usize c = begin; c < end && c < clusterLinks_.Size() && !affected; ++c) {
            affected = clusterLinks_[c] != MaxSize;
        }
    }

    if (affected) {
        InvalidateArrangement();
    }

    // 다시 숨은 링크에 hover·누름이 남지 않게 한다(툴팁도 닫힌다).
    if (hoveredLink_ != MaxSize && !LinkBounds(hoveredLink_)) {
        SetHoveredLink(MaxSize);
    }

    if (pressedLink_ != MaxSize && !LinkBounds(pressedLink_)) {
        pressedLink_ = MaxSize;
    }

    return Result<void>::Success();
}

Optional<usize> RichText::RevealedClusters() const noexcept {
    return label_ ? label_->RevealedClusters() : Optional<usize>{};
}

usize RichText::ClusterCount() const noexcept {
    return label_ ? label_->ShapedClusters().Size() : 0;
}

bool RichText::IsTextPending() const noexcept {
    return label_ && label_->IsTextPending();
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
    if (style.font) {
        resolved.font.font = *style.font;
    }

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

    if (style.skew) {
        resolved.font.skew = *style.skew;
    }

    resolved.color = style.color;
    resolved.highlight = style.highlight;
    resolved.highlightRadius = style.highlightRadius ? *style.highlightRadius : 0.0f;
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
    if (auto resolved = ResolveSource(source); !resolved) {
        return resolved;
    }

    const uint64 generation = shaper_->ShapingGeneration();
    auto built = RebuildFrom(source.View());
    if (built) {
        shownSource_ = Move(source);
        shownGeneration_ = generation;
    }

    return built;
}

Result<void> RichText::ResolveSource(String& out) const noexcept {
    out.Clear();
    if (!text_.IsValid()) {
        return Result<void>::Success();
    }

    auto resolved = ResolveDisplayText(text_, out);
    if (!resolved && resolved.Error() != ErrorCode::OutOfMemory) {
        return Result<void>::Success();
    }

    return resolved;
}

void RichText::ApplyTextContext(const UiHostServices&) noexcept {
    // 글자를 정한 적이 없어도 빈 줄의 높이는 글꼴을 따르므로 세대를 본다.
    if (!initialized_ || !label_ || !shaper_) {
        return;
    }

    String source(allocator_);
    if (auto resolved = ResolveSource(source); !resolved) {
        Log::Error(LogRichText, "The rich text could not be resolved for its window: {Error}",
                   ErrorCodeName(resolved.Error()));
        RetryPendingText(resolved.Error());
        return;
    }

    // 같은 글자면(번역 없는 문구·같은 번역) 다시 분석하지 않는다. 글꼴 언어가 바뀌었으면(셰이퍼
    // 세대) 같은 글자도 새 언어의 글리프로 다시 만든다(9.3절 LZ3f1).
    const uint64 generation = shaper_->ShapingGeneration();
    if (source.View() == shownSource_.View() && generation == shownGeneration_) {
        return;
    }

    if (auto built = RebuildFrom(source.View()); !built) {
        Log::Error(LogRichText,
                   "The rich text could not be rebuilt for its window language: {Error}",
                   ErrorCodeName(built.Error()));
        return;
    }

    shownSource_ = Move(source);
    shownGeneration_ = generation;
}

Result<void> RichText::RebuildFrom(StringView source) noexcept {
    bool labelTouched = false;
    auto built = BuildFrom(source, labelTouched);
    if (built) {
        return built;
    }

    RetryPendingText(built.Error());
    if (!labelTouched) {
        return built;
    }

    // 레이블만 새 글자이고 나머지(평문·구간·인라인 객체·링크)는 앞 값이다 — 레이블만 앞 값으로 다시
    // 만든다(데코레이터를 다시 부르지 않으므로 앞 인라인 Element와 그 상태가 그대로다).
    if (auto restored = RestoreLabel(); !restored) {
        Log::Error(LogRichText, "The rich text could not restore its previous text: {Error}",
                   ErrorCodeName(restored.Error()));
    }

    return built;
}

void RichText::RetryPendingText(ErrorCode error) noexcept {
    if (shownPending_ && text::IsRetryableFontError(error)) {
        shaper_->RequestReshape();
    }
}

Result<void> RichText::BuildRuns(Span<const Segment> segments, Span<const ResolvedStyle> resolved,
                                 Span<const ObjectRecord> objects,
                                 Array<TextShapeRun>& runs) noexcept {
    // 셰이핑 run: 글꼴이 같은 이웃 글자 구간을 묶고, 객체는 따로다(중앙 정렬 객체는 우선 높이만큼
    // 기준선 위 — 셰이핑 뒤 문단 값으로 고친다).
    // 둥근 바탕의 양 끝에는 옆 글자와의 사이를 둔다(27.8c절). 이어진 같은 바탕은 한 덩어리다.
    const auto isRound = [&](usize index) noexcept {
        return !segments[index].object && resolved[segments[index].index].highlight &&
               resolved[segments[index].index].highlightRadius > 0.0f;
    };
    const auto continues = [&](usize index) noexcept {
        if (index == 0 || index >= segments.Size() || !isRound(index - 1) || !isRound(index)) {
            return false;
        }

        const ResolvedStyle& before = resolved[segments[index - 1].index];
        const ResolvedStyle& after = resolved[segments[index].index];
        return before.highlight == after.highlight &&
               before.highlightRadius == after.highlightRadius;
    };
    for (usize index = 0; index < segments.Size(); ++index) {
        const Segment& segment = segments[index];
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
            run.spaceBefore = isRound(index) && !continues(index) ? RoundHighlightSpace : 0.0f;
            run.spaceAfter = isRound(index) && !continues(index + 1) ? RoundHighlightSpace : 0.0f;
            TextShapeRun* const last = runs.IsEmpty() ? nullptr : &runs[runs.Size() - 1];
            if (last != nullptr && !last->object && last->font == run.font &&
                last->spaceAfter == 0.0f && run.spaceBefore == 0.0f) {
                last->byteEnd = run.byteEnd;
                last->spaceAfter = run.spaceAfter;
                continue;
            }
        }

        if (auto added = runs.TryPushBack(run); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RichText::ShapeLabel(StringView plain, Span<const TextShapeRun> runs,
                                  const FontStyle& defaultFont,
                                  Span<ObjectRecord> objects) noexcept {
    Result<void> shaped = Result<void>::Success();
    if (plain.IsEmpty()) {
        shaped = shaper_->ShapeEmptyLine(allocator_, *label_, defaultFont);
    } else {
        shaped = shaper_->ShapeRuns(allocator_, *label_, plain, runs, {.defaultFont = defaultFont});
    }

    if (!shaped) {
        Log::Warning(LogRichText, "Rich text could not be shaped: {Error}",
                     ErrorCodeName(shaped.Error()));
        return shaped;
    }

    // 글꼴을 기다리는 동안에는 객체의 자리가 없다(Arrange가 숨긴다). 준비되면 다시 만든다.
    if (label_->IsTextPending()) {
        for (ObjectRecord& object : objects) {
            object.cluster = MaxSize;
        }

        return Result<void>::Success();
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

    return Result<void>::Success();
}

Result<void> RichText::RestoreLabel() noexcept {
    // 앞 글자가 글꼴을 기다리던 것이면 그 상태로 돌린다(장식과 링크 표도 비어 있다). 세대를
    // 기억하지 않았으므로 다음 문구 적용이 다시 만든다.
    if (shownPending_) {
        Array<SharedPtr<FontUse>> uses = label_->TakeFontUses();
        auto pending = label_->SetPendingText(plain_.View());
        // 실패하면 레이블은 새 글자 그대로이므로 그 글꼴의 사용권도 그대로여야 한다.
        label_->HoldFontUses(Move(uses));
        if (pending) {
            InvalidateLayout();
        }

        return pending;
    }

    Array<TextShapeRun> runs(allocator_);
    auto restored = BuildRuns(segments_.View(), resolved_.View(), objects_.View(), runs);
    if (restored) {
        restored = ShapeLabel(plain_.View(), runs.View(), shownFont_, objects_.View());
    }

    if (restored) {
        restored = label_->SetDecorations(baseDecorations_.View());
    }

    if (restored) {
        // hover·초점 링크의 실선과 선택 바탕을 다시 입힌다(레이블이 셰이핑 때 지웠다).
        UpdateDecorations();
        UpdateSelectionPaint();
        InvalidateLayout();
    }

    return restored;
}

Result<void> RichText::BuildFrom(StringView source, bool& labelTouched) noexcept {
    RichTextMarkup markup(allocator_);
    if (auto parsed = markup.Parse(source); !parsed) {
        return parsed;
    }

    // 태그마다 판정한다(연 순서 — 부모가 먼저다): 앱 데코레이터 → 아이콘 → 스타일 집합 → 알 수
    // 없음.
    const auto tags = markup.Tags();
    Array<RichTagMode> modes(allocator_);
    Array<RichTextRunStyle> composed(allocator_);
    Array<bool> insideObject(allocator_);
    Array<usize> tagObjects(allocator_);
    // 태그마다 자신이나 가장 가까운 조상 링크 번호다(없으면 MaxSize).
    Array<usize> tagLinks(allocator_);
    Array<ObjectRecord> objects(allocator_);
    Array<LinkRecord> links(allocator_);
    String altText(allocator_);
    for (usize i = 0; i < tags.Size(); ++i) {
        const RichTextMarkup::Tag& tag = tags[i];
        const bool hasParent = tag.parent != RichTextMarkup::NoParent;
        const RichTextRunStyle parent = hasParent ? composed[tag.parent] : baseRun_;
        const bool hidden =
            hasParent && (modes[tag.parent] == RichTagMode::Object || insideObject[tag.parent]);
        RichTagMode mode = RichTagMode::Unknown;
        RichTextRunStyle own{};
        usize objectIndex = 0;
        usize linkIndex = hasParent ? tagLinks[tag.parent] : MaxSize;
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

            if (!decorator && linkDecorator_->Supports(view)) {
                decorator = linkDecorator_.Get();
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
                    // 링크: 바깥 + Hyperlink + style 속성의 집합 스타일 + 데코레이터 style(27.7절).
                    if (decoration.Value().link) {
                        RichTextRunStyle linkStyle{};
                        if (const RichTextRunStyle* hyperlink = styles_.Find(HyperlinkStyleName)) {
                            linkStyle = *hyperlink;
                        }

                        if (const Optional<StringView> named = view.Attribute(LinkStyleAttribute)) {
                            if (const RichTextRunStyle* found = styles_.Find(*named)) {
                                linkStyle = linkStyle.Overlaid(*found);
                            } else {
                                WarnOnce(*named, "unknown link style, link kept without it");
                            }
                        }

                        own = linkStyle.Overlaid(own);
                        linkIndex = links.Size();
                        if (auto added = AddLink(view, links); !added) {
                            return added;
                        }
                    }
                } else if (!validObject) {
                    Log::Warning(LogRichText,
                                 "Rich text tag <{Name}> gave an inline object without content",
                                 view.Name());
                } else {
                    const RichTextDecoration& value = decoration.Value();
                    if (value.kind == RichTextObjectKind::Element) {
                        // 첫 배치의 줄 폭에 들어가도록 먼저 잰다(UE FSlateWidgetRun의
                        // SlatePrepass). 붙은 뒤 크기가 달라지면 Arrange가 고친다.
                        const float scale =
                            MeasuredLayoutScale() > 0 ? MeasuredLayoutScale() : 1.0f;
                        if (auto measured = value.element->Prepass(scale); !measured) {
                            return measured;
                        }
                    }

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
        // 짝 없는 기울임 경고는 기울임이나 굵기를 정한 태그에서만 한다(자손 태그 이름으로 다시
        // 남기지 않는다).
        if ((own.italic || own.typeface) && merged.italic && *merged.italic) {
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

        if (stored) {
            stored = tagLinks.TryPushBack(linkIndex);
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
            auto added =
                resolved.TryPushBack(Resolve(tag == tags.Size() ? baseRun_ : composed[tag]));
            if (!added) {
                return Result<usize>::Failure(added.Error());
            }

            tagResolved[tag] = resolved.Size() - 1;
        }

        return Result<usize>::Success(tagResolved[tag]);
    };
    const auto pushSegment = [&](bool object, usize index, usize link) noexcept -> Result<void> {
        const usize end = plain.View().ByteCount();
        if (!object && !segments.IsEmpty() && !segments[segments.Size() - 1].object &&
            segments[segments.Size() - 1].index == index &&
            segments[segments.Size() - 1].link == link) {
            segments[segments.Size() - 1].end = end;
            return Result<void>::Success();
        }

        return segments.TryPushBack({end, object, index, link});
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
                appended = pushSegment(true, tagObjects[i], tagLinks[i]);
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
            appended = pushSegment(false, index.Value(),
                                   innermost == tags.Size() ? MaxSize : tagLinks[innermost]);
        }

        if (!appended) {
            return appended;
        }
    }

    Array<TextShapeRun> runs(allocator_);
    if (auto made = BuildRuns(segments.View(), resolved.View(), objects.View(), runs); !made) {
        return made;
    }

    // 접근 글자: 객체 자리를 alt로 바꾼 원문이다. 레이블을 바꾸기 전에 만든다(할당 실패면 레이블·
    // 링크가 앞 마크업 그대로 남는다).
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

    // 링크 접근 글자: 링크가 가장 안쪽인 구간의 원문이다(객체는 alt — 27.7절).
    usize segmentBegin = 0;
    for (const Segment& segment : segments) {
        if (segment.link < links.Size()) {
            const StringView part =
                segment.object ? altText.View().SliceBytes(objects[segment.index].altOffset,
                                                           objects[segment.index].altLength)
                               : plain.View().SliceBytes(segmentBegin, segment.end - segmentBegin);
            if (auto appended = links[segment.link].text.TryAppend(part); !appended) {
                return appended;
            }
        }

        segmentBegin = segment.end;
    }

    labelTouched = true;
    if (auto shaped = ShapeLabel(plain.View(), runs.View(), style_.font, objects.View()); !shaped) {
        return shaped;
    }

    const auto clusters = label_->ShapedClusters();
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

    // 링크 글자는 점선 밑줄이다(hover·초점이면 UpdateDecorations가 실선으로 바꾼다). 링크 안
    // 객체에는 긋지 않는다.
    Array<usize> clusterLinks(allocator_);
    if (auto sized = clusterLinks.TryResize(clusters.Size()); !sized) {
        return sized;
    }

    usize segment = 0;
    usize clusterStart = 0;
    for (usize c = 0; c < clusters.Size(); ++c) {
        while (segment + 1 < segments.Size() && segments[segment].end <= clusterStart) {
            ++segment;
        }

        clusterLinks[c] = segments.IsEmpty() ? MaxSize : segments[segment].link;
        if (!segments.IsEmpty() && !segments[segment].object) {
            const ResolvedStyle& style = resolved[segments[segment].index];
            LabelDecoration& decor = decorations[c];
            decor.color = style.color;
            decor.highlight = style.highlight;
            decor.highlightRadius = style.highlightRadius;
            decor.underline = style.underline ? LabelUnderline::Solid : LabelUnderline::None;
            if (clusterLinks[c] != MaxSize) {
                decor.underline = LabelUnderline::Dotted;
            }

            decor.strikeThrough = style.strikeThrough;
        }

        clusterStart = clusters[c].byteEnd;
    }

    Array<LabelDecoration> baseDecorations(allocator_);
    if (auto copied = baseDecorations.TryAppend(decorations.View()); !copied) {
        return copied;
    }

    if (auto decorated = label_->SetDecorations(decorations.View()); !decorated) {
        return decorated;
    }

    // 자식 교체: 앞 인라인 Element·링크 초점 자식을 떼고 새 것을 붙인다(순서: 레이블 → 인라인
    // Element → 초점 자식 — HitTestChildren이 끝의 초점 자식을 뺀다).
    // 키보드로 연 링크의 콜백이 글자를 바꿔도 자리를 잃지 않게, 초점을 쥔 링크 번호를 기억했다가
    // 같은 번호의 새 초점 자식으로 옮긴다.
    usize focusedLink = MaxSize;
    uint32 focusedUser = 0;
    for (usize i = 0; i < links_.Size(); ++i) {
        if (links_[i].target && links_[i].target->HasFocus()) {
            focusedLink = i;
            focusedUser = links_[i].target->FocusUser();
            break;
        }
    }

    Application* application = focusedLink != MaxSize ? Application::Find(*this) : nullptr;
    const FocusCause focusedCause =
        application ? application->GetFocusCause(focusedUser) : FocusCause::Direct;
    DetachLinkTargets();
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

    for (const LinkRecord& link : links) {
        if (auto added = Element::TryAddChild(link.target); !added) {
            Log::Warning(LogRichText,
                         "A rich text link focus target could not be attached: {Error}",
                         ErrorCodeName(added.Error()));
        }
    }

    // 글자가 그대로면(글꼴의 언어나 스타일만 바뀌었다) 구간의 자리도 그대로 맞는다.
    const bool keepsRanges = plain_.View() == plain.View();
    plain_ = Move(plain);
    accessible_ = Move(accessible);
    altText_ = Move(altText);
    resolved_ = Move(resolved);
    segments_ = Move(segments);
    objects_ = Move(objects);
    links_ = Move(links);
    clusterLinks_ = Move(clusterLinks);
    baseDecorations_ = Move(baseDecorations);
    shownFont_ = style_.font;
    shownPending_ = label_->IsTextPending();
    // 마크업을 바꾸면 hover·누름을 지운다(툴팁도 다시 단다 — 앞 링크의 툴팁이 남지 않게).
    hoveredLink_ = MaxSize;
    pressedLink_ = MaxSize;
    if (!keepsRanges) {
        highlights_.Clear();
        colors_.Clear();
    } else if (!highlights_.IsEmpty() || !colors_.IsEmpty()) {
        UpdateDecorations();
    }

    // 선택도 지운다(레이블은 SetShapedText가 이미 지웠다 — 27.8절).
    selecting_ = false;
    selectionAnchor_ = 0;
    selectionCaret_ = 0;
    UpdateSelectionPaint();
    if (auto tip = InstallToolTip(); !tip) {
        Log::Warning(LogRichText, "The rich text link tooltip could not be reset: {Error}",
                     ErrorCodeName(tip.Error()));
    }

    // 장식 표를 바꾼 뒤에 옮긴다(초점 링크의 실선 밑줄이 새 표에 입혀진다).
    if (application && focusedLink < links_.Size()) {
        if (auto moved =
                application->SetFocus(focusedUser, links_[focusedLink].target, focusedCause);
            !moved) {
            Log::Warning(LogRichText, "The rich text link focus could not be kept: {Error}",
                         ErrorCodeName(moved.Error()));
        }
    }

    InvalidateLayout();
    return Result<void>::Success();
}

Optional<Box2<float>> RichText::ObjectBounds(usize index) const noexcept {
    if (index >= objects_.Size() || !label_ || objects_[index].cluster == MaxSize) {
        return {};
    }

    const ObjectRecord& object = objects_[index];
    const auto clusters = label_->ShapedClusters();
    if (object.cluster >= clusters.Size() || !label_->IsClusterRevealed(object.cluster)) {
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

AccessibleRole RichText::GetAccessibleRole() const noexcept {
    return AccessibleRole::Text;
}

Text RichText::DefaultAccessibleText() const noexcept {
    return Text::FromValue(accessible_.View());
}

Result<void> RichText::TryAddChild(const SharedPtr<Element>&) noexcept {
    // 자식은 레이블과 데코레이터가 준 인라인 Element뿐이다.
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Vec2 RichText::ComputeDesiredSize(float) const noexcept {
    return label_ ? label_->GetDesiredSize() : Vec2{};
}

Vec2 RichText::MeasureText(float width, Optional<text::TextWrapPolicy> policy) const noexcept {
    return label_ ? label_->MeasureText(width, policy) : Vec2{};
}

Vec2 RichText::MeasureForWidth(float width) noexcept {
    return label_ ? label_->MeasureForWidth(width) : Vec2{};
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
        ObjectRecord& object = objects_[i];
        if (!object.element) {
            continue;
        }

        // 숨은 객체(말줄임·아직 드러나지 않음)는 크기 0으로 놓고 Hidden으로 둔다 — 그리지도
        // 누르지도 않고 Tab 수집에서도 빠진다(27.9절). 크기만 0이면 안쪽 글자가 원점에 그려진다.
        // 다시 보이면 원래 보이기 값으로 되돌린다.
        const Optional<Box2<float>> bounds = ObjectBounds(i);
        if (!bounds && !object.hiddenVisibility) {
            object.hiddenVisibility = object.element->GetVisibility();
            object.element->SetVisibility(Visibility::Hidden);
        } else if (bounds && object.hiddenVisibility) {
            object.element->SetVisibility(*object.hiddenVisibility);
            object.hiddenVisibility = Optional<Visibility>{};
        }

        const Vec2 origin = bounds ? bounds->min : Vec2{};
        const Vec2 size = bounds ? bounds->max - bounds->min : Vec2{};
        arranged = object.element->ArrangeIfNeeded(
            geometry.MakeChild(size, {1, 0, 0, 1, origin.x, origin.y}, {}, {}));
    }

    // 문맥 메뉴 자리 anchor는 열린 동안만 자식이다(원점·크기 0 — 메뉴는 OpenAt 지점에 연다).
    if (arranged && contextAnchor_ && contextAnchor_->Parent() == this) {
        arranged =
            contextAnchor_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    // 링크 초점 자식은 첫 보이는 조각 자리다(숨은 링크는 크기 0이고 초점을 받지 않는다).
    for (usize i = 0; arranged && i < links_.Size(); ++i) {
        const Optional<Box2<float>> bounds = LinkBounds(i);
        const Vec2 origin = bounds ? bounds->min : Vec2{};
        const Vec2 size = bounds ? bounds->max - bounds->min : Vec2{};
        links_[i].target->SetShown(static_cast<bool>(bounds));
        arranged = links_[i].target->ArrangeIfNeeded(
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

    return PaintLinkFocus(list, layer);
}

} // namespace rocks::ui
