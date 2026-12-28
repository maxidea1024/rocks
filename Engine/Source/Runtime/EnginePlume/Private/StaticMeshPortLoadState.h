#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Error.h>

namespace rocks {

// 상주하지 않은 메시 로드의 결과
// 칸이다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.4절 "상주하지 않음").
// 티켓은 끝을 물을 수 없으므로 OnReady callback이 이 칸을 채우고 앞 tick이 읽는다. 인스턴스
// 데이터와 callback이 SharedPtr로 함께 쥔다(인스턴스가 먼저 끝나 취소 답이 늦게 와도 칸이 살아
// 있다). 스레드: callback은 Game lane(Pump 안), 읽기는 묶음 소유 스레드다 — 둘 다 Game 스레드다.
struct StaticMeshPortLoadState {
    bool finished = false;
    ErrorCode error = ErrorCode::None;
    // 성공한 로드의 lease다(다시 만들기까지 상주를 붙잡는다).
    AssetLease lease;
};

} // namespace rocks
