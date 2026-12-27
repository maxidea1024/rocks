#pragma once

#include <Object/AssetId.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <MeshTools/Collision/CollisionEditing.h>
#include <PhysicsAssets/SimpleCollision.h>

namespace rocks {

class EditorPackageSet;
class NamePool;
class Package;

// 메시 사이로 옮기는 충돌 형상이다(Docs/Design/MeshEditor 16.4절 2). convex의 점까지 메모리에
// 담아서 어느 패키지에도 매이지 않는다. 새로 만든 형상, 복사한 형상, 나누기의 결과가 모두 이것을
// 거쳐 메시에 들어간다.
//
// 사용 예(다른 메시의 충돌을 이 메시에 더한다):
//   CollisionClip clip(allocator);
//   CopyCollision(source.simpleCollision, sourcePackage, clip);
//   StageCollisionClip(clip, packages, target);          // convex의 점을 대상 패키지로
//   AppendCollisionClip(mesh.simpleCollision, clip);     // 고치기 안에서
//   // 고치기가 실패하면 UnstageCollisionClip(clip, packages, target)
struct CollisionClip {
    explicit CollisionClip(Allocator& allocator) noexcept : shapes(allocator), convexes(allocator) {
    }

    // convex의 bulk 참조는 StageCollisionClip이 채운다.
    SimpleCollision shapes;
    // shapes.convexes와 같은 차례의 점과 삼각형이다.
    Array<ConvexGeometry> convexes;
};

// collision의 shapes를 out에 차례로 담는다(앞 내용은 버린다). package는 collision을 가진 패키지다.
// 오류: 없는 형상 InvalidArgument, convex 읽기의 오류(CorruptData 등), 할당 실패. 실패하면 out은
// 빈다. 패키지의 Registry 소유 스레드에서 부른다.
ROCKS_MESHTOOLS_API Result<void> CopyCollisionShapes(const SimpleCollision& collision,
                                                     const Package& package,
                                                     Span<const CollisionShapeRef> shapes,
                                                     CollisionClip& out) noexcept;

// collision 전부를 out에 담는다. 오류는 CopyCollisionShapes와 같다.
ROCKS_MESHTOOLS_API Result<void> CopyCollision(const SimpleCollision& collision,
                                               const Package& package, CollisionClip& out) noexcept;

// convex의 점을 열린 패키지 id의 저장 전 bulk로 옮기고 clip의 참조를 채운다. 오류: convex 수가 맞지
// 않음 InvalidArgument, 점 규칙 위반, 열리지 않은 패키지 NotFound, 할당 실패. 실패하면 옮긴 것을
// 뗀다.
ROCKS_MESHTOOLS_API Result<void> StageCollisionClip(CollisionClip& clip, EditorPackageSet& packages,
                                                    AssetId id) noexcept;

// StageCollisionClip이 옮긴 것을 뗀다(메시에 넣지 못했을 때).
ROCKS_MESHTOOLS_API void UnstageCollisionClip(CollisionClip& clip, EditorPackageSet& packages,
                                              AssetId id) noexcept;

// clip의 형상을 collision의 배열 끝에 더하고, 더한 형상을 added 끝에 적는다(null이면 적지 않는다).
// 오류: 형상 수가 CollisionMaxElements를 넘으면 CapacityExceeded, 할당 실패 OutOfMemory. 실패하면
// 둘 다 그대로다.
ROCKS_MESHTOOLS_API Result<void>
AppendCollisionClip(SimpleCollision& collision, const CollisionClip& clip,
                    Array<CollisionShapeRef>* added = nullptr) noexcept;

// clip을 클립보드에 둘 글로 쓴다(16.4절 9 — `rocksCollision` 판 번호로 시작하는 JSON). 수는 그대로
// 되돌아온다. 오류: 유한하지 않은 값 InvalidArgument, 이름 읽기의 오류, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> WriteCollisionText(const CollisionClip& clip, NamePool& names,
                                                    StringBuilderBase& out) noexcept;

// text가 WriteCollisionText의 글로 보이는지다. 시작만 보므로 자주 불러도 된다.
ROCKS_MESHTOOLS_API bool IsCollisionText(StringView text) noexcept;

// 글을 out에 읽는다(앞 내용은 버린다). 형상과 convex의 점이 충돌 자료 규칙을 지키는지도 본다.
// 오류: 글이 아니거나 규칙에 어긋나면 CorruptData, 다른 판은 Unsupported, 할당 실패. 실패하면 out은
// 빈다.
ROCKS_MESHTOOLS_API Result<void> ReadCollisionText(StringView text, NamePool& names,
                                                   CollisionClip& out) noexcept;

} // namespace rocks
