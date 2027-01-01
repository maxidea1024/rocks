#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabPlacementSync.h>

namespace rocks {

class PrefabSubsystem;

} // namespace rocks

namespace rocks::editor {

class WorldDocument;

// 편집 중인 레벨에 놓은 prefab 인스턴스를 저장과 잇는 서비스다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절 "서비스의 수명"). 있는 동안 레벨을 저장하거나 Tryout으로 복제하면
// 인스턴스의 지금 상태에서 배치를 다시 만든다. 인스턴스마다 명시 override 표지를 쥐어, 원형과 같은
// 값으로 고정한 override도 저장에 남긴다.
//
// 수명: EditorLevelSession이 쥔다. 문서가 시작한 뒤에 만들고 World 서비스보다 먼저 있다. 기록부의
// 단계가 가리키므로 문서보다 나중에, World보다 먼저 없앤다.
//
// 편집 World의 소유 스레드 전용이다.
class PrefabEditService {
public:
    // document에 물려받은 문구의 질의를 걸고 subsystem의 배치에 동기화를 건다. subsystem은 공급이
    // 붙어 있어야 한다. 오류: 공급이 없음 NotReady, 동기화가 이미 걸려 있음 AlreadyExists, 할당
    // 실패. 실패하면 아무것도 걸려 있지 않다.
    static Result<UniquePtr<PrefabEditService>>
    Create(Allocator& allocator, PrefabSubsystem& subsystem, WorldDocument& document) noexcept;

    // UniquePtr::TryMake가 쓴다(Create로 만든다).
    PrefabEditService(Allocator& allocator, PrefabWorld& prefabs) noexcept;
    PrefabEditService(const PrefabEditService&) = delete;
    PrefabEditService& operator=(const PrefabEditService&) = delete;

    // 인스턴스 record의 명시 표지다. 처음 물으면 저장돼 있던 override로 채운다. 이
    // 서비스가 있는 동안 유효하다. 오류: SeedPrefabExplicitOverrides의 오류, 할당 실패(다음 호출이
    // 다시 채운다).
    Result<PrefabExplicitOverrides*> Marks(const PrefabInstanceRecord& record) noexcept;

    PrefabPlacementSync& Sync() noexcept {
        return *sync_;
    }

private:
    static Result<void> FillInput(PrefabInstanceId instance, const PrefabInstanceRecord& record,
                                  PrefabPlacementCaptureInput& input, void* user) noexcept;

    Allocator& allocator_;
    PrefabWorld& prefabs_;
    // 열쇠는 인스턴스의 World 안 열쇠(PrefabInstanceRecord::key)다. 지웠다가 되살린 인스턴스도 같은
    // 열쇠라 표지가 이어진다.
    HashMap<Guid, UniquePtr<PrefabExplicitOverrides>> marks_;
    // 표지를 읽으므로 먼저 부순다.
    UniquePtr<PrefabPlacementSync> sync_;
};

} // namespace rocks::editor
