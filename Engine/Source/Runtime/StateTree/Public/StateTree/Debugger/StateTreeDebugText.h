#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/BudgetAllocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <StateTree/Debugger/StateTreeTraceLayout.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

class ObjectRegistry;
class StateTreeTemplate;
class String;
struct StateTreeDebugEvent;
struct StateTreeEvent;

namespace tags {
class TagDictionary;
} // namespace tags

// 실행 사건의 값과 이름을 글로 바꾼다(Docs/Design/StateTree 14.5·14.7절). trace 기록기와 바로 쓰는
// 기록기(StateTreeDebug 모듈의 StateTreeRecorder)가 함께 써서 두 기록의 글이 같다.
//
// 수명: registry와 tags는 부르는 동안 살아 있어야 한다. 스레드: 사건을 받는 스레드에서만 쓴다.
class ROCKS_STATETREE_API StateTreeDebugText {
public:
    // registry가 없으면 주인과 origin의 이름, 노드 값이 비고, tags가 없으면 태그가 id 글이다.
    StateTreeDebugText(Allocator& allocator, ObjectRegistry* registry,
                       const ObjectAccessContext& access, const tags::TagDictionary* tags) noexcept;
    ~StateTreeDebugText() noexcept;

    StateTreeDebugText(const StateTreeDebugText&) = delete;
    StateTreeDebugText& operator=(const StateTreeDebugText&) = delete;

    // 노드 사건의 instance 값을 JSON 글로 바꾼다. 객체 참조는 `형식:자리.세대`다. Written이 아니면
    // out이 비어 있다. out은 다음 호출까지 유효하다.
    StateTreeTraceValueResult NodeValue(const StateTreeDebugEvent& event, StringView& out) noexcept;

    // event의 태그 이름을 out 뒤에 붙인다. 사전에 없으면 id다. 태그가 없으면 붙이지 않는다. 오류:
    // 할당 실패.
    Result<void> EventTag(const StateTreeEvent& event, StringBuilderBase& out) const noexcept;

    // event를 보낸 쪽의 이름이다. 없으면 빈 lease다.
    NameLease EventOrigin(const StateTreeEvent& event) const noexcept;

    // 주인 객체의 이름과 형식 이름을 out에 둔다. 읽지 못한 것은 빈 글이다. 오류: 할당 실패.
    Result<void> Owner(ObjectHandle owner, String& name, String& type) const noexcept;

    // 노드를 가진 상태다. evaluator·전역 task·property function은 무효다. 전환의 condition이면 그
    // 소스 상태다.
    static StateTreeStateHandle StateOfNode(const StateTreeTemplate& templ, uint32 node) noexcept;

    // 노드 instance의 형식 이름이다(없으면 빈 글).
    static StringView InstanceType(const StateTreeTemplate& templ, uint32 node) noexcept;

private:
    Allocator* allocator_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    const tags::TagDictionary* tags_;
    // 상한을 넘는 값은 다 만들기 전에 그친다.
    BudgetAllocator valueMemory_;
    StringBuilder<256> value_;
};

} // namespace rocks
