#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumeLightLayout.h>

namespace rocks {

// 실행 설정이 복사해 가진 켜진 Light 렌더러 하나다(Docs/Design/Plume/10-Renderers/
// 10.14-Pu7RibbonMeshLight.ko.md 10.14.5절 — 렌더러 객체를 프레임 사이에 빌리지 않는다). 렌더러
// 설정 복사와 참조 풀이는 PU7b–e가 더한다.
// - emitter: 이미터 slot 번호, renderer: 그 slot의 PlumeSlotRenderers 목록 안 번호(읽기 경로에서는
//   판 renderers 번호와 같다).
// - sortOrderHint: 렌더러 그리기 순서 힌트.
// - layout: 컴파일 결과 입자 layout으로 푼 열.
//
// 사용 예:
//   for (const PlumeRuntimeLightRenderer& light : data.lightRenderers) {
//       const PlumeRendererColumn& radius = light.layout.Column(PlumeLightLayoutSlot::Radius);
//   }
//
// 수명: 실행 설정(PlumeSystemRuntimeData)이 가진다. layout 문자열은 그 allocator에서 빌린다.
struct PlumeRuntimeLightRenderer {
    explicit PlumeRuntimeLightRenderer(Allocator& allocator) noexcept : layout(allocator) {
    }

    uint32 emitter = 0;
    uint32 renderer = 0;
    int32 sortOrderHint = 0;
    PlumeLightLayout layout;
};

} // namespace rocks
