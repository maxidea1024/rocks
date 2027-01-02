#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks {

// Sparks `World.Rendering`이 가리키는 객체다(Docs/Design/RenderTargetTexture 13장 — Sparks schema
// 이름 `RenderingSystem`). ScriptWorldSubsystem이 묶은 World마다 하나 만들어 ScriptWorldContext의
// `rendering` 필드에 넣는다. 게임 코드는 만들지 않는다.
//
// 멤버는 없다. 렌더링 bridge(ScriptRendering)가 host 정의 엔진 함수로 준다:
// `CreateRenderTarget(width, height, format): RenderTarget?`, `OpenRenderTarget(asset):
// RenderTarget?`, `CreateMaterial(parent): DynamicMaterial?`, 파라미터 컬렉션의 World 값을 다루는
// `SetCollectionScalar(collection, name, value)` 등(Docs/Design/MaterialSystem 9.8절). 그래서
// ScriptWorld는 렌더 모듈을 모른다.
//
// 사용 예(Sparks):
//   class Screen : Actor {
//       var Target: RenderTarget? = null;
//       on Enable() {
//           Target = World.Rendering.CreateRenderTarget(
//               256, 256, RenderTargetTextureFormat.RGBA8);
//           Target?.Clear(Color(R: 1.0, G: 0.0, B: 0.0, A: 1.0));
//       }
//   }
//
// 수명과 스레드는 ScriptAudioSystem과 같다: 문맥 객체의 강한 참조가 쥐는 transient 객체이고,
// World의 게임 스레드에서만 접근한다.
ROCKS_CLASS(ScriptType, Name = "RenderingSystem")
class ROCKS_SCRIPTWORLD_API ScriptRenderingSystem : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptRenderingSystem(Allocator&) noexcept {
    }
};

} // namespace rocks
