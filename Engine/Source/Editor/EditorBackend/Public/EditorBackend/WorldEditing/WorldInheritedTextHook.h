#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor {

// World 문서의 물려받은 Text 질의 hook이다(Docs/Design/Localization 6.4절 "LZ5c2b"). 편집 World
// 대상 target의 자리 path(Text 필드)가 Prefab 원형에서 물려받은 에셋 문구 id를 돌려준다 —
// 물려받지 않았거나(Prefab 인스턴스가 아님·원형에 그 자리가 없음·원형 값이 에셋 문구가 아님) 모르면
// null Guid다. 편집 명령 SetText가 id를 둘 수 있는 대상에만 부르고, 지금 id가 이 값과 같으면 새
// id를 준다(원형 id를 레벨 패키지가 다른 원문으로 쓰지 않게). 실패를 돌려주면 그 명령이 그 오류로
// 실패한다(아무것도 쓰지 않는다). World 소유 스레드에서 불리며 World를 바꾸지 않는다. 편집 World에
// PrefabWorld를 두는 쪽이 PrefabEditor FindPrefabInheritedTextId(LZ5c2b2에서 생긴다)로
// 건다(EditorBackend는 PrefabEditor에 의존하지 않는다). 같은 대상의 쓰기 검사(경로 쓰기 검사·문서
// 규칙)보다 먼저 불리므로 질의 오류가 그 거부보다 앞선다.
//
// 사용 예:
//   document.SetInheritedTextHook(
//       {[](void* context, const World&, ObjectHandle target, PropertyPath path) noexcept {
//            return FindPrefabInheritedTextId(*static_cast<PrefabWorld*>(context), target, path);
//        },
//        &prefabs});
struct WorldInheritedTextHook {
    Result<Guid> (*query)(void* context, const World& world, ObjectHandle target,
                          PropertyPath path) noexcept = nullptr;
    void* context = nullptr;
};

} // namespace rocks::editor
