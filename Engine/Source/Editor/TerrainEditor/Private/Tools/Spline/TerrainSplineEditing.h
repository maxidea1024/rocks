#pragma once

#include "TerrainSplineIndices.h"
#include "TerrainSplineOptions.h"
#include "TerrainSplineSelection.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainSplineEdit;
class TerrainToolTarget;
struct TerrainSplineHit;

// 대상 지형의 spline을 고르고 고치는 명령들이다(Docs/Design/Terrain 8.12.5절 — UE
// FEdModeTool_LandscapeSplines). 명령 하나가 레벨 undo 하나고, 고른 것도 함께 기록한다. 하지 못한
// 까닭은 로그에 남고 아무것도 바뀌지 않는다. 쓸 수 있는 때인지는 부르는 쪽이 먼저 본다.
//
// 사용 예:
//   editing.Select(hit, isShift);
//   editing.AddPoint(worldLocation);   // 고른 점에서 잇고 새 점을 고른다
//   editing.RotatePoints();
//
// 수명: target을 빌린다. 게임 스레드 전용이다.
class TerrainSplineEditing final {
public:
    TerrainSplineEditing(TerrainToolTarget& target,
                         SharedPtr<TerrainSplineSelection> selection) noexcept;

    TerrainSplineEditing(const TerrainSplineEditing&) = delete;
    TerrainSplineEditing& operator=(const TerrainSplineEditing&) = delete;

    // 고른 것이다. 대상과 다른 지형의 것일 수 있다: 부르는 쪽이 대상을 그 지형으로 바꾼다.
    const TerrainSplineSelection& Selection() const noexcept {
        return *selection_;
    }

    TerrainSplineOptions& Options() noexcept {
        return options_;
    }
    const TerrainSplineOptions& Options() const noexcept {
        return options_;
    }

    // --- 고르기. 바꿨으면 참이다.

    // hit 하나를 고른다. isAdding이면 더하고, 이미 골랐으면 뺀다. 아니면 그것만 고른다. 다른
    // 지형의 것이면 앞에 고른 것은 놓는다.
    bool Select(const TerrainSplineHit& hit, bool isAdding) noexcept;
    bool ClearSelection() noexcept;
    // 고른 점에서 이어진 점 모두와, 고른 segment에서 이어진 segment 모두를 더 고른다.
    bool SelectConnected() noexcept;

    // 없어진 객체를 뺀다. undo에 남지 않는다. 뺐으면 참이다.
    bool DropGone() noexcept;
    // 모두 놓는다. undo에 남지 않는다. 도구를 바꾸거나 대상을 바꿀 때 쓴다.
    void ForgetSelection() noexcept;

    // --- 고치기. 레벨을 바꿨으면 참이다. 자리는 world다.

    // location에 점을 더하고 고른 점마다 잇는다. 새 점만 고른다.
    bool AddPoint(const Vec3d& location) noexcept;
    // 고른 점마다 point와 잇는다. 이을 수 없는 것은 건너뛴다. 고른 것은 그대로다.
    bool JoinTo(ObjectHandle point) noexcept;
    // segment를 location에 가장 가까운 자리에서 나눈다. 고른 것을 모두 놓는다.
    bool Split(ObjectHandle segment, const Vec3d& location) noexcept;

    // 아래 넷은 고른 점과 고른 segment의 두 끝에 한다. FlipSegments는 고른 segment에만 한다.
    bool RotatePoints() noexcept;
    bool FlipTangents() noexcept;
    bool SnapToGround() noexcept;
    bool FlipSegments() noexcept;

    // --- 끌기와 지우기가 쓰는 재료

    // 대상 지형의 spline을 읽는다. 주인이 없거나 읽지 못하면(Error 로그) 비어 있다.
    Optional<TerrainSplineEdit> Open() const noexcept;
    // 고른 것의 edit 번호를 out에 담는다. edit에 없는 것은 건너뛴다. 실패하면 Error 로그와
    // 거짓이다.
    bool ReadIndices(const TerrainSplineEdit& edit, TerrainSplineIndices& out) const noexcept;
    // edit를 title의 undo 하나로 쓴다. next가 있으면 그것을 고른다. 지운 객체가 없어지기 전에, 새
    // 객체는 만든 뒤에 고른다. 바뀐 것이 없으면 undo에 남지 않고 거짓이다.
    bool Commit(TerrainSplineEdit& edit, StringView title,
                const TerrainSplineIndices* next = nullptr) noexcept;

private:
    // 고른 것을 next로 바꾼다. 같으면 아무 일도 없다.
    bool ChangeSelection(TerrainSplineSelection&& next) noexcept;
    // 고른 점과 고른 segment의 두 끝을 한 번씩 담는다.
    bool ReadTouchedPoints(const TerrainSplineEdit& edit, Array<uint32>& out) const noexcept;
    // 대상 지형의 spline을 읽고 고른 점과 segment의 끝마다 change(edit, 점)를 부른 뒤 쓴다.
    template <class Change>
    bool ChangePoints(StringView title, Change&& change) noexcept;

    TerrainToolTarget& target_;
    SharedPtr<TerrainSplineSelection> selection_;
    TerrainSplineOptions options_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
