#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectAccessContext.h>
#include <StateTree/Debugger/StateTreeDebugObserver.h>
#include <StateTree/Debugger/StateTreeDebugText.h>

namespace rocks {

class ObjectRegistry;
class StateTreeTemplate;

namespace tags {
class TagDictionary;
} // namespace tags

// 받은 실행 사건을 지금 trace 세션에 쓰는 관찰자다(Docs/Design/StateTree 14.5절). 채널
// `state_tree`가 꺼져 있으면 아무것도 하지 않는다. 이름과 id도 함께 쓰므로 에셋 없이 읽을 수
// 있다(StateTreeDebug 모듈의 StateTreeRecording).
//
// 기록기 하나로 여러 tree를 받아도 된다. 다만 한 스레드에서 쓴다. registry와 tags는 기록기보다 오래
// 살아야 한다.
//
// World 안의 StateTree는 StateTreeDebugSubsystem(GameplayStateTree)이 이미 걸어 두므로 채널만 켜면
// 된다. World 없이 도는 tree에 직접 건다.
//
// 사용 예:
//   StateTreeTraceRecorder recorder(allocator, &registry, access, &tags);
//   data.SetDebugObserver(&recorder);   // 채널은 --trace=state_tree 등으로 켠다
class ROCKS_STATETREE_API StateTreeTraceRecorder final : public StateTreeDebugObserver {
public:
    // registry가 없으면 주인과 origin의 이름이 비고 노드 값의 글이 없다. tags가 없으면 event의
    // 태그가 id 글이다.
    explicit StateTreeTraceRecorder(Allocator& allocator, ObjectRegistry* registry = nullptr,
                                    const ObjectAccessContext& access = {},
                                    const tags::TagDictionary* tags = nullptr) noexcept;
    ~StateTreeTraceRecorder() noexcept override;

    StateTreeTraceRecorder(const StateTreeTraceRecorder&) = delete;
    StateTreeTraceRecorder& operator=(const StateTreeTraceRecorder&) = delete;

    // 채널 `state_tree`가 켜져 있는지다(relaxed 읽기 한 번).
    static bool IsEnabled() noexcept;

    void OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept override;

private:
    // 세션이 바뀌었으면 쓴 것의 기억을 비운다.
    void SyncSession() noexcept;
    // 도는 중에 처음 보는 실행이면 지금 활성 경로를 먼저 쓴다.
    void Introduce(const StateTreeDebugEvent& event) noexcept;
    // templ의 정의 가운데 아직 쓰지 못한 것을 쓴다.
    void Define(const StateTreeTemplate& templ) noexcept;
    // 정의 하나를 쓴다. 쓰지 못했으면 거짓이다. item은 에셋, 상태, 노드, 전환 순의 번호다.
    bool DefineItem(const StateTreeTemplate& templ, uint32 item) noexcept;
    // 사건과 거기 딸린 기록을 쓴다.
    void WriteEvent(const StateTreeDebugEvent& event) noexcept;
    // 실행의 host, 주인, 에셋을 쓴다.
    void WriteRun(const StateTreeDebugEvent& event, uint64 tick) noexcept;
    void WritePath(const StateTreeDebugEvent& event, uint64 tick) noexcept;
    void WriteMessage(const StateTreeDebugEvent& event, uint64 tick) noexcept;
    void WriteNodeData(const StateTreeDebugEvent& event, uint64 tick) noexcept;

    Allocator* allocator_;
    StateTreeDebugText text_;
    // 아래 둘을 쓴 trace 세션이다.
    uint64 session_ = 0;
    // 에셋 번호 → 쓴 정의 수다.
    HashMap<uint32, uint32> defined_;
    // 시작이나 활성 경로를 쓴 실행이다.
    HashSet<uint64> runs_;
};

} // namespace rocks
