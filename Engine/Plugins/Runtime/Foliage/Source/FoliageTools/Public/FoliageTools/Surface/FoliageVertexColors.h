#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashMap.h>
#include <Core/Math/Color.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <FoliageTools/Surface/FoliageSurfaceHit.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 닿은 자리의 정점 색을 읽는다(Docs/Design/Foliage 9.5절). 충돌이 준 삼각형 번호는 다른 LOD나 다른
// 메시의 것일 수 있어 쓰지 않고, LOD0에서 닿은 자리에 가장 가까운 삼각형을 다시 찾는다. 메시마다
// 처음 한 번 삼각형 구조를 만들므로 획 하나마다 새로 만들고 정점 색을 보는 식생을 칠할 때만 쓴다.
//
// 사용 예:
//   if (rules.UsesVertexColor()) {
//       auto color = colors.ColorAt(hit);
//       if (color && color.Value() && !rules.AcceptsVertexColor(*color.Value())) { return; }
//   }
//
// 수명: world를 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageVertexColors {
public:
    explicit FoliageVertexColors(World& world) noexcept;
    ~FoliageVertexColors() noexcept;

    FoliageVertexColors(const FoliageVertexColors&) = delete;
    FoliageVertexColors& operator=(const FoliageVertexColors&) = delete;

    // 저장된 byte 값 그대로 삼각형 안에서 섞은 색이다. 정적 메시가 아니거나, 정점 색이 없거나,
    // 가까운 삼각형이 없으면 비움이고 이때는 색 규칙을 보지 않는다. 정점이 메모리에 없는 메시도
    // 비움이며 메시마다 Warning을 한 번 남긴다. 오류: 메시를 아직 읽는 중 NotReady, 깨진 메시
    // CorruptData, 할당 실패.
    Result<Optional<Color>> ColorAt(const FoliageSurfaceHit& hit) noexcept;

private:
    struct Mesh;

    // 색이 없는 메시면 null이다.
    Result<const Mesh*> FindOrRead(ObjectHandle component) noexcept;

    World* world_;
    // 휜 메시가 아닌 것은 에셋마다, 휜 메시는 컴포넌트마다 하나다.
    HashMap<Guid, UniquePtr<Mesh>> meshes_;
    HashMap<ObjectHandle, UniquePtr<Mesh>> bentMeshes_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
