#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumeMeshLayout.h>
#include <Plume/PlumeMeshRendererSettings.h>
#include <Plume/PlumeRendererParameterReader.h>
#include <Plume/PlumeUserObjectReader.h>

namespace rocks {

// 실행 설정이 복사해 가진 켜진 Mesh 렌더러 하나다(Docs/Design/Plume/10-Renderers/
// 10.14-Pu7RibbonMeshLight.ko.md 10.14.5절, 10.17-Pu7dMeshPrep.ko.md 10.17.5절 — 렌더러 객체를
// 프레임 사이에 빌리지 않는다). mesh나 meshUser가 있는 원소가 없는 렌더러는 만들지 않는다(UE
// CreateEmitterRenderer — 경고). 리더의 User 번호·풀린 메시 목록·경고 목록은 이미터 인스턴스의
// 렌더러 상태로 PU7e가 둔다.
// - emitter: 이미터 slot 번호, renderer: 그 slot의 PlumeSlotRenderers 목록 안 번호(읽기 경로에서는
//   판 renderers 번호와 같다).
// - sortOrderHint: 렌더러 그리기 순서 힌트.
// - layout: 컴파일 결과 입자 layout으로 푼 열.
// - settings: 렌더러 설정 사본(PlumeMakeMeshRendererSettings).
// - userObjects: 메시·머티리얼 User 객체 리더(PlumeMeshUserObjectBindings 차례).
// - parameters: layout ParameterBindings()의 리더(속성 정책 — 보이기 tag·메시 번호 등).
//
// 사용 예:
//   for (const PlumeRuntimeMeshRenderer& mesh : data.meshRenderers) {
//       const PlumeRendererColumn& scale = mesh.layout.Column(PlumeMeshLayoutSlot::Scale);
//       const bool overrides = mesh.settings.enableMaterialOverrides;
//   }
//
// 수명: 실행 설정(PlumeSystemRuntimeData)이 가진다. 문자열은 그 allocator에서 빌린다.
struct PlumeRuntimeMeshRenderer {
    explicit PlumeRuntimeMeshRenderer(Allocator& allocator) noexcept
        : layout(allocator), settings(allocator), userObjects(allocator), parameters(allocator) {
    }

    uint32 emitter = 0;
    uint32 renderer = 0;
    int32 sortOrderHint = 0;
    PlumeMeshLayout layout;
    PlumeMeshRendererSettings settings;
    PlumeUserObjectReader userObjects;
    PlumeRendererParameterReader parameters;
};

} // namespace rocks
