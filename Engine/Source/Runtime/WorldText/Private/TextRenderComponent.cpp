#include "TextFontShared.h"
#include "TextRenderContent.h"
#include "TextRenderDrawnMesh.h"
#include "WorldTextLog.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Font/EngineFontAssets.h>
#include <Font/Font.generated.h>
#include <Font/FontBoundsData.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <World/ComponentAssetBoundsSource.h>
#include <World/World.h>
#include <WorldText/TextRenderComponent.generated.h>
#include <WorldText/TextRenderComponent.h>
#include <WorldText/TextRenderSubsystem.h>

// 월드 글자의 값과 글 배치, 경계다(Docs/Design/Font 18.3–18.5절). 글꼴 읽기는
// TextRenderComponentFont.cpp, 장면에 넣기는 TextRenderComponentDrawing.cpp에 있다.
namespace rocks {

namespace {

double FiniteOr(float value, float fallback) noexcept {
    return static_cast<double>(math::IsFinite(value) ? value : fallback);
}

PrebakedTextAlignment LayoutAlignment(TextRenderHorizontalAlignment alignment) noexcept {
    switch (alignment) {
    case TextRenderHorizontalAlignment::Left:
        return PrebakedTextAlignment::Left;
    case TextRenderHorizontalAlignment::Center:
        return PrebakedTextAlignment::Center;
    case TextRenderHorizontalAlignment::Right:
        return PrebakedTextAlignment::Right;
    }

    return PrebakedTextAlignment::Left;
}

void ClearContent(detail::TextRenderContent& content) noexcept {
    content.resolved.Clear();
    content.runs.Clear();
    content.bounds = Box<double>::Empty();
    content.layout.quads.Clear();
    content.layout.size = Vec2{};
    content.layout.lineHeight = 0.0f;
    content.layout.lineCount = 0;
}

} // namespace

TextRenderComponent::TextRenderComponent(Allocator& allocator) noexcept
    : MeshComponent(allocator), text_(Loc("WorldText.DefaultText", "Text")), font_(allocator),
      allocator_(&allocator) {
    // UE UTextRenderComponent의 생성자와 같다.
    castShadow_ = false;
    useAsOccluder_ = false;
    canEverAffectNavigation_ = false;
    generateOverlapEvents_ = false;
    // 경로가 빈 값이라 할당하지 않는다.
    (void)font_.TryAssign(EngineTextFontId, StringView());
}

TextRenderComponent::~TextRenderComponent() noexcept = default;

void TextRenderComponent::SetText(const Text& text) noexcept {
    ChangeField(&TextRenderComponent::AssignText, text);
}

Result<void>
TextRenderComponent::SetTextMaterial(const SoftObjectRef<MaterialBase>& material) noexcept {
    return SetMaterial(0, material);
}

void TextRenderComponent::SetHorizontalAlignment(TextRenderHorizontalAlignment alignment) noexcept {
    ChangeField(&TextRenderComponent::AssignHorizontalAlignment, alignment);
}

void TextRenderComponent::SetVerticalAlignment(TextRenderVerticalAlignment alignment) noexcept {
    ChangeField(&TextRenderComponent::AssignVerticalAlignment, alignment);
}

void TextRenderComponent::SetTextColor(Color color) noexcept {
    ChangeField(&TextRenderComponent::AssignTextColor, color);
}

Result<void> TextRenderComponent::SetXScale(float scale) noexcept {
    return math::IsFinite(scale) ? AssignXScale(scale)
                                 : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> TextRenderComponent::SetYScale(float scale) noexcept {
    return math::IsFinite(scale) ? AssignYScale(scale)
                                 : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> TextRenderComponent::SetWorldSize(float size) noexcept {
    return math::IsFinite(size) ? AssignWorldSize(size)
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> TextRenderComponent::SetHorizontalSpacing(float spacing) noexcept {
    return math::IsFinite(spacing) ? AssignHorizontalSpacing(spacing)
                                   : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> TextRenderComponent::SetVerticalSpacing(float spacing) noexcept {
    return math::IsFinite(spacing) ? AssignVerticalSpacing(spacing)
                                   : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Vec3d TextRenderComponent::TextLocalSize() const noexcept {
    const detail::TextRenderContent* const content = Content();
    return content == nullptr ? Vec3d{}
                              : Vec3d(0.0, static_cast<double>(content->layout.size.x),
                                      static_cast<double>(content->layout.size.y));
}

Vec3d TextRenderComponent::TextWorldSize() const noexcept {
    ComponentBounds local;
    local.boxExtent = TextLocalSize() * 0.5;
    local.sphereRadius = local.boxExtent.Length();
    return TransformComponentBounds(local, WorldMatrix()).boxExtent * 2.0;
}

Text TextRenderComponent::ScriptText() const noexcept {
    return text_.Clone();
}

LinearColor TextRenderComponent::ScriptTextColor() const noexcept {
    return textColor_.ReinterpretAsLinear();
}

void TextRenderComponent::ScriptSetTextColor(const LinearColor& color) noexcept {
    SetTextColor(color.QuantizeRound());
}

void TextRenderComponent::OnLanguageChanged() noexcept {
    // 낡은 글은 다시 놓을 때 새 언어로 푼다. 글꼴이 없으면 놓은 글이 없다.
    if (contentStale_ || !content_ || !loadedFont_) {
        return;
    }

    String resolved(*allocator_);
    if (auto done = ResolveContent(resolved);
        !done || resolved.View() != content_->resolved.View()) {
        InvalidateContent();
    }
}

bool TextRenderComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    if (!loadedFont_) {
        return false;
    }

    const detail::TextRenderContent* const content = Content();
    local = content != nullptr ? ContentBounds(*content) : ComponentBounds{};
    return true;
}

bool TextRenderComponent::TryLocalBoundsFromAssets(ComponentAssetBoundsSource& source,
                                                   ComponentBounds& local) const noexcept {
    // 읽은 글꼴이 지금 글꼴이면 그것으로 셈한다. 하위 객체 경로는 읽지 않는 글꼴이다.
    if (font_.IsNull() || font_.objectPath.ByteCount() != 0 || (loadedFont_ && !IsFontPending())) {
        return false;
    }

    const auto* const font =
        static_cast<const FontBoundsData*>(source.FindData(font_.asset, GeneratedType<Font>::Id()));
    if (font == nullptr) {
        return false;
    }

    // 놓을 수 없는 글은 읽은 뒤에도 크기가 없다(Content).
    detail::TextRenderContent content(*allocator_);
    if (auto laid = LayContent(font->metrics, content); !laid) {
        ReportProblem(layoutProblemReported_, "its text could not be laid out", laid.Error());
        local = {};
        return true;
    }

    local = ContentBounds(content);
    return true;
}

ComponentBounds
TextRenderComponent::ContentBounds(const detail::TextRenderContent& content) const noexcept {
    ComponentBounds local;
    if (content.layout.lineCount == 0) {
        return local;
    }

    local.origin = content.bounds.Center();
    // boundsScale은 UE처럼 크기에만 곱한다.
    local.boxExtent = content.bounds.HalfExtents() * static_cast<double>(boundsScale_);
    local.sphereRadius = local.boxExtent.Length();
    return local;
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> TextRenderComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<TextRenderComponent>;
    // 유한하지 않은 값은 기본값으로 돌린다. 놓을 때도 기본값으로 읽는다.
    if (field == Type::NotifyId<&TextRenderComponent::xScale_>() && !math::IsFinite(xScale_)) {
        return AssignXScale(1.0f);
    }

    if (field == Type::NotifyId<&TextRenderComponent::yScale_>() && !math::IsFinite(yScale_)) {
        return AssignYScale(1.0f);
    }

    if (field == Type::NotifyId<&TextRenderComponent::worldSize_>() &&
        !math::IsFinite(worldSize_)) {
        return AssignWorldSize(DefaultWorldSize);
    }

    if (field == Type::NotifyId<&TextRenderComponent::horizontalSpacing_>() &&
        !math::IsFinite(horizontalSpacing_)) {
        return AssignHorizontalSpacing(0.0f);
    }

    if (field == Type::NotifyId<&TextRenderComponent::verticalSpacing_>() &&
        !math::IsFinite(verticalSpacing_)) {
        return AssignVerticalSpacing(0.0f);
    }

    return MeshComponent::SettleEditedField(field);
}
#endif

void TextRenderComponent::OnContentAssigned() noexcept {
    InvalidateContent();
}

void TextRenderComponent::InvalidateContent() noexcept {
    contentStale_ = true;
    InvalidateBounds();
    if (IsRegistered() && !RequestRefresh()) {
        MarkRenderStateDirtyIfPresent();
    }
}

bool TextRenderComponent::RequestRefresh() noexcept {
    if (!refreshRequested_) {
        auto* const texts = GetWorld().GetSubsystem<TextRenderSubsystem>();
        refreshRequested_ = texts != nullptr && texts->RequestRefresh(Handle()).IsOk();
    }

    return refreshRequested_;
}

const detail::TextRenderContent* TextRenderComponent::Content() const noexcept {
    if (!contentStale_) {
        return content_.Get();
    }

    if (!content_) {
        auto made = UniquePtr<detail::TextRenderContent>::TryMake(*allocator_, *allocator_);
        if (!made) {
            ReportProblem(layoutProblemReported_, "its content could not be allocated",
                          made.Error());
            return nullptr;
        }

        content_ = Move(made.Value());
    }

    ++contentRevision_;
    ClearContent(*content_);
    const Result<void> laid =
        loadedFont_ ? LayContent(loadedFont_->metrics, *content_) : Result<void>::Success();
    if (!laid) {
        ClearContent(*content_);
        // 메모리가 모자란 글은 다음에 다시 놓는다. 나머지는 값이 바뀌어야 달라진다.
        contentStale_ = laid.Error() == ErrorCode::OutOfMemory;
        ReportProblem(layoutProblemReported_, "its text could not be laid out", laid.Error());
        return content_.Get();
    }

    contentStale_ = false;
    layoutProblemReported_ = false;
    return content_.Get();
}

Result<void> TextRenderComponent::LayContent(const PrebakedFontMetrics& metrics,
                                             detail::TextRenderContent& content) const noexcept {
    if (!(metrics.Height() > 0.0f)) {
        return Result<void>::Success();
    }

    if (auto resolved = ResolveContent(content.resolved); !resolved) {
        return resolved;
    }

    // 뒤집기는 메시가 한다(Placement).
    const double size = math::Abs(FiniteOr(worldSize_, DefaultWorldSize)) / metrics.Height();
    const double scaleX = size * math::Abs(FiniteOr(xScale_, 1.0f));
    const double scaleY = size * math::Abs(FiniteOr(yScale_, 1.0f));
    constexpr double MaxScale = static_cast<double>(NumericLimits<float>::Max());
    if (scaleX > MaxScale || scaleY > MaxScale) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    PrebakedTextOptions options;
    options.scale = Vec2(static_cast<float>(scaleX), static_cast<float>(scaleY));
    // 0으로 줄인 글은 그리지 않는다.
    if (content.resolved.IsEmpty() || !(options.scale.x > 0.0f) || !(options.scale.y > 0.0f)) {
        return Result<void>::Success();
    }

    options.horizontalSpacing = static_cast<float>(FiniteOr(horizontalSpacing_, 0.0f));
    options.verticalSpacing = static_cast<float>(FiniteOr(verticalSpacing_, 0.0f));
    options.alignment = LayoutAlignment(horizontalAlignment_);
    options.lineBreaks = PrebakedLineBreaks::NewLinesAndBreakTag;
    if (auto laid = LayPrebakedText(metrics, content.resolved.View(), options, content.layout);
        !laid) {
        return laid;
    }

    // 놓은 글이 유한해도 세로 정렬이 옮긴 자리는 넘칠 수 있다.
    content.bounds = detail::TextRenderBounds(content.layout, options.alignment, Placement());
    if (content.layout.lineCount != 0 &&
        (!content.bounds.min.IsFinite() || !content.bounds.max.IsFinite())) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    return detail::CollectTextRenderRuns(content.layout.quads.View(), content.runs);
}

void TextRenderComponent::ReportProblem(bool& reported, const char* problem,
                                        ErrorCode error) const noexcept {
    if (reported) {
        return;
    }

    reported = true;
    Log::Warning(LogWorldText, "Text render component #{Slot} is not drawn: {Problem} ({Error})",
                 Handle().slot, problem, ErrorCodeName(error));
}

detail::TextRenderPlacement TextRenderComponent::Placement() const noexcept {
    const double size = FiniteOr(worldSize_, DefaultWorldSize);
    detail::TextRenderPlacement placement;
    placement.verticalAlignment = verticalAlignment_;
    placement.color = textColor_;
    // 부호만 견준다. 곱은 작은 값에서 0이 된다.
    placement.flipsHorizontally = (size < 0.0) != (FiniteOr(xScale_, 1.0f) < 0.0);
    placement.flipsVertically = (size < 0.0) != (FiniteOr(yScale_, 1.0f) < 0.0);
    return placement;
}

Result<void> TextRenderComponent::ResolveContent(String& out) const noexcept {
    out.Clear();
    if (text_.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto* const texts = HasWorld() ? GetWorld().GetSubsystem<TextRenderSubsystem>() : nullptr;
    const TextContextSnapshot context =
        texts != nullptr
            ? texts->Context()
            : TextRenderSubsystem::ContextFor(HasWorld() ? GetWorld().Kind() : WorldKind::Inactive);
    auto resolved = ResolveText(text_, context);
    return resolved ? out.TryAssign(resolved.Value().value.View())
                    : Result<void>::Failure(resolved.Error());
}

} // namespace rocks
