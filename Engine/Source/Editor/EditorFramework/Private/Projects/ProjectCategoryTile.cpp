#include "ProjectCategoryTile.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 행 안 여백(UE STableRow Padding 2)과 이름의 왼쪽·아래 여백(18,8)이다.
constexpr float CategoryPadding = 2.0f;
constexpr Vec2 CategoryNameInset{18.0f, 8.0f};
constexpr float CategoryNameWrapWidth = 250.0f;
constexpr float CategoryRadius = 4.0f;
constexpr float CategoryOutlineWidth = 1.0f;
// 이름 글(UE HeadingExtraSmall)과 색, 그림자다.
constexpr ui::FontStyle CategoryNameFont{.typeface = ui::Typeface::BoldCondensed, .size = 15.0f};
constexpr LinearColor CategoryNameColor{1, 1, 1, 0.9f};
constexpr Vec2 CategoryNameShadowOffset{1, 1};
constexpr LinearColor CategoryNameShadowColor{0, 0, 0, 0.75f};

} // namespace

ProjectCategoryTile::ProjectCategoryTile(Allocator& allocator,
                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

ProjectCategoryTile::~ProjectCategoryTile() noexcept = default;

Result<void> ProjectCategoryTile::Initialize() noexcept {
    if (name_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    ui::TextLabel& name = *label.Value();
    name.SetVisibility(ui::Visibility::HitTestInvisible);
    name.SetColor(CategoryNameColor);
    Result<void> built = name.SetTransformPolicy(ui::TextTransformPolicy::ToUpper);
    if (built) {
        built = name.SetLayoutOptions(CategoryNameWrapWidth, text::TextAlignment::Left, true);
    }

    if (built) {
        built = name.SetParagraphStyle({}, CategoryNameShadowOffset, CategoryNameShadowColor);
    }

    if (built) {
        built = TryAddChild(label.Value());
    }

    if (built) {
        name_ = label.Value();
    }

    return built;
}

Result<void> ProjectCategoryTile::Bind(const Text& name, ui::VectorImageKey picture) noexcept {
    if (!name_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    picture_ = picture;
    InvalidateLayout();
    InvalidatePaint();
    auto bound = name_->BindText(name, shaper_, CategoryNameFont);
    if (!bound) {
        Log::Warning(LogEditorFramework, "A project category name could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }

    return bound;
}

void ProjectCategoryTile::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

Vec2 ProjectCategoryTile::ComputeDesiredSize(float) const noexcept {
    return {ProjectCategoryTileWidth, ProjectCategoryTileHeight};
}

Result<void> ProjectCategoryTile::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!name_) {
        return Result<void>::Success();
    }

    const Vec2 size = name_->MeasureText(CategoryNameWrapWidth);
    const float top = geometry.size.y - CategoryPadding - CategoryNameInset.y - size.y;
    return name_->ArrangeIfNeeded(
        geometry.MakeChild({CategoryNameWrapWidth, size.y},
                           {1, 0, 0, 1, CategoryPadding + CategoryNameInset.x, top}, {}, {}));
}

Result<void> ProjectCategoryTile::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Geometry& geometry = GetGeometry();
    const Vec2 size{geometry.size.x - 2 * CategoryPadding, geometry.size.y - 2 * CategoryPadding};
    const ui::Geometry area =
        geometry.MakeChild(size, {1, 0, 0, 1, CategoryPadding, CategoryPadding}, {}, {});
    const LinearColor tint{1, 1, 1, 1};
    Result<void> painted = Result<void>::Success();
    if (!picture_.IsNull()) {
        const ui::StyleBrush picture = ui::StyleBrush::Svg(picture_, size, ui::ThemeSlot::White);
        painted =
            list.TryAddBrush(area, picture.Resolve(list.Theme(), list.ColorContext()), tint, layer);
    }

    const bool hovered = hoverCount_ != 0;
    if (!painted || (!hovered && !selected_)) {
        return painted;
    }

    // UE ProjectBrowser.ProjectTile.HoverBorder·SelectedBorder·SelectedHoverBorder다.
    ui::ThemeSlot tone = ui::ThemeSlot::Hover;
    if (selected_) {
        tone = hovered ? ui::ThemeSlot::PrimaryHover : ui::ThemeSlot::Primary;
    }

    ui::StyleBrush outline =
        ui::StyleBrush::RoundedBox(tone, CategoryRadius, tone, CategoryOutlineWidth);
    outline.fill = ui::ColorRef::Specified(LinearColor{0, 0, 0, 0});
    return list.TryAddBrush(area, outline.Resolve(list.Theme(), list.ColorContext()), tint,
                            layer + 1);
}

void ProjectCategoryTile::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void ProjectCategoryTile::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
