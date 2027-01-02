#pragma once

#include <Base/Guid.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>

namespace rocks {

struct PrefabInstanceRecord;
class PrefabWorld;

} // namespace rocks

namespace rocks::editor::detail {

// 편집 World의 prefab 인스턴스마다 쥔 명시 override 표지다(Docs/Design/Prefab/38-Pf10Stages.ko.md
// 16.45.17절 "명시 표지(E9)"). 열쇠는 인스턴스의 World 안 열쇠(PrefabInstanceRecord::key)라,
// 지웠다가 되살린 인스턴스에도 이어진다. 지운 인스턴스의 표지는 이 저장소가 끝날 때까지 남는다.
//
// 소유 스레드 전용이다.
class PrefabMarkStore {
public:
    PrefabMarkStore(Allocator& allocator, PrefabWorld& prefabs) noexcept;
    PrefabMarkStore(const PrefabMarkStore&) = delete;
    PrefabMarkStore& operator=(const PrefabMarkStore&) = delete;

    // 인스턴스 record의 표지다. 처음 물으면 저장돼 있던 override로 채운다. 같은 열쇠라도 Level이
    // 다르면 레벨을 뺐다가 다시 연 것이므로 새로 채운다. 다음 Acquire까지 유효하다. 오류:
    // SeedPrefabExplicitOverrides의 오류, 할당 실패(다음 호출이 다시 채운다).
    Result<PrefabExplicitOverrides*> Acquire(const PrefabInstanceRecord& record) noexcept;

    // level에 있던 인스턴스 key의 표지다. 채운 적이 없거나 그 뒤 레벨을 다시 열었으면 null이다.
    PrefabExplicitOverrides* Find(const Guid& key, ObjectHandle level) noexcept;

private:
    struct Entry {
        ObjectHandle level{};
        UniquePtr<PrefabExplicitOverrides> marks;
    };

    Allocator& allocator_;
    PrefabWorld& prefabs_;
    HashMap<Guid, Entry> entries_;
};

} // namespace rocks::editor::detail
