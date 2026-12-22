#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// 옮긴 Level을 저장하는 동안 Scene Component의 상대 Transform을 레벨 좌표로 되돌려 두는 구간이다
// (Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42절 T5 — UE OnPreSaveWorld·OnPostSaveWorld의
// RemoveEditorTransform·ApplyEditorTransform 대응). Begin은 level이 World에 편입된 Level이고
// World::GetLevelTransform이 항등이 아닐 때만 바꾼다: Level actors·spawnedActors의 Scene
// Component마다 T2와 같은 성분(그 순간의 부착 부모·절대 플래그 기준)에 역변환을 적용한다. 편입하지
// 않은 임시 Registry의 Level(쿠커·복제 hook)과 항등 Level은 아무것도 바꾸지 않는다. End(또는 소멸 —
// 실패 경로 포함)가 원래 값으로 되돌린다. 변경 통지·dirty·Transaction 기록·월드 행렬 갱신을 하지
// 않는다(저장은 Game 스레드 동기이고 인코딩은 필드만 읽는다). 소유 스레드 전용이고, 구간 동안
// Component를 파괴하거나 다른 곳에서 빌리지 않는다.
//
// 사용 예(EncodeLevelBody):
//   LevelTransformSaveSwap transformSwap(allocator);
//   if (auto begun = transformSwap.Begin(objects, access, level); !begun) { return begun; }
//   ...   // level 인코딩 — 상대 Transform이 레벨 좌표다
//   // 범위 끝에서 되돌린다
class ROCKS_WORLD_API LevelTransformSaveSwap {
public:
    // allocator는 되돌릴 값 목록이 쓴다(구간보다 오래 산다).
    explicit LevelTransformSaveSwap(Allocator& allocator) noexcept;

    ~LevelTransformSaveSwap();

    LevelTransformSaveSwap(const LevelTransformSaveSwap&) = delete;
    LevelTransformSaveSwap& operator=(const LevelTransformSaveSwap&) = delete;

    // level의 Scene Component 상대 Transform을 레벨 좌표로 바꾼다. 오류: 이미 시작한 구간
    // InvalidArgument, level이 Level이 아님 TypeMismatch, 편입한 Level인데 World 장부에 없음
    // StaleHandle, 객체 접근 오류(StaleHandle·Destroyed·Busy·WrongThread)는 그 오류, 할당 실패.
    // 실패하면 바꾼 것을 모두 되돌리고 돌아온다.
    Result<void> Begin(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle level) noexcept;

    // 바꾼 값을 되돌린다(구간이 없으면 아무것도 하지 않는다). Component에 다시 닿지 못하면(계약
    // 위반 — 구간 동안 파괴·다른 borrow) 월드 좌표가 레벨 좌표로 남으므로 Fatal이다.
    void End() noexcept;

    // 값을 바꾼 Scene Component 수다(시험·진단용 — 구간 밖에서는 0).
    usize ChangedCount() const noexcept {
        return components_.Size();
    }

private:
    ObjectRegistry* registry_ = nullptr;
    // 접근 문맥은 값으로 쥔다(World::Access()는 임시값을 돌려준다 — 구간 끝까지 살지 않는다).
    ObjectAccessContext access_{};
    // 바꾼 Component와 그 원래 상대 Transform이다(같은 위치끼리 짝).
    Array<ObjectHandle> components_;
    Array<Transform> relatives_;
    bool active_ = false;
};

} // namespace rocks
