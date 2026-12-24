#pragma once

#include <Core/Text/StringView.h>
#include <Plume/PlumeRenderDefaults.h>

namespace rocks {

// 렌더러가 binding 이름을 모을 때의 문맥이다(Docs/Design/Plume/10-Renderers/
// 10.12-Pu6SpriteRenderer.ko.md 10.12.4절).
// - sourceEmitterName: 렌더러가 든 이미터의 고유 이름(이미터 이름공간 binding을 푼다).
// - renderDefaults: 프로젝트 렌더 기본값(AutoDetect motion vector 판정).
//
// 사용 예:
//   PlumeRendererBindingContext context{emitter.name.View(), project.renderDefaults};
//   sprite.CollectBoundAttributes(context, names);
//
// 수명: sourceEmitterName이 가리키는 문자열은 이 문맥을 넘긴 호출 동안만 유효하면 된다(복사하지
// 않는다).
struct PlumeRendererBindingContext {
    StringView sourceEmitterName;
    PlumeRenderDefaults renderDefaults;
};

} // namespace rocks
