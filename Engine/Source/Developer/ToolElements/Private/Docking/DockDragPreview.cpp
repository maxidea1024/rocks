#include <ToolElements/Docking/DockManager.h>

namespace rocks::ui {

namespace {

// 원래 위젯의 배치와 부모를 그대로 두고 그리기 명령만 미리보기 좌표로 옮긴다. 옮김은 기록
// 공간(출력 목록의 공간 x 평행 이동)으로 한다: 상자·clip·stencil zone이 함께 옮겨지고 글리프는
// 미리보기 화소에 맞춰진다(Docs/Design/UiToolkit 45.7절 SH-F2·SH-F4). 출력이 보관 표면 공간이어도
// 같은 공간 기록이 된다(TryAppendRecorded는 공간을 곱하지 않는다).
Result<void> PaintPreviewPart(const Element& element, Vec2 offset, PaintList& scratch,
                              PaintList& output) noexcept {
    scratch.Clear();
    // Clear가 흰색으로 돌린 전경색을 창 전경색으로 맞춘다(창 안에서 그린 탭과 색이 같게).
    scratch.SetRootForeground(output.ForegroundColor());
    scratch.SetRecordSpace(output.RecordSpace().Compose({1, 0, 0, 1, offset.x, offset.y}));
    auto painted = element.Paint(scratch, 1);
    if (!painted) {
        return painted;
    }

    // 선·삼각형·유리·zone 기록은 scratch 풀을 가리키므로 풀과 함께 옮긴다.
    return output.TryAppendRecorded(scratch.Boxes(), scratch.Pools());
}

} // namespace

bool DockManager::GetFloatingPreview(FloatingTabPreview& preview) const noexcept {
    if (!dragging_ || !overDesktop_ || dragTab_ >= tabs_.Size()) {
        return false;
    }

    const Tab& tab = tabs_[dragTab_];
    const Node* node = nodes_.Find(tab.stack);
    if (!node) {
        return false;
    }

    const auto& transform = GetGeometry().render;
    const Vec2 grab = transform.Apply(press_) - transform.Apply(tab.headerBounds.min);
    const auto bounds = GetGeometry()
                            .MakeChild(node->bounds.Size(),
                                       {1, 0, 0, 1, node->bounds.min.x, node->bounds.min.y}, {}, {})
                            .WindowBounds();
    if (!bounds) {
        return false;
    }

    preview = {dragPosition_ - grab, bounds.Value().Size(), gesture_};
    return preview.size.x >= 1 && preview.size.y >= 1;
}

Result<void> DockManager::PaintFloatingPreview(PaintList& list) const noexcept {
    FloatingTabPreview preview;
    if (!GetFloatingPreview(preview)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto& tab = tabs_[dragTab_];
    const auto header = tab.header->GetGeometry().WindowBounds();
    const auto body = tab.content->GetGeometry().WindowBounds();
    if (!header || !body) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PaintList scratch(allocator_);
    scratch.SetTheme(&list.Theme(), list.ThemeRevision());
    scratch.SetVectorImageResolver(list.GetVectorImageResolver());
    scratch.SetFrameTime(list.GetFrameTime());
    auto result = PaintPreviewPart(
        *tab.content, Vec2{0, header.Value().Size().y} - body.Value().min, scratch, list);
    if (result) {
        result = PaintPreviewPart(*tab.header, Vec2{} - header.Value().min, scratch, list);
    }

    if (!result) {
        return result;
    }

    // 내용과 탭 제목을 알아볼 수 있게 옅은 파란색만 덧입힌다.
    return list.TryAddBox({Geometry::Root(preview.size, {}),
                           {0.12f, 0.36f, 0.72f, 0.14f},
                           NumericLimits<int32>::Max()});
}

} // namespace rocks::ui
