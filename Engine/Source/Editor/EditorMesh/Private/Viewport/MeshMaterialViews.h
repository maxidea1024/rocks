#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor {

struct MeshMaterialMasks;

// 메시의 머티리얼 대신 보일 것이다.
enum class MeshMaterialView : uint8 {
    None,
    VertexColors,
    // 물리 재질 마스크다.
    Masks
};

// 머티리얼을 바꿀 컴포넌트와 그 컴포넌트가 그리는 메시다.
struct MeshMaterialTarget {
    ObjectHandle component{};
    // 로드 전이면 빈 handle이다. 다시 쿠킹한 메시는 handle이 다르다.
    ObjectHandle mesh{};
    usize slots = 0;
};

// 미리보기 메시의 머티리얼을 바꿔 정점 색이나 물리 재질 마스크를 보인다(Docs/Design/MeshEditor
// 21.3절 3). 보기를 끄면 컴포넌트의 머티리얼 override를 모두 지운다. 미리보기 컴포넌트에는 다른
// override가 없다. 컴포넌트 하나에 객체 하나를 쓴다. World가 부서지면 마스크의 텍스처도 함께
// 사라지므로 따로 놓지 않는다. 소유 스레드 전용이다.
//
// 사용 예(프레임마다, World를 바꿔도 되는 때):
//   if (views.Update(world, {component, mesh, slots}, MeshMaterialView::VertexColors, {})) {
//       view.RequestRedraw();
//   }
class MeshMaterialViews final {
public:
    // 그리는 메시의 마스크를 읽는 함수다. Masks를 걸 때만 부른다.
    using ReadMasks = Delegate<Result<void>(MeshMaterialMasks& out)>;

    explicit MeshMaterialViews(Allocator& allocator) noexcept
        : allocator_(allocator), textures_(allocator) {
    }

    MeshMaterialViews(const MeshMaterialViews&) = delete;
    MeshMaterialViews& operator=(const MeshMaterialViews&) = delete;

    // 보기나 메시가 앞의 부름과 다르면 머티리얼을 바꾼다. 바꿨으면 참이다. 메시가 로드 전이면 새
    // 보기를 걸지 않고 기다린다. Masks는 렌더 연결도 기다리고, 연결이 바뀌면 다시 건다.
    // ComponentMaterialSlotCount 번부터의 슬롯은 제 머티리얼로 남는다. 그런 슬롯이 있거나 걸지
    // 못하면 Warning을 남기고, 입력이 바뀔 때까지 다시 하지 않는다.
    bool Update(World& world, const MeshMaterialTarget& target, MeshMaterialView view,
                const ReadMasks& readMasks) noexcept;

private:
    Result<void> ShowVertexColors(World& world, ObjectHandle component, usize slots) const noexcept;
    Result<void> ShowMasks(World& world, ObjectHandle component, usize slots,
                           const ReadMasks& readMasks) noexcept;
    Result<void> Restore(World& world, ObjectHandle component) const noexcept;

    Allocator& allocator_;
    // 지금 걸린 보기와 그때의 메시, 렌더 연결이다.
    MeshMaterialView shown_ = MeshMaterialView::None;
    ObjectHandle mesh_{};
    uint64 connection_ = 0;
    // 마스크마다 만든 삽입 텍스처다(connection_의 것).
    Array<SlotHandle> textures_;
};

} // namespace rocks::editor
