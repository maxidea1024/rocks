#pragma once

#include <Object/AssetId.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor {

// World 문서의 저장 전 hook이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.17절 1 — UE
// ALandscapeProxy::PreSave 자리). WorldDocument::SaveLevel·자동 저장 사본이 검사를 마치고 패키지를
// 쓰기 직전에 부른다(copy는 자동 저장 사본이면 참). 실패를 돌려주지 않는다 — 저장을 막지 않고,
// 처리하지 못한 것은 hook이 Error 로그로 남긴다. 돌아올 때 기록부를 쉬게(열린 Transaction·편집·
// 구간 없음) 두고 drag를 열지 않는다(어기면 Fatal). World를 바꿨으면 스스로 Settle한다(정착하지
// 않았으면 저장은 Busy). hook 안의 같은 문서 저장은 Busy다. 편집 레벨 세션은 이것으로 편집 World
// 서비스(EditorWorldServices::NotifySaving)를 부른다.
//
// 사용 예:
//   document.SetSaveHook({[](void* context, World& world, AssetId level, bool copy) noexcept {
//                             static_cast<MergeProcessor*>(context)->Flush(world, level, copy);
//                         },
//                         &processor});
struct WorldSaveHook {
    void (*saving)(void* context, World& world, AssetId level, bool copy) noexcept = nullptr;
    void* context = nullptr;
};

} // namespace rocks::editor
