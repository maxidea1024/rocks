#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/PropertyBag.h>
#include <StateTree/StateTreeStateTarget.h>

namespace rocks {

class StateTreeBuildContext;
struct StateTreeScriptReference;
struct StateTreeScriptStateLink;

// 스크립트 노드를 컴파일해 둔 것이다(Docs/Design/StateTree 13.7절). 네 종류의 실행 노드가 함께
// 쓴다.
//
// 사용 예:
//   const StateTreeScriptNodeSetup::Request request{scriptClass.Id(),
//   TypeIdOf<StateTreeScriptTask>(),
//                                                   "StateTreeScriptTask", TaskFunctionNames,
//                                                   instance.inputs, &instance.outputs};
//   auto setup = StateTreeScriptNodeSetup::Make(context, request);
struct StateTreeScriptNodeSetup {
    // 기반 하나의 재정의 가능 함수 상한이다.
    static constexpr usize MaxFunctions = 5;

    // 노드의 설정이다. 부르는 동안만 쓴다.
    struct Request {
        TypeId scriptClass;
        // C++ 기반과 로그에 쓸 이름이다.
        TypeId base;
        StringView baseName;
        // 재정의 가능 함수의 이름이다. 순서가 곧 functions의 번호다.
        Span<const StringView> functions;
        const PropertyBag& inputs;
        // 출력이 없는 종류면 null이다.
        const PropertyBag* outputs = nullptr;
        Span<const StateTreeScriptReference> references;
        Span<const StateTreeScriptStateLink> stateLinks;
    };

    // 스크립트가 이름으로 부르는 전환 대상이다.
    struct Link {
        String name;
        StateTreeStateTarget target;
    };

    explicit StateTreeScriptNodeSetup(Allocator& allocator) noexcept
        : boundInputs(allocator), links(allocator) {
    }

    // 설정을 확인하고 옮긴다. 오류는 Error 로그 뒤 InvalidArgument나 그 사유, 또는 할당 실패다.
    static Result<StateTreeScriptNodeSetup> Make(StateTreeBuildContext& context,
                                                 const Request& request) noexcept;

    // 이름표 하나의 이름이 모두 있고 서로 다른지 본다. 아니면 Error 뒤 InvalidArgument다. table은
    // 로그에 쓴다. Entry는 name 멤버를 가진다.
    template <class Entry>
    static Result<void> CheckNames(StateTreeBuildContext& context, StringView table,
                                   Span<const Entry> entries) noexcept {
        for (usize index = 0; index < entries.Size(); ++index) {
            const StringView name = entries[index].name.View();
            bool repeated = false;
            for (usize before = 0; before < index && !repeated; ++before) {
                repeated = entries[before].name.View() == name;
            }

            if (name.IsEmpty() || repeated) {
                ReportName(context, table, name);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        return Result<void>::Success();
    }

    bool IsBound(const Guid& property) const noexcept;
    // 없으면 null이다.
    const Link* FindLink(StringView name) const noexcept;

    TypeId scriptClass;
    TypeId base;
    Guid functions[MaxFunctions];
    // binding이 걸린 inputs 멤버의 서술 id다.
    Array<Guid> boundInputs;
    // property ref마다 같은 이름과 형식의 멤버 하나다. 객체마다 사본을 만들어 자리와 필드 사이의
    // 임시 값으로 쓴다(13.11절).
    PropertyBag references;
    Array<Link> links;

private:
    static void ReportName(StateTreeBuildContext& context, StringView table,
                           StringView name) noexcept;
};

} // namespace rocks
