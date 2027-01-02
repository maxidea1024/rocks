#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <SkeletonView/SkeletonItemRef.h>
#include <SkeletonView/SkeletonTreeFilter.h>
#include <SkeletonView/ViewportNameLabels.h>

namespace rocks::editor {

class EditorViewportProjection;
class SceneViewElements;
class SkeletonModel;
class SkeletonPose;
class SkeletonSelection;
struct SkeletonViewSettings;

// 한 프레임에 그리는 본과 소켓의 선 상한이다. 렌더러가 view마다 받는 단순 요소의 정점 수(1 << 20)
// 안이다.
inline constexpr usize SkeletonViewMaxLines = 400'000;
// 한 화면에 쓰는 본 이름의 상한이다.
inline constexpr usize SkeletonViewMaxNames = 2'000;

// 한 프레임에 그릴 뼈대다. 가리킨 것은 부르는 동안만 읽는다.
struct SkeletonViewFrame {
    const SkeletonPose& pose;
    const SkeletonModel& model;
    const SkeletonSelection& selection;
    const SkeletonViewSettings& options;
    SkeletonSocketFilter filter = SkeletonSocketFilter::Active;
    // 관절 구의 반지름(cm)이다.
    double boneSize = 1.0;
    bool areSocketsShown = false;
    bool areNamesShown = false;
    // 관절마다의 강조색이다(SkeletonJointDrawOptions::accents).
    Span<const uint32> accents{};
};

// ref가 화면에 있을 수 있는 본이나 소켓이면 그 자리(frame.pose의 공간)다.
ROCKS_SKELETONVIEW_API Optional<Vec3d> SkeletonItemPlace(const SkeletonViewFrame& frame,
                                                         const SkeletonItemRef& ref) noexcept;
// 고른 본과 소켓에 카메라를 맞출 상자다(frame.pose의 공간). 자리마다 조금 여유를 둔다. 화면에 있을
// 수 있는 것이 없으면 빈 값이다.
ROCKS_SKELETONVIEW_API Optional<Box<double>>
SelectedSkeletonBounds(const SkeletonViewFrame& frame) noexcept;

// 뼈대, 소켓, 이름을 그리는 순서와 상한이다(Docs/Design/MeshEditor 17.5절 3–6·11). 메시 편집기와
// 애니메이션 미리 보기의 도구가 하나씩 갖는다. 그림에 쓰는 배열만 갖고 메시는 모른다. 소유 스레드
// 전용이다.
//
// 사용 예(도구의 DrawElements):
//   auto skipped = painter.Draw(frame, out);
//   if (!skipped) { return Result<void>::Failure(skipped.Error()); }
//   auto unnamed = painter.CollectNames(frame, projection);
//   overlay.SetNames(painter.Names(), names, dpiScale);
//   overlay.SetSkipped(skipped.Value() | (unnamed ? unnamed.Value() : 0));
class ROCKS_SKELETONVIEW_API SkeletonViewPainter final {
public:
    explicit SkeletonViewPainter(Allocator& allocator) noexcept
        : selected_(allocator), drawn_(allocator), names_(allocator) {
    }

    SkeletonViewPainter(const SkeletonViewPainter&) = delete;
    SkeletonViewPainter& operator=(const SkeletonViewPainter&) = delete;

    // 소켓과 관절을 out에 더하고, 너무 많아 그리지 않은 것(SkeletonViewLayerBit)을 돌려준다.
    // 소켓이 먼저다. 오류: 할당 실패.
    Result<uint32> Draw(const SkeletonViewFrame& frame, SceneViewElements& out) noexcept;

    // 화면에 쓸 이름을 다시 모으고, 너무 많아 쓰지 않은 것을 돌려준다. areNamesShown이면 그린
    // 관절마다 번호와 이름이고, 아니어도 고른 것은 이름을 쓴다. 같은 frame으로 Draw한 뒤에 부른다.
    // 오류: 할당 실패. 그때는 이름이 없다.
    Result<uint32> CollectNames(const SkeletonViewFrame& frame,
                                const EditorViewportProjection& projection) noexcept;

    // 마지막 Draw가 남긴 선의 수다. 더 그릴 것이 있는 쪽이 쓴다.
    usize LinesLeft() const noexcept {
        return linesLeft_;
    }

    Span<const ViewportNameLabel> Names() const noexcept {
        return names_.View();
    }

    void Clear() noexcept;

private:
    // 그린 관절의 번호와 이름을 모은다. 상한을 넘으면 거짓이고 아무것도 모으지 않는다.
    Result<bool> AddNumberedNames(const SkeletonViewFrame& frame,
                                  const EditorViewportProjection& projection) noexcept;

    // 관절마다 고른 것과 그리는 것이다.
    Array<bool> selected_;
    Array<bool> drawn_;
    Array<ViewportNameLabel> names_;
    usize linesLeft_ = SkeletonViewMaxLines;
};

} // namespace rocks::editor
