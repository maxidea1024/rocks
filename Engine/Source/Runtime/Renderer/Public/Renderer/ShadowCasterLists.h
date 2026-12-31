#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/VisibleInstances.h>

namespace rocks::render {

class InstanceLodSelection;
class RenderScene;
struct ShadowFrame;
struct ShadowViewBatches;

// 그림자 view 하나가 그릴 물체를 나눈다: 정적 몫과 움직임 몫(43.5c절), 그리고 보통 메시와 Polyte
// (Docs/Design/Polyte 5.8.2절). view마다 다시 쓴다.
//
// 사용 예(Renderer::BuildShadows):
//   (void)casters.Begin(split, polyteShadows);
//   for (row : 이 view의 시전 물체) { (void)casters.Add(row, shadows.staticCasters); }
//   ... casters.Meshes(false)와 casters.Meshes(true)로 묶음을 만든다 ...
//   ... casters.Polyte(false)와 casters.Polyte(true)에서 그릴 chunk를 고른다 ...
//   (void)casters.AppendPolyte(staticChunks, movingChunks, shadows, range);
class ROCKS_RENDERER_API ShadowCasterLists {
public:
    // scene과 polyte는 이 값보다 오래 살아야 한다.
    ShadowCasterLists(Allocator& allocator, const RenderScene& scene,
                      const PolyteRowSource& polyte) noexcept;

    // view 하나를 시작한다. split이면 자주 움직이는 물체를 따로 두고 정적 물체의 서명을 만든다.
    // usePolyte가 거짓이면 모두 보통 메시다. lods는 이 view가 인스턴스 묶음을 그릴 LOD이며(55.6절,
    // null이면 첫 LOD) 다음 Begin까지 살아야 한다. 오류: 할당 실패.
    Result<void> Begin(bool split, bool usePolyte,
                       const InstanceLodSelection* lods = nullptr) noexcept;

    // 물체를 넣는다. GPU Scene 행을 기다리는 물체와, LOD가 얼마 전에 바뀐 묶음
    // (InstanceLodSettleFrames)은 움직이는 물체로 본다. 나누는 view의 정적 물체면
    // 서명을 signatures 뒤에 붙인다. 오류: 할당 실패.
    Result<void> Add(uint32 row, Array<ShadowStaticCaster>& signatures) noexcept;

    // 보통 메시로 그리는 행이다. 나누지 않는 view는 모두 정적 몫에 있다.
    Span<const uint32> Meshes(bool moving) const noexcept {
        return (moving ? movingMeshes_ : staticMeshes_).View();
    }

    // Polyte로 그리는 행이다. 나누는 규칙은 Meshes와 같다.
    Span<const uint32> Polyte(bool moving) const noexcept {
        return (moving ? movingPolyte_ : staticPolyte_).View();
    }

    // Polyte 행의 인스턴스와 그 셰이딩 bin을 frame 뒤에 붙이고 range에 적는다. 두 목록은
    // Polyte(false)와 Polyte(true)에서 그리는 chunk다(SelectShadowInstances). 오류: 할당 실패.
    Result<void> AppendPolyte(const VisibleInstances& staticInstances,
                              const VisibleInstances& movingInstances, ShadowFrame& frame,
                              ShadowViewBatches& range) const noexcept;

private:
    // rows의 인스턴스를 culling 후보의 플래그와 함께 붙인다.
    Result<void> AppendInstances(const DrawRows& rows, Array<uint32>& out) const noexcept;

    const RenderScene* scene_;
    const PolyteRowSource* source_;
    Array<uint32> staticMeshes_;
    Array<uint32> movingMeshes_;
    Array<uint32> staticPolyte_;
    Array<uint32> movingPolyte_;
    PolyteBinSet bins_;
    const InstanceLodSelection* lods_ = nullptr;
    bool split_ = false;
    bool usePolyte_ = false;
};

} // namespace rocks::render
