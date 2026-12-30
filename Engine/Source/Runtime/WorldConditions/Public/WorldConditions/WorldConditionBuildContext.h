#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <WorldConditions/WorldConditionDataRef.h>
#include <WorldConditions/WorldRuntimeCondition.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
class TypeRegistry;
class WorldConditionBuilder;
class WorldConditionContextLayout;

// WorldCondition::CreateRuntimeCondition이 받는 값이다(Docs/Design/SmartObject 2.3절). 만드는
// 동안만 산다(보관하지 않는다).
//
// 사용 예:
//   auto user = context.RequireData("UserActor", TypeIdOf<Actor>());
//   if (!user) { return Result<UniquePtr<WorldRuntimeCondition>>::Failure(user.Error()); }
//   return context.MakeCondition<HasKeyRuntime>(user.Value());
class ROCKS_WORLDCONDITIONS_API WorldConditionBuildContext {
public:
    WorldConditionBuildContext(const WorldConditionBuildContext&) = delete;
    WorldConditionBuildContext& operator=(const WorldConditionBuildContext&) = delete;

    // 실행 조건과 그 값이 쓰는 allocator다. 실행 사본보다 오래 산다.
    Allocator& ConditionAllocator() const noexcept {
        return allocator_;
    }

    // 실행 조건 T(WorldRuntimeCondition 파생)를 만든다. 오류: 할당 실패.
    template <class T, class... Args>
    Result<UniquePtr<WorldRuntimeCondition>> MakeCondition(Args&&... args) const noexcept {
        using Made = Result<UniquePtr<WorldRuntimeCondition>>;
        auto made = UniquePtr<T>::TryMake(allocator_, Forward<Args>(args)...);
        if (!made) {
            return Made::Failure(made.Error());
        }

        return Made::Success(UniquePtr<WorldRuntimeCondition>(Move(made.Value())));
    }

    // 에셋 Registry와 접근 문맥이다.
    ObjectRegistry& Assets() const noexcept {
        return assets_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    TypeRegistry& Types() const noexcept;

    // 식을 가진 에셋 이름과 지금 만드는 조건의 형식 이름이다(로그).
    StringView OwnerName() const noexcept {
        return owner_;
    }

    StringView ConditionName() const noexcept {
        return conditionName_;
    }

    // 이름이 name이고 type으로 읽을 수 있는 문맥 data의 번호다(UE GetContextDataRef). 클래스는
    // 스키마의 형식이 type이거나 그 파생이어야 하고, struct는 같아야 한다. 없거나 맞지 않으면 빈
    // 번호다. 그 data가 없어도 되는 조건이 쓴다.
    WorldConditionDataRef FindData(StringView name, TypeId type) const noexcept;

    // FindData와 같고, 찾지 못하면 Error 뒤 NotFound다.
    Result<WorldConditionDataRef> RequireData(StringView name, TypeId type) const noexcept;

private:
    friend class WorldConditionBuilder;

    WorldConditionBuildContext(ObjectRegistry& assets, const ObjectAccessContext& access,
                               const WorldConditionContextLayout& layout, StringView owner,
                               Allocator& allocator) noexcept
        : assets_(assets), access_(access), layout_(layout), allocator_(allocator), owner_(owner) {
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    const WorldConditionContextLayout& layout_;
    Allocator& allocator_;
    StringView owner_;
    StringView conditionName_;
};

} // namespace rocks
