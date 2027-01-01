#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <EnginePlume/PlumeRendererMaterialSettings.h>
#include <EnginePlume/PlumeRibbonDrawSettings.h>
#include <Plume/PlumeRendererParameterReader.h>
#include <Plume/PlumeRibbonGenerationConfig.h>
#include <Plume/PlumeRibbonLayout.h>
#include <Plume/PlumeRibbonShape.h>
#include <Plume/PlumeRibbonTessellationSettings.h>
#include <Plume/PlumeRibbonUvSettings.h>

namespace rocks {

// 실행 설정이 복사해 가진 켜진 Ribbon 렌더러 하나다(Docs/Design/Plume/10-Renderers/
// 10.14-Pu7RibbonMeshLight.ko.md 10.14.5절·10.15-Pu7bRibbonVertexData.ko.md 10.15.8절 — 렌더러
// 객체를 프레임 사이에 빌리지 않는다). 평활 상태와 프레임마다의 정점 자료는 장면 표현의
// 렌더러 상태가 가진다(10.21-Pu7eRenderConnection.ko.md 10.21.4절).
// - emitter: 이미터 slot 번호, renderer: 그 slot의 PlumeSlotRenderers 목록 안 번호(읽기 경로에서는
//   판 renderers 번호와 같다).
// - sortOrderHint: 렌더러 그리기 순서 힌트.
// - layout: 컴파일 결과 입자 layout으로 푼 열.
// - shape: 단면(PlumeBuildRibbonShape — Custom 정점이 512개보다 많으면 Plane).
// - tessellation·generation: 나눔 설정과 정점 자료 설정(PlumeMakeRibbonTessellationSettings·
//   PlumeMakeRibbonGenerationConfig).
// - uv0·uv1: 렌더러의 UV 채널 설정 값 복사(PlumeRibbonGenerationInput이 참조한다).
// - draw: 그리기 설정 사본(10.21-Pu7eRenderConnection.ko.md 10.21.2절).
// - enabled: layout EnabledBinding()의 리더(enabled 정책 — 원소 0개면 binding 없음, 1개).
// - material: 머티리얼 참조·User binding·덮어쓰기 사본(10.18.6절 규칙 — Sprite와 같다).
// layout의 입자가 아닌 binding(ParameterBindings)은 UE처럼 쓰지 않는다(UE 리본은 parameter store를
// 읽지 않는다 — 실행 설정을 만들 때 binding마다 Warning, PUD466).
//
// 사용 예:
//   for (const PlumeRuntimeRibbonRenderer& ribbon : data.ribbonRenderers) {
//       PlumeRibbonGenerationInput input(particles, ribbon.layout, ribbon.generation, ribbon.uv0,
//                                        ribbon.uv1);
//       auto made = PlumeGenerateRibbonVertexData(input, vertexData);
//   }
//
// 수명: 실행 설정(PlumeSystemRuntimeData)이 가진다. layout 문자열과 단면 배열은 그 allocator에서
// 빌린다.
struct PlumeRuntimeRibbonRenderer {
    explicit PlumeRuntimeRibbonRenderer(Allocator& allocator) noexcept
        : layout(allocator), shape(allocator), enabled(allocator), material(allocator) {
    }

    uint32 emitter = 0;
    uint32 renderer = 0;
    int32 sortOrderHint = 0;
    PlumeRibbonLayout layout;
    PlumeRibbonShape shape;
    PlumeRibbonTessellationSettings tessellation;
    PlumeRibbonGenerationConfig generation;
    PlumeRibbonUvSettings uv0;
    PlumeRibbonUvSettings uv1;
    PlumeRibbonDrawSettings draw;
    PlumeRendererParameterReader enabled;
    PlumeRendererMaterialSettings material;
};

} // namespace rocks
