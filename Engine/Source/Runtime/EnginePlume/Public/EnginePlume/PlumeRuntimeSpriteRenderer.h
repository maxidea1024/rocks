#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <EnginePlume/PlumeRendererMaterialSettings.h>
#include <EnginePlume/PlumeSpriteDrawSettings.h>
#include <Plume/PlumeRendererParameterReader.h>
#include <Plume/PlumeSpriteLayout.h>

namespace rocks {

// 실행 설정이 복사해 가진 켜진 Sprite 렌더러 하나다(Docs/Design/Plume/10-Renderers/
// 10.12-Pu6SpriteRenderer.ko.md 10.12.5절, 10.18-Pu6cRenderData.ko.md 10.18.5절 — 렌더러 객체를
// 프레임 사이에 빌리지 않는다).
// - emitter: 이미터 slot 번호, renderer: 그 slot의 PlumeSlotRenderers 목록 안 번호(읽기 경로에서는
//   판 renderers 번호와 같다).
// - sortOrderHint: 렌더러 그리기 순서 힌트.
// - drawOrder: 시스템 그리기 순서 목록(PlumeSystemRuntimeData::rendererDrawOrder) 안 자리(PUD425).
// - layout: 컴파일 결과 입자 layout으로 푼 열.
// - settings: 그리기 설정 사본.
// - parameters: layout ParameterBindings()의 리더(속성 정책 — 인스턴스 layout·노출 User로 푼다).
// - enabled: layout EnabledBinding()의 리더(enabled 정책 — 원소 0개면 binding 없음, 1개).
// - visibilityTag: layout VisibilityTagBinding()의 리더(속성 정책 — 원소 0개면 binding 없음, 1개).
// - material: 머티리얼 참조·User binding·덮어쓰기 사본(10.18.6절).
//
// 사용 예:
//   for (const PlumeRuntimeSpriteRenderer& sprite : data.spriteRenderers) {
//       const PlumeRendererColumn& position =
//       sprite.layout.Column(PlumeSpriteLayoutSlot::Position);
//   }
//
// 수명: 실행 설정(PlumeSystemRuntimeData)이 가진다. layout 문자열은 그 allocator에서 빌린다.
struct PlumeRuntimeSpriteRenderer {
    explicit PlumeRuntimeSpriteRenderer(Allocator& allocator) noexcept
        : layout(allocator), settings(allocator), parameters(allocator), enabled(allocator),
          visibilityTag(allocator), material(allocator) {
    }

    uint32 emitter = 0;
    uint32 renderer = 0;
    int32 sortOrderHint = 0;
    uint32 drawOrder = 0;
    PlumeSpriteLayout layout;
    PlumeSpriteDrawSettings settings;
    PlumeRendererParameterReader parameters;
    PlumeRendererParameterReader enabled;
    PlumeRendererParameterReader visibilityTag;
    PlumeRendererMaterialSettings material;
};

} // namespace rocks
