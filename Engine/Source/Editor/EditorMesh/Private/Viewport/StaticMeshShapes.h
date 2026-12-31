#pragma once

#include "../MeshEditTarget.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <MeshTools/Collision/CollisionEditing.h>
#include <Object/ObjectHandle.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <SkeletonView/MeshWire.h>

namespace rocks::editor {

class EditCommands;
class EditDocument;

// 편집 중인 정적 메시의 소켓과 단순 충돌을 그리기 좋게 푼 사본이다(Docs/Design/MeshEditor 16.6절
// 3). 저장하기 전의 값이 그대로 보인다. 문서가 바뀌면 Refresh가 다시 읽는다. 소유 스레드 전용이다.
//
// 사용 예:
//   shapes.Start(*document, *commands, mesh);
//   shapes.Refresh();                     // 프레임마다 — 바뀐 것이 없으면 읽지 않는다
//   for (const StaticMeshShapes::Shape& shape : shapes.Shapes()) { Draw(shapes.Lines(shape)); }
class StaticMeshShapes final {
public:
    struct Socket {
        Name name{};
        Transform pose{};
    };

    struct Shape {
        CollisionShapeRef ref{};
        Transform pose{};
        // 형상을 덮는 상자다(점을 읽지 못한 convex면 빈 값).
        Optional<Box<double>> bounds{};
        usize firstLine = 0;
        usize lineCount = 0;
    };

    explicit StaticMeshShapes(Allocator& allocator) noexcept;

    StaticMeshShapes(const StaticMeshShapes&) = delete;
    StaticMeshShapes& operator=(const StaticMeshShapes&) = delete;

    // document와 commands는 Release까지 산다.
    void Start(EditDocument& document, EditCommands& commands, ObjectHandle mesh) noexcept;
    // 문서를 놓고 비운다.
    void Release() noexcept;

    // 문서가 바뀌었으면 다시 읽는다. 읽지 못하면 Warning을 남기고 비운다. 같은 문서 상태에서
    // 되풀이하지 않는다.
    void Refresh() noexcept;

    // 마지막으로 읽은 문서의 revision이다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 문서의 지금 revision이다(Release 뒤에는 0).
    uint64 DocumentRevision() const noexcept;

    Span<const Socket> Sockets() const noexcept {
        return sockets_.View();
    }

    // 종류(구, 상자, 캡슐, 테이퍼드 캡슐, 원기둥, convex) 차례다.
    Span<const Shape> Shapes() const noexcept {
        return shapes_.View();
    }

    Span<const MeshWireLine> Lines(const Shape& shape) const noexcept {
        return lines_.View().Slice(shape.firstLine, shape.lineCount);
    }

    // 단순 충돌을 복잡 충돌로도 쓰는 메시인지다.
    bool UsesSimpleAsComplex() const noexcept {
        return simpleAsComplex_;
    }

    int32 MinimumLod() const noexcept {
        return minimumLod_;
    }

private:
    // convex 하나의 푼 점이다. 문서가 바뀌어도 bulk가 같으면 다시 읽지 않는다.
    struct Hull {
        explicit Hull(Allocator& allocator) noexcept : geometry(allocator) {
        }

        CollisionConvex convex{};
        ConvexGeometry geometry;
        // 읽지 못한 convex다. bulk가 같으면 다시 읽거나 알리지 않는다.
        bool failed = false;
    };

    Result<void> Read() noexcept;
    Result<void> AppendShapes(const StaticMesh& mesh, const Package& package) noexcept;
    // convex의 점을 hulls_ 뒤에 둔다. previous에 같은 bulk가 있으면 옮겨 온다.
    Result<void> TakeHull(const CollisionConvex& convex, const Package& package,
                          Array<Hull>& previous) noexcept;

    Allocator& allocator_;
    EditDocument* document_ = nullptr;
    MeshEditTarget target_;
    uint64 revision_ = 0;
    Array<Socket> sockets_;
    Array<Shape> shapes_;
    Array<MeshWireLine> lines_;
    Array<Hull> hulls_;
    bool simpleAsComplex_ = false;
    int32 minimumLod_ = 0;
};

} // namespace rocks::editor
