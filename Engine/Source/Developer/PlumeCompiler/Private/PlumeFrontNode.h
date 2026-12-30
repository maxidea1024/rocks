#pragma once

#include "PlumeFrontDefaultUse.h"
#include "PlumeFrontNodeState.h"
#include "PlumeFrontNone.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <NodeGraph/NodeTypeDescriptor.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 노드 하나의 번역 상태다. 핀 목록은 노드마다 따로 가진다(다른 노드 핀을 모아도 앞서 돌려준 Span이
// 그대로다).
struct FrontNode {
    explicit FrontNode(Allocator& allocator) noexcept : defaultUses(allocator), pins(allocator) {
    }

    FrontNodeState state = FrontNodeState::Unvisited;
    // 노드가 속한 틀(frames_ 자리)이다.
    uint32 frame = 0;
    // Plume.Call이 연 호출 틀이다(아직이거나 열지 못했으면 FrontNone — 6.12.7절).
    uint32 child = FrontNone;
    bool childTried = false;
    // 호출 이름 검사(CheckCallName)를 이미 통과했다(다시 들어와도 그래프를 다시 훑지 않는다).
    bool nameChecked = false;
    // Plume.MapGet 출력 기본값 핀 쓰임을 정했다(출력 차례 — defaultUses, 06.12.17 PU4f2d1a).
    // 다시 들어와도 다시 정하지 않는다.
    bool defaultsPrepared = false;
    // 기본값 자리(FrontDefaultSite)를 번역기 표에 올렸다(기본값 그래프를 다 낮추면 내린다).
    bool defaultSitePushed = false;
    Array<FrontDefaultUse> defaultUses;
    // Begin Defaults Input 노드를 처음 쓴 단계 틀 기본값 자리의 맵 머리다(defaultsClaimed). 맵
    // 머리가 다른 자리가 또 쓰면 BeginDefaultsShared다(노드는 한 번 낮춰 값이 하나다 — 24.44 리뷰
    // 반영).
    bool defaultsClaimed = false;
    uint32 defaultsHead = 0;
    // StaticSwitch·UsageSelect·TargetSelect가 고른 경우 번호다(못 골랐으면 -1 — 맵 히스토리 걷기,
    // 06.12.17 PU4f2d1b).
    int32 chosenCase = -1;
    // Plume.Call 입구 평가 상태다(06.12.17 PU4f2d1b — 마지막 번역). 기본값 그래프를 기다리며 다시
    // 들어와도 이어서 한다: entryRange는 히스토리 표 구간 자리(없으면 -1), entryCursor는 다음 변수
    // 자리, entryUse는 지금 변수의 기본값 핀 쓰임(entryUseSet이면 정했다).
    bool entryStarted = false;
    int32 entryRange = -1;
    uint32 entryCursor = 0;
    bool entryUseSet = false;
    FrontDefaultUse entryUse = FrontDefaultUse::Unlinked;
    // outputs_ 자리.
    uint32 firstOutput = 0;
    uint32 outputCount = 0;
    bool pinsCollected = false;
    Array<nodegraph::PinDescriptor> pins;
};

} // namespace rocks::plume_compiler_detail
