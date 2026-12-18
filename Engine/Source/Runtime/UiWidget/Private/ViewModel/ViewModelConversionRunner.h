#pragma once

#include "ViewModelViewData.h"
#include <Core/Memory/SharedPtr.h>
#include <Object/FunctionCall.h>
#include <UiWidget/Binding/WidgetFieldBindings.h>

namespace rocks::ui {

// 결합 하나의 변환 실행기다(53.5.3절 7항 — UE 변환 함수 호출). ConnectBindings가 소스가 정해진 뒤
// 새로 만든다(인자 소스 handle을 그때 잡는다 — 소스가 바뀌면 다시 만든다). 실행은 인자마다 지금 끝
// 객체를 읽어 쓰고(상수는 Compile 값) 함수를 불러 반환 값을 대상 setter로 쓴다. 통지 delegate
// 안에서 부르므로 WidgetViewModels를 다시 빌리지 않는다. 소유 스레드 전용이다.
class ViewModelConversionRunner {
public:
    ViewModelConversionRunner(Allocator& allocator, FunctionHandle function) noexcept;
    ViewModelConversionRunner(const ViewModelConversionRunner&) = delete;
    ViewModelConversionRunner& operator=(const ViewModelConversionRunner&) = delete;

    // view의 변환 conversion을 준비한 실행기다. roots는 인자마다 소스 handle(상수 인자는 빈 값),
    // self는 멤버 함수의 대상 UserWidget, write는 대상 setter다. 오류: 함수 찾기·호출 준비의 오류.
    static Result<SharedPtr<ViewModelConversionRunner>>
    Create(Allocator& allocator, ObjectRegistry& objects,
           const SharedPtr<const ViewModelViewData>& view, usize conversion,
           Span<const ObjectHandle> roots, ObjectHandle self,
           WidgetFieldBindings::Setter write) noexcept;
    // 지금 인자 값으로 함수를 불러 반환 값을 target에 쓴다. 인자 소스나 경로 끝이 비었으면 실행하지
    // 않고 false다. 읽기·호출·쓰기 오류는 그대로다.
    Result<bool> Execute(ObjectRegistry& objects, ObjectHandle target) noexcept;
    // 마지막 Execute가 빈 인자로 false였을 때 빈 인자가 모두 선택 정의 소스였는지다(선택이면
    // 알리지 않는다 — 53.5.4절 11항).
    bool LastEmptyWasOptional() const noexcept;

private:
    // from부터 끝이 빈 인자가 모두 선택 정의 소스인지다(Construct의 판정과 같다 — 53.5.4절 11항).
    bool EmptyArgumentsOptional(ObjectRegistry& objects, usize from) const noexcept;
    FunctionCall call_;
    SharedPtr<const ViewModelViewData> view_;
    usize conversion_ = IndexNone;
    Array<ObjectHandle> roots_;
    ObjectHandle self_{};
    WidgetFieldBindings::Setter write_;
    bool emptyOptional_ = false;
};

} // namespace rocks::ui
