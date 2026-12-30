#pragma once

#include "../MeshEditTarget.h"
#include "CollisionViewState.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <MeshTools/Collision/CollisionClip.h>
#include <MeshTools/Collision/CollisionFit.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <PhysicsAssets/SimpleCollision.h>

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;
class EditorAssetSession;

// 정적 메시 창의 단순 충돌 편집이다(Docs/Design/MeshEditor 16.4절 6–10 — UE FStaticMeshEditor와
// GeomFitUtils의 명령들). 명령 하나가 실행 취소 하나이고, 끝나면 고른 것(CollisionViewState)을
// 맞춘다. 실패하면 메시와 고른 것은 그대로이고 알림과 Warning으로 알린다. 소유 스레드 전용이다.
//
// 사용 예:
//   editing.Start({.document = document, .commands = commands, .mesh = mesh, .assets = session,
//                  .window = window});
//   (void)editing.AddShape(SimpleCollisionShapeKind::Box);
//   (void)editing.DuplicateSelected();
class MeshCollisionEditing final : private DocumentListener {
public:
    // 포인터는 Release까지 산다. window는 없어도 된다(알림을 띄우지 않는다).
    struct StartArgs {
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        EditorAssetSession* assets = nullptr;
        AssetEditorWindow* window = nullptr;
    };

    // LOD 0에서 충돌을 켠 섹션의 삼각형이다. points의 번호 셋씩이다.
    struct CollisionTriangles {
        explicit CollisionTriangles(Allocator& allocator) noexcept
            : positions(allocator), indices(allocator) {
        }

        CollisionFitPoints Points() const noexcept {
            return {.positions = positions.View(), .scale = scale};
        }

        Array<Vec3> positions;
        Array<uint32> indices;
        Vec3d scale = Vec3d(1.0, 1.0, 1.0);
    };

    explicit MeshCollisionEditing(Allocator& allocator) noexcept;
    ~MeshCollisionEditing() noexcept;

    MeshCollisionEditing(const MeshCollisionEditing&) = delete;
    MeshCollisionEditing& operator=(const MeshCollisionEditing&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 문서 듣기의 오류.
    Result<void> Start(const StartArgs& args) noexcept;
    // 문서를 놓는다. 그 뒤의 명령은 NotReady다.
    void Release() noexcept;

    CollisionViewState& State() noexcept {
        return state_;
    }

    bool CanEdit() const noexcept {
        return target_.IsSet() && target_.CanEdit();
    }

    bool HasShapes() const noexcept;
    bool HasBoxes() const noexcept;

    // LOD 0에 맞춘 형상을 더하고 고른다. 같은 자리의 형상과 겹치면 (10, 10, 10)씩 민다. kind는 Box·
    // Sphere·Capsule이다(다른 종류는 InvalidArgument).
    Result<void> AddShape(SimpleCollisionShapeKind kind) noexcept;
    // LOD 0을 덮는 k-DOP convex를 더하고 고른다.
    Result<void> AddKDop(CollisionKDop directions) noexcept;
    // 상자를 모두 같은 모양의 convex로 바꾸고 고른다.
    Result<void> ConvertBoxes() noexcept;
    Result<void> RemoveAll() noexcept;
    Result<void> DeleteSelected() noexcept;
    // 고른 것을 (20, 20, 20) 옮긴 자리에 복제하고 새 형상을 고른다.
    Result<void> DuplicateSelected() noexcept;
    // 고른 것을 offset만큼 옮긴 자리에 복제하고 새 형상을 같은 차례로 고른다.
    Result<void> DuplicateSelected(const Vec3d& offset) noexcept;

    // 고른 것을 클립보드 글로 쓴다(읽기 전용이어도 된다). out은 비운 뒤 쓴다.
    Result<void> WriteSelected(String& out) noexcept;
    // 클립보드 글의 형상을 더한다. 고른 것은 그대로 두고 보기를 켠다.
    Result<void> Paste(StringView text) noexcept;
    // 정적 메시 asset의 단순 충돌, 충돌 복잡도, 기본 충돌 값, 양면, 물리 머티리얼을 가져온다.
    Result<void> CopyFrom(AssetId asset) noexcept;

    // 지금의 단순 충돌을 out에 담는다. 실패는 알리지 않는다.
    Result<void> ReadCollision(SimpleCollision& out) const noexcept;
    // 나누기에 넣을 삼각형을 읽는다. 충돌을 켠 섹션이 없으면 비어 있다. 실패는 알리지 않는다.
    Result<void> ReadTriangles(CollisionTriangles& out) const noexcept;
    // 단순 충돌을 hulls의 convex로 바꾼다. 고른 것은 비운다.
    Result<void> ReplaceWithHulls(Array<ConvexGeometry>&& hulls) noexcept;

    // 단순 충돌을 apply로 고친다(viewport의 gizmo). apply는 바꿨으면 참을 준다. 실패하면 알린다.
    Result<void> EditCollision(StringView title,
                               const Delegate<Result<bool>(SimpleCollision&)>& apply) noexcept;

    // 만들 것이 없었음을 알린다(UE "Could not create geometry.").
    void NotifyNoGeometry() noexcept;
    // action이 충돌을 바꾸지 못했음을 Warning과 알림으로 알리고 error를 그대로 돌려준다.
    Result<void> NotifyFailed(StringView action, ErrorCode error) noexcept;

private:
    struct Placement;

    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    // LOD 0 원본과 빌드 배율을 읽는다. 원본이 없으면 NotFound다.
    Result<void> ReadBase(MeshSource& source, Vec3d& scale) const noexcept;
    // clip의 convex를 대상 패키지로 옮기고 placement대로 넣는다. 실패하면 옮긴 것을 떼고 알린다.
    Result<void> Place(CollisionClip& clip, StringView title, Placement& placement) noexcept;
    // 고치기의 실패를 알린다. 로그는 MeshEditTarget이 남겼다.
    Result<void> NotifyEditFailed(ErrorCode error) noexcept;

    Allocator& allocator_;
    EditDocument* document_ = nullptr;
    EditorAssetSession* assets_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    AssetId asset_{};
    MeshEditTarget target_;
    CollisionViewState state_;
};

} // namespace rocks::editor
