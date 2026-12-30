#include <Graphics/ResourceAccess.h>
#include <TestSupport/Test.h>

// 깊이 attachment 상태 해석 시험이다(Graphics/ResourceAccess.h DepthAttachmentState, RenderBase 8절
// 개정 73): 기본은 readOnly로 정하고, 그래프가 넣은 구간 상태(DepthRead|DepthWrite,
// DepthRead|SRV)는 그대로이며 한 상태로 성립하지 않는 값·깊이 비트 없는 값·쓰기 pass의 DepthWrite
// 없는 값은 거부(Unknown)다.
using namespace rocks;
namespace depth_attachment_state_tests_file {

using namespace rocks::graphics;

TEST(DepthAttachmentState_DefaultsFollowReadOnly) {
    DepthAttachment depth;
    CHECK(DepthAttachmentState(depth) == ResourceAccess::DepthWrite);
    depth.readOnly = true;
    CHECK(DepthAttachmentState(depth) == ResourceAccess::DepthRead);
}

TEST(DepthAttachmentState_KeepsMergedSpanAndRejectsInvalid) {
    const ResourceAccess merged = ResourceAccess::DepthRead | ResourceAccess::DepthWrite;
    DepthAttachment depth;
    depth.readOnly = true;
    depth.stateAccess = merged;
    CHECK(DepthAttachmentState(depth) == merged);
    depth.stateAccess = ResourceAccess::DepthWrite;
    CHECK(DepthAttachmentState(depth) == ResourceAccess::DepthWrite);
    depth.readOnly = false;
    depth.stateAccess = merged;
    CHECK(DepthAttachmentState(depth) == merged);
    // 쓰는 pass는 DepthWrite를 포함해야 한다.
    depth.stateAccess = ResourceAccess::DepthRead;
    CHECK(DepthAttachmentState(depth) == ResourceAccess::Unknown);
    // 읽기 전용 깊이와 SRV 읽기를 합친 구간은 받는다(UE SRVMask|DSVRead). 쓰는 pass에는 안 된다.
    const ResourceAccess sampled =
        ResourceAccess::DepthRead | ResourceAccess::SrvGraphics | ResourceAccess::SrvCompute;
    depth.stateAccess = sampled;
    CHECK(DepthAttachmentState(depth) == ResourceAccess::Unknown);
    depth.readOnly = true;
    CHECK(DepthAttachmentState(depth) == sampled);
    // 한 상태로 성립하지 않는 값(깊이 쓰기 + SRV)과 깊이 비트 없는 값은 거부다.
    depth.stateAccess = ResourceAccess::DepthWrite | ResourceAccess::SrvGraphics;
    CHECK(DepthAttachmentState(depth) == ResourceAccess::Unknown);
    depth.stateAccess = ResourceAccess::SrvGraphics;
    CHECK(DepthAttachmentState(depth) == ResourceAccess::Unknown);
    depth.stateAccess = ResourceAccess::DepthRead | ResourceAccess::RenderTarget;
    CHECK(DepthAttachmentState(depth) == ResourceAccess::Unknown);
}

} // namespace depth_attachment_state_tests_file
