#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderInstanceLods.h>
#include <RenderData/SceneChangeList.h>

namespace rocks::render {

// 장면 행이 고를 수 있는 LOD 하나다(RenderInstanceLod의 사본). 섹션 머티리얼은
// SceneInstanceLods::Materials로 읽는다.
struct SceneInstanceLod {
    uint32 lod = 0;
    RenderMeshId mesh;
    uint32 firstMaterial = 0;
    uint32 materialCount = 0;
    float screenSize = 0.0f;
};

// 장면 행마다의 LOD 목록이다(Docs/Design/Renderer 55.6절). RenderScene이 하나를 갖는다. 인스턴스
// 묶음의 화면 LOD와 가상 텍스처의 페이지가 같은 목록을 쓴다. 목록을 받은 적이 없는 행에는 자료가
// 없다. 메시와 머티리얼의 사용자는 부르는 쪽이 센다.
//
// 스레드: 렌더러 lane 전용이다.
class ROCKS_RENDERER_API SceneInstanceLods {
public:
    explicit SceneInstanceLods(Allocator& allocator) noexcept;

    SceneInstanceLods(const SceneInstanceLods&) = delete;
    SceneInstanceLods& operator=(const SceneInstanceLods&) = delete;

    // changes의 목록을 담을 자리를 잡는다. rowCount는 추가한 뒤의 장면 행 수다. 오류: 할당 실패.
    Result<void> Reserve(const SceneChangeList& changes, usize rowCount) noexcept;

    // row의 목록을 바꾼다. 비면 지운다. Reserve에 있던 목록이어야 한다.
    void Set(uint32 row, Span<const RenderInstanceLod> lods) noexcept;

    void Remove(uint32 row) noexcept {
        Set(row, Span<const RenderInstanceLod>());
    }

    // LOD 번호가 작은 것부터다. 목록이 없으면 비어 있다.
    Span<const SceneInstanceLod> Lods(uint32 row) const noexcept;

    // lod는 Lods(row)의 것이어야 한다.
    Span<const RenderMaterialId> Materials(uint32 row, const SceneInstanceLod& lod) const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : lods(allocator), materials(allocator) {
        }

        Array<SceneInstanceLod> lods;
        // lods의 섹션 머티리얼을 이은 것이다.
        Array<RenderMaterialId> materials;
    };

    Allocator* allocator_;
    // 장면 행마다 하나다. 목록을 받은 적이 없는 행은 null이다.
    Array<UniquePtr<Entry>> entries_;
};

} // namespace rocks::render
