#pragma once

#include <Base/Types.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

// 편집 World 서비스 하나다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 4 — 지형
// TNR21). Editor 모듈이 편집 World마다 붙이는 일(예: 지형 병합 처리기 — 기록부 구독)을 시작·끝
// 함수 짝으로 등록한다(EditorWorldServices::Add). started는 편집 World를 연 뒤 그 World와 문서
// 기록부로 불리고(실패하면 그 레벨 열기가 실패한다), ended는 그 World를 놓기 전 기록부·World가
// 살아 있을 때 불린다(기록부 구독을 여기서 뗀다). 둘 다 필수다.
//
// 콜백 안에서 EditorWorldServices::Add는 Busy, 토큰 놓기는 Fatal이고, 레벨 세션의 Open·Close·
// ClosePackage도 Fatal이다(목록을 도는 중이다). started가 불리는 동안 레벨 세션은 열리는 중이다
// (IsOpen은 참이지만 LevelId·dirty·세대는 아직 열기 전 값) — 세션을 조회하지 말고 인자인 World와
// 기록부만 쓴다.
//
// 사용 예(기능 모듈 Startup):
//   auto added = shell->WorldServices().Add(
//       {.name = "TerrainMerge",
//        .started = [](void* context, World& world, TransactionHistory& history) noexcept {
//            return static_cast<MergeProcessor*>(context)->Attach(world, history);
//        },
//        .ended = [](void* context, World& world) noexcept {
//            static_cast<MergeProcessor*>(context)->Detach(world);
//        },
//        .context = &processor_,
//        .lease = context.Lease()});
//   if (!added) {
//       return added.Error();   // 등록 실패(편집 World가 열려 있으면 started 실패도) — Startup
//       실패
//   }
//
//   token_ = Move(added.Value());   // Shutdown: token_.Reset();
struct EditorWorldService {
    // 로그용 이름이다(Add가 복사한다).
    StringView name{};
    Result<void> (*started)(void* context, World& world,
                            TransactionHistory& history) noexcept = nullptr;
    void (*ended)(void* context, World& world) noexcept = nullptr;
    // 두 함수에 넘기는 값이다(등록이 남은 동안 산다).
    void* context = nullptr;
    // 등록한 모듈의 코드 lease다(ModuleStartContext::Lease 사본 — 항목이 남은 동안 코드를 보존).
    ModuleLease lease{};
};

} // namespace rocks::editor
