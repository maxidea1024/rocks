#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor {

// 머티리얼을 바꿀 컴포넌트와 그 컴포넌트가 그리는 메시다.
struct MeshMaterialTarget {
    ObjectHandle component{};
    // 로드 전이면 빈 handle이다. 다시 쿠킹한 메시는 handle이 다르다.
    ObjectHandle mesh{};
    usize slots = 0;
};

// 미리보기 메시의 머티리얼을 바꿔 정점 색을 보인다(Docs/Design/MeshEditor 21.3절 3). 보기를 끄면
// 컴포넌트의 머티리얼 override를 모두 지운다. 미리보기 컴포넌트에는 다른 override가 없다. 컴포넌트
// 하나에 객체 하나를 쓴다. 소유 스레드 전용이다.
//
// 사용 예(프레임마다, World를 바꿔도 되는 때):
//   if (materials.Update(world, {component, mesh, slots}, showsVertexColors)) {
//       view.RequestRedraw();
//   }
class MeshMaterialViews final {
public:
    explicit MeshMaterialViews(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    MeshMaterialViews(const MeshMaterialViews&) = delete;
    MeshMaterialViews& operator=(const MeshMaterialViews&) = delete;

    // 보기 값이나 메시가 앞의 부름과 다르면 머티리얼을 바꾼다. 바꿨으면 참이다. 메시가 로드 전이면
    // 켜지 않고 기다린다. ComponentMaterialSlotCount 번부터의 슬롯은 제 머티리얼로 남는다. 그런
    // 슬롯이 있거나 바꾸지 못하면 Warning을 남기고, 보기나 메시가 바뀔 때까지 다시 하지 않는다.
    bool Update(World& world, const MeshMaterialTarget& target, bool vertexColors) noexcept;

private:
    Result<void> ShowVertexColors(World& world, const MeshMaterialTarget& target) const noexcept;
    Result<void> Restore(World& world, ObjectHandle component) const noexcept;

    Allocator& allocator_;
    // 머티리얼을 바꾼 메시다(끄면 빈 handle).
    ObjectHandle mesh_{};
};

} // namespace rocks::editor
