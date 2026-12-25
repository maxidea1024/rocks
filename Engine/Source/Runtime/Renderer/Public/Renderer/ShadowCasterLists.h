#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/ShadowSetup.h>

namespace rocks::render {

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
//   (void)casters.AppendPolyte(shadows, range);
class ROCKS_RENDERER_API ShadowCasterLists {
public:
    // scene과 polyte는 이 값보다 오래 살아야 한다.
    ShadowCasterLists(Allocator& allocator, const RenderScene& scene,
                      const PolyteRowSource& polyte) noexcept;

    // view 하나를 시작한다. split이면 자주 움직이는 물체를 따로 두고 정적 물체의 서명을 만든다.
    // usePolyte가 거짓이면 모두 보통 메시다. 오류: 할당 실패.
    Result<void> Begin(bool split, bool usePolyte) noexcept;

    // 물체를 넣는다. GPU Scene 행을 기다리는 물체는 움직이는 물체로 본다. 나누는 view의 정적 물체면
    // 서명을 signatures 뒤에 붙인다. 오류: 할당 실패.
    Result<void> Add(uint32 row, Array<ShadowStaticCaster>& signatures) noexcept;

    // 보통 메시로 그리는 행이다. 나누지 않는 view는 모두 정적 몫에 있다.
    Span<const uint32> Meshes(bool moving) const noexcept {
        return (moving ? movingMeshes_ : staticMeshes_).View();
    }

    // Polyte 물체와 그 셰이딩 bin을 frame 뒤에 붙이고 range에 적는다. 오류: 할당 실패.
    Result<void> AppendPolyte(ShadowFrame& frame, ShadowViewBatches& range) const noexcept;

private:
    const RenderScene* scene_;
    const PolyteRowSource* source_;
    Array<uint32> staticMeshes_;
    Array<uint32> movingMeshes_;
    // GPU Scene 행 | culling 후보의 플래그다.
    Array<uint32> staticPolyte_;
    Array<uint32> movingPolyte_;
    PolyteBinSet bins_;
    bool split_ = false;
    bool usePolyte_ = false;
};

} // namespace rocks::render
