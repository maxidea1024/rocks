#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyBag.h>
#include <StateTree/StateTreeExternalDataHandle.h>

namespace rocks {

class StateTreeCompiler;

// 노드·스키마가 외부 data를 연결하는 값이다(UE FStateTreeLinker — Docs/Design/StateTree 6.4절).
// 컴파일이 하나 만들어 노드 만들기 문맥(StateTreeBuildContext::Linker)과 스키마 Link에 준다.
// 컴파일 동안만 산다.
//
// 사용 예(실행 노드를 만들며 subsystem을 연결한다):
//   auto linked = context.Linker().LinkExternalData<MySubsystem>(
//       StateTreeExternalDataRequirement::Required);
//   if (!linked) { return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(linked.Error()); }
//   return context.MakeNode<MyRuntime>(linked.Value());
class ROCKS_STATETREE_API StateTreeLinker {
public:
    StateTreeLinker(const StateTreeLinker&) = delete;
    StateTreeLinker& operator=(const StateTreeLinker&) = delete;

    // 외부 data 하나를 연결한다. 같은 (형식, 요구)는 한 서술을 같이 쓴다. 오류(Error 로그 뒤):
    // 등록되지 않은 형식 NotFound, enum 형식 TypeMismatch, 스키마가 거부 InvalidArgument, 문맥 +
    // 외부 수 상한 CapacityExceeded, 할당 실패.
    Result<StateTreeExternalDataHandle>
    LinkExternalData(TypeId type, StateTreeExternalDataRequirement requirement) noexcept;

    // TypeIdOf<T>()로 위를 부른다. T의 MetaCompiler 생성 헤더가 먼저 포함돼야 한다.
    template <class T>
    Result<StateTreeExternalDataHandle>
    LinkExternalData(StateTreeExternalDataRequirement requirement) noexcept {
        return LinkExternalData(TypeIdOf<T>(), requirement);
    }

    // 노드가 실행 중에 돌릴 다른 StateTree 에셋을 연결한다(Docs/Design/StateTree 11.17절). 그
    // 에셋은 StateTreeTemplate::LinkedAssets에 든다. 오류(Error 로그 뒤): 자기 에셋이나 스키마 없는
    // 에셋 InvalidArgument, 스키마 클래스가 다름 TypeMismatch, 빌리기·할당 실패는 그 오류.
    //
    // 사용 예(CreateRuntimeNode):
    //   if (auto linked = context.Linker().LinkTree(asset); !linked) {
    //       return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(linked.Error());
    //   }
    Result<void> LinkTree(ObjectHandle asset) noexcept;

    // asset의 전역 매개변수 가운데 overrides가 가리킨 서술만 든 묶음이다. 값은 values의 것이다.
    // asset과 맞지 않는 id는 Warning이고 넣지 않는다. 실행 쪽이 이 값을 부른 template의 기본값에
    // 얹는다. 오류(Error 로그 뒤): 빌리기·할당 실패.
    Result<PropertyBag> LinkTreeParameters(ObjectHandle asset, const PropertyBag& values,
                                           Span<const Guid> overrides) noexcept;

    // 지금까지 실패한 연결 수다(UE GetStatus — 컴파일이 노드 앞뒤로 비교한다).
    uint32 FailureCount() const noexcept {
        return failures_;
    }

private:
    friend class StateTreeCompiler;

    explicit StateTreeLinker(StateTreeCompiler& compiler) noexcept : compiler_(compiler) {
    }

    StateTreeCompiler& compiler_;
    uint32 failures_ = 0;
};

} // namespace rocks
