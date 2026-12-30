#pragma once

#include <Abilities/Save/AbilitySaveState.h>
#include <Abilities/Save/AbilityStateLease.h>
#include <Abilities/Script/AbilityRestore.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class AbilitySystemComponent;
class World;

} // namespace rocks

namespace rocks::detail {

// 스크립트가 부른 복구의 목록이다(Docs/Design/Abilities 10.3절). World마다 하나고
// AbilityWorldSystem이 갖는다. 에셋을 읽는 동안 기다렸다가 스크립트 단계의 재개 앞에서 복구하고
// 끝을 알린다.
class ROCKS_ABILITIES_API AbilityRestoreBoard {
public:
    explicit AbilityRestoreBoard(Allocator& allocator) noexcept;

    AbilityRestoreBoard(const AbilityRestoreBoard&) = delete;
    AbilityRestoreBoard& operator=(const AbilityRestoreBoard&) = delete;

    // component를 text의 상태로 복구하기로 한다. 같은 컴포넌트가 앞에 부른 것은 취소된다. 글이
    // 비었거나 깨졌으면 성공하지 못하고 끝난다. 깨졌으면 Warning을 남긴다. 오류: Close 뒤거나
    // 편집 World거나 component가 등록되기 전이면 NotReady, 할당 실패.
    Result<WeakObjectRef<AbilityRestore>> Start(AbilitySystemComponent& component,
                                                StringView text) noexcept;

    // 준비된 것을 복구하고 끝을 알린다. 부른 게임 코드가 Start나 Close를 부를 수 있다.
    void Step(World& world) noexcept;

    // 모두 놓는다. World가 끝날 때 부른다.
    void Close() noexcept;

private:
    struct Record {
        explicit Record(Allocator& allocator) noexcept : state(allocator), lease(allocator) {
        }

        ObjectHandle component;
        RootRef<AbilityRestore> object;
        AbilitySaveState state;
        AbilityStateLease lease;
        // 거짓이면 복구하지 않고 끝을 알린다.
        bool restores = false;
    };

    using Records = Array<SharedPtr<Record>>;

    // text의 에셋을 읽기 시작한다. 오류는 글의 것과 PreloadState의 것이다.
    static Result<void> Read(AbilitySystemComponent& component, StringView text,
                             Record& record) noexcept;
    // component가 World에 있고 곧 사라지지도 않는지다.
    static bool IsHere(World& world, ObjectHandle component) noexcept;
    // 아직 더 기다려야 하는지다.
    static bool IsWaiting(World& world, const Record& record) noexcept;
    static void Finish(World& world, Record& record) noexcept;

    Allocator* allocator_;
    // 부른 순서다.
    Records waiting_;
    // 지난 Step이 끝을 알린 것이다. 그 단계의 스크립트가 결과를 읽는다.
    Records finished_;
    bool closed_ = false;
};

} // namespace rocks::detail
