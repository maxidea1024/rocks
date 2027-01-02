#include "ProjectsRow.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 행 안 여백과 두 줄·두 칸 사이 간격이다(Element Tree·Outliner 행과 같은 칸 간격).
constexpr float ProjectsRowPadding = 8.0f;
constexpr float ProjectsRowLineGap = 2.0f;
constexpr float ProjectsRowCellGap = 8.0f;

Result<void> PlaceProjectsCell(ui::TextLabel& label, const ui::Geometry& row, float x, float y,
                               float width) noexcept {
    const float height = label.GetDesiredSize().y;
    return label.ArrangeIfNeeded(
        row.MakeChild({width > 0 ? width : 0.0f, height}, {1, 0, 0, 1, x, y}, {}, {}));
}

} // namespace

ProjectsRow::ProjectsRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

ProjectsRow::~ProjectsRow() noexcept = default;

Result<void> ProjectsRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    SharedPtr<ui::TextLabel>* labels[] = {&name_, &opened_, &path_};
    for (SharedPtr<ui::TextLabel>* slot : labels) {
        auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
        // 행보다 긴 글은 말줄임한다. 깊은 경로는 앞뒤가 모두 보이게 가운데를 줄인다.
        const ui::TextOverflow overflow =
            slot == &path_ ? ui::TextOverflow::Middle : ui::TextOverflow::End;
        if (auto ellipsis = ui::EnableEllipsis(*label.Value(), allocator_, shaper_,
                                               ui::NormalFontSize, overflow);
            !ellipsis) {
            return ellipsis;
        }

        if (auto added = TryAddChild(label.Value()); !added) {
            return added;
        }

        *slot = label.Value();
    }

    initialized_ = true;
    return Result<void>::Success();
}

Result<void> ProjectsRow::Bind(ui::TableItem item, const Content& content) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    missing_ = content.missing;
    // 없는 경로의 행은 모두 흐리다. 있으면 시각·경로만 흐리다(이름이 먼저 눈에 든다).
    // 이름은 목록이 물려준 색을 따른다(고르면 밝아진다).
    const ui::ColorRef dim = ui::ColorRef{ui::ColorSource::SubduedForeground};
    const ui::ColorRef normal{ui::ColorSource::Foreground};
    name_->SetColor(missing_ ? dim : normal);
    opened_->SetColor(dim);
    path_->SetColor(dim);
    Result<void> bound = ui::BindPlainLabel(*name_, shaper_, content.name, ui::NormalFontSize);
    if (bound) {
        bound = ui::BindPlainLabel(*opened_, shaper_, content.opened, ui::NormalFontSize);
    }

    if (bound) {
        bound = ui::BindPlainLabel(*path_, shaper_, content.path, ui::NormalFontSize);
    }

    if (!bound) {
        Log::Warning(LogEditorFramework, "Projects row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    InvalidatePaint();
    return bound;
}

Vec2 ProjectsRow::ComputeDesiredSize(float) const noexcept {
    return {0, ProjectsRowHeight};
}

Result<void> ProjectsRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    // 윗줄: 이름(남는 폭) + 오른쪽 끝 시각. 아랫줄: 경로(행 폭).
    const float inner = geometry.size.x - 2 * ProjectsRowPadding;
    const float openedWidth = opened_->GetDesiredSize().x;
    const float nameHeight = name_->GetDesiredSize().y;
    const float pathHeight = path_->GetDesiredSize().y;
    const float top = (geometry.size.y - nameHeight - ProjectsRowLineGap - pathHeight) * 0.5f;
    const float openedX = geometry.size.x - ProjectsRowPadding - openedWidth;
    auto arranged = PlaceProjectsCell(*name_, geometry, ProjectsRowPadding, top,
                                      openedX - ProjectsRowCellGap - ProjectsRowPadding);
    if (arranged) {
        arranged = PlaceProjectsCell(*opened_, geometry, openedX, top, openedWidth);
    }

    if (arranged) {
        arranged = PlaceProjectsCell(*path_, geometry, ProjectsRowPadding,
                                     top + nameHeight + ProjectsRowLineGap, inner);
    }

    return arranged;
}

} // namespace rocks::editor
