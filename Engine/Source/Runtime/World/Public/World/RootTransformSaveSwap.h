#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Text/String.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

class SceneComponent;
class World;

// 부착 부모가 저장할 묶음 안에 있는지 답한다. 참이면 그 부착과 상대 Transform을 그대로 둔다.
// 구간을 여는 동안만 부르고, World를 바꾸지 않는다.
struct RootAttachmentFilter {
    bool (*isInside)(ObjectHandle parent, void* user) noexcept = nullptr;
    void* user = nullptr;
};

// Actor 몇 개를 따로 저장하는 동안, 맨 위 root component의 자리를 pivot 기준으로 바꿔 두는
// 구간이다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md 16.45.21절 M1). 레벨에 놓인 Actor로 prefab을
// 만들 때 쓴다. 부모가 없거나 묶음 밖에 있는 root만 바꾼다: 상대 Transform은 World 자리에서 pivot을
// 뺀 값이 되고, 부착 부모와 socket과 절대 표지는 빈다. 묶음 안의 부모에 붙은 root는 그대로다.
//
// End나 소멸이 원래 값으로 되돌린다. 실패해도 되돌린다. 변경 통지, dirty, Transaction 기록, 월드
// 행렬 갱신은 하지 않는다. LevelTransformSaveSwap과 같이 필드만 읽는 동기 저장을 위한 것이다. 소유
// 스레드 전용이고, 구간 동안 component를 파괴하거나 다른 곳에서 빌리지 않는다.
//
// 사용 예:
//   RootTransformSaveSwap swap(allocator);
//   if (auto begun = swap.Begin(world, actors, pivot, filter); !begun) { return begun; }
//   ...            // 인코딩
//   swap.End();    // 이 뒤로 World는 원래 값이다
class ROCKS_WORLD_API RootTransformSaveSwap {
public:
    // allocator는 되돌릴 값 목록이 쓴다(구간보다 오래 산다).
    explicit RootTransformSaveSwap(Allocator& allocator) noexcept;

    ~RootTransformSaveSwap();

    RootTransformSaveSwap(const RootTransformSaveSwap&) = delete;
    RootTransformSaveSwap& operator=(const RootTransformSaveSwap&) = delete;

    // actors의 root component를 바꾼다. actors는 world에 등록된 서로 다른 Actor이고, root가 없는
    // Actor는 건너뛴다. pivot은 World 좌표(cm)다. actors끼리의 부착은 filter에 묻지 않고 안으로
    // 본다. filter가 비면 그 밖의 부모는 모두 밖이다.
    //
    // 오류: 이미 시작한 구간이나 유한하지 않은 pivot InvalidArgument, 밖의 부모 때문에 기울어져
    // 위치·회전·크기로 적을 수 없는 root Unsupported(Error 로그), 크기가 0인 밖의 부모
    // InvalidArgument, 객체 접근 오류, 할당 실패. 실패하면 모두 원래 값이다.
    Result<void> Begin(World& world, Span<const ObjectHandle> actors, const Vec3d& pivot,
                       const RootAttachmentFilter& filter = {}) noexcept;

    // 바꾼 값을 되돌린다(구간이 없으면 아무것도 하지 않는다). component에 다시 닿지 못하면 World에
    // 저장용 값이 남으므로 Fatal이다.
    void End() noexcept;

    // 값을 바꾼 component 수다(구간 밖에서는 0).
    usize ChangedCount() const noexcept {
        return exchanged_;
    }

private:
    // component의 다섯 값과 저장용 값을 맞바꾼다. 실패하지 않는다.
    struct Saved;
    static void Exchange(SceneComponent& component, Saved& saved) noexcept;

    // 바꾼 component와, 지금 component에 없는 쪽의 값이다(구간 안에서는 원래 값).
    struct Saved {
        explicit Saved(Allocator& allocator) noexcept : socket(allocator) {
        }

        ObjectHandle component{};
        Transform relative;
        WeakObjectRef<SceneComponent> parent;
        String socket;
        bool absoluteLocation = false;
        bool absoluteRotation = false;
        bool absoluteScale = false;
    };

    ObjectRegistry* registry_ = nullptr;
    // 접근 문맥은 값으로 쥔다(World::Access()는 임시값을 돌려준다).
    ObjectAccessContext access_{};
    Array<Saved> saved_;
    // saved_ 앞쪽에서 실제로 맞바꾼 수다.
    usize exchanged_ = 0;
    bool active_ = false;
};

} // namespace rocks
