#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <SmartObjects/SmartObjectRuntimeBehavior.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
class SmartObjectTemplateBuilder;

// SmartObjectBehaviorDefinition::CreateRuntimeBehavior가 받는 값이다(Docs/Design/SmartObject
// 3.3절). 만드는 동안만 산다(보관하지 않는다).
//
// 사용 예:
//   return context.MakeBehavior<SitRuntimeBehavior>(sitTime);
class ROCKS_SMARTOBJECTS_API SmartObjectBuildContext {
public:
    SmartObjectBuildContext(const SmartObjectBuildContext&) = delete;
    SmartObjectBuildContext& operator=(const SmartObjectBuildContext&) = delete;

    // 실행 행동과 그 값이 쓰는 allocator다. 실행 사본보다 오래 산다.
    Allocator& BehaviorAllocator() const noexcept {
        return allocator_;
    }

    // 실행 행동 T(SmartObjectRuntimeBehavior 파생)를 만든다. 오류: 할당 실패.
    template <class T, class... Args>
    Result<UniquePtr<SmartObjectRuntimeBehavior>> MakeBehavior(Args&&... args) const noexcept {
        using Made = Result<UniquePtr<SmartObjectRuntimeBehavior>>;
        auto made = UniquePtr<T>::TryMake(allocator_, Forward<Args>(args)...);
        if (!made) {
            return Made::Failure(made.Error());
        }

        return Made::Success(UniquePtr<SmartObjectRuntimeBehavior>(Move(made.Value())));
    }

    // 에셋 Registry와 접근 문맥이다.
    ObjectRegistry& Assets() const noexcept {
        return assets_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    // 정의 에셋 이름이다(로그).
    StringView DefinitionName() const noexcept {
        return definitionName_;
    }

private:
    friend class SmartObjectTemplateBuilder;

    SmartObjectBuildContext(ObjectRegistry& assets, const ObjectAccessContext& access,
                            Allocator& allocator) noexcept
        : assets_(assets), access_(access), allocator_(allocator) {
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    StringView definitionName_;
};

} // namespace rocks
