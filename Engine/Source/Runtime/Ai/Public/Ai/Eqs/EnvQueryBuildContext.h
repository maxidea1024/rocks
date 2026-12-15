#pragma once

#include <Ai/Eqs/EnvQueryRuntimeGenerator.h>
#include <Ai/Eqs/EnvQueryRuntimeTest.h>
#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
class EnvQueryTemplateBuilder;
class TypeRegistry;

// 에셋 노드가 실행 노드를 만들 때 받는 값이다(Docs/Design/AiRuntime 11.6·11.7절). template
// 만들기가 노드마다 준다. 에셋 범위 안에서만 산다(보관하지 않는다).
//
// 사용 예(context를 쓰는 시험):
//   Result<UniquePtr<EnvQueryRuntimeTest>>
//   MyTest::CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept {
//       if (auto checked = context.CheckContextType(target, "target"); !checked) {
//           return Result<UniquePtr<EnvQueryRuntimeTest>>::Failure(checked.Error());
//       }
//       return context.MakeTest<MyTestRuntime>(target);
//   }
class ROCKS_AI_API EnvQueryBuildContext {
public:
    EnvQueryBuildContext(const EnvQueryBuildContext&) = delete;
    EnvQueryBuildContext& operator=(const EnvQueryBuildContext&) = delete;

    // 실행 노드를 만들 allocator다(template allocator).
    Allocator& NodeAllocator() const noexcept {
        return allocator_;
    }

    // T 실행 생성기를 NodeAllocator로 만든다(T 생성자 첫 인자는 Allocator&). 오류: 할당 실패.
    template <class T, class... Args>
    Result<UniquePtr<EnvQueryRuntimeGenerator>> MakeGenerator(Args&&... args) const noexcept {
        auto made = UniquePtr<T>::TryMake(allocator_, allocator_, Forward<Args>(args)...);
        if (!made) {
            return Result<UniquePtr<EnvQueryRuntimeGenerator>>::Failure(made.Error());
        }

        return Result<UniquePtr<EnvQueryRuntimeGenerator>>::Success(
            UniquePtr<EnvQueryRuntimeGenerator>(Move(made.Value())));
    }

    // T 실행 시험을 NodeAllocator로 만든다(T 생성자 첫 인자는 Allocator&). 오류: 할당 실패.
    template <class T, class... Args>
    Result<UniquePtr<EnvQueryRuntimeTest>> MakeTest(Args&&... args) const noexcept {
        auto made = UniquePtr<T>::TryMake(allocator_, allocator_, Forward<Args>(args)...);
        if (!made) {
            return Result<UniquePtr<EnvQueryRuntimeTest>>::Failure(made.Error());
        }

        return Result<UniquePtr<EnvQueryRuntimeTest>>::Success(
            UniquePtr<EnvQueryRuntimeTest>(Move(made.Value())));
    }

    // 하위 생성기 에셋(Composite 자식)의 실행 생성기를 만든다(기반 설정 포함). 오류: null
    // InvalidArgument, Borrow 오류, 그 생성기의 만들기 오류(원인 Error 로그).
    Result<UniquePtr<EnvQueryRuntimeGenerator>> CreateGenerator(ObjectHandle generator) noexcept;

    // context 형식 id를 검사한다(11.7절 형식 검사): 0이면 통과(UE null 클래스), 아니면
    // TypeRegistry에 있고 EnvQueryContext 파생이며 Item이거나 context 표에 있어야 한다. 어긋나면
    // Error `Query [{Query}] node [{Node}] {Field} is invalid: {Reason}` 뒤 InvalidArgument.
    Result<void> CheckContextType(const Guid& context, StringView field) const noexcept;

    // Actor 클래스 id를 검사한다: TypeRegistry에 있는 Actor 파생 클래스여야 한다(0도 오류).
    // 어긋나면 위와 같은 Error 뒤 InvalidArgument.
    Result<void> CheckActorClass(const Guid& actorClass, StringView field) const noexcept;

    // 클래스 id를 검사한다: TypeRegistry에 있고 base 파생이어야 한다(0도 오류 — 12.6절 개정 49).
    // 어긋나면 위와 같은 Error 뒤 InvalidArgument.
    // 예: context.CheckDerivedClass(volumeClass, TypeIdOf<Volume>(), "volumeClass");
    Result<void> CheckDerivedClass(const Guid& type, const Guid& base,
                                   StringView field) const noexcept;

    ObjectRegistry& Assets() const noexcept {
        return assets_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    TypeRegistry& Types() const noexcept;

    // 질의 이름이다(로그).
    StringView QueryName() const noexcept {
        return queryName_;
    }

    // 지금 만드는 노드 이름이다(로그).
    StringView NodeName() const noexcept {
        return nodeName_;
    }

private:
    friend class EnvQueryTemplateBuilder;

    EnvQueryBuildContext(EnvQueryTemplateBuilder& builder, ObjectRegistry& assets,
                         const ObjectAccessContext& access, Allocator& allocator) noexcept
        : builder_(builder), assets_(assets), access_(access), allocator_(allocator) {
    }

    EnvQueryTemplateBuilder& builder_;
    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    StringView queryName_;
    StringView nodeName_;
};

} // namespace rocks
