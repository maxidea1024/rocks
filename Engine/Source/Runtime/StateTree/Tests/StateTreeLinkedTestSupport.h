#pragma once

#include "StateTreeDelegateTestSupport.h"

// 여러 frame 실행 시험 공용 도움이다(Docs/Design/StateTree 10.9절, SR4c1).
namespace rocks::state_tree_linked_test {

using namespace state_tree_delegate_test;
using state_tree_exec_test::Calls;
using state_tree_fixture::TestCall;

inline constexpr uint32 EnterExit = Calls(TestCall::EnterState, TestCall::ExitState);

// Root[RT]{Call[CT] → Sub, B[BT], C[CtT]}, Sub[ST]{X[XT], Y[YT]}, 전역 GT다. 시작하면
// Root.Call.Sub.X다.
struct LinkedTree : DelegateScene {
    LinkedTree() noexcept {
        root = Root("Root");
        sub = Subtree(ObjectHandle{}, "Sub");
        call = Linked(root, "Call", sub);
        b = Child(root, "B");
        c = Child(root, "C");
        x = Child(sub, "X");
        y = Child(sub, "Y");
        gt = Task(ObjectHandle{}, "GT");
        rt = Task(root, "RT");
        ct = Task(call, "CT");
        bt = Task(b, "BT");
        cct = Task(c, "CCT");
        st = Task(sub, "ST");
        xt = Task(x, "XT");
        yt = Task(y, "YT");
        ready = Ready() && !gt.IsNull() && !rt.IsNull() && !ct.IsNull() && !bt.IsNull() &&
                !cct.IsNull() && !st.IsNull() && !xt.IsNull() && !yt.IsNull();
    }

    // task가 첫 Tick에 result로 끝나게 한다.
    void Finish(ObjectHandle task, StateTreeRunStatus result) noexcept {
        Get<ProbeTask>(task)->tickResult = result;
    }

    ObjectHandle root;
    ObjectHandle sub;
    ObjectHandle call;
    ObjectHandle b;
    ObjectHandle c;
    ObjectHandle x;
    ObjectHandle y;
    ObjectHandle gt;
    ObjectHandle rt;
    ObjectHandle ct;
    ObjectHandle bt;
    ObjectHandle cct;
    ObjectHandle st;
    ObjectHandle xt;
    ObjectHandle yt;
    bool ready = false;
};

inline uint32 FrameCount(const ExecRun& run) noexcept {
    return static_cast<uint32>(run.context.ActiveStates().Frames().Size());
}

} // namespace rocks::state_tree_linked_test
