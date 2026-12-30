#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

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
// 콜백(started·ended·saving·packagesChanged·tick·suspended) 안에서 EditorWorldServices::Add는 Busy,
// 토큰 놓기·Tick·레벨 저장은 Fatal이고(OpenAsset·AssetPackages는 쓸 수 있다 — ended 안 제외), 레벨
// 세션의 Open·Close·ClosePackage도 Fatal이다(목록을 도는 중이다). started가 불리는 동안 레벨 세션은
// 열리는 중이다(IsOpen은 참이지만 LevelId·dirty·세대는 아직 열기 전 값) — 세션을 조회하지 말고
// 인자인 World와 기록부만 쓴다.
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
    // 선택 — 저장 전 함수다(40.17절 1 — UE ALandscapeProxy::PreSave 자리). 그 World의 레벨 패키지
    // level을 쓰기 직전에 불린다(copy는 자동 저장 사본이면 참). 실패를 돌려주지 않는다 — 처리하지
    // 못한 것은 Error 로그로 남긴다. 돌아올 때 Transaction·편집·기록 없는 편집 구간을 열어 두거나
    // drag를 열면 Fatal이고, World를 바꿨으면 스스로 Settle한다(정착하지 않으면 저장은 Busy). 비면
    // 부르지 않는다.
    void (*saving)(void* context, World& world, AssetId level, bool copy) noexcept = nullptr;
    // 선택 — 에셋 패키지가 바뀌었다(40.19절 2 — UE ULandscapeLayerInfoObject의
    // OnLayerInfoObjectDataChanged 자리). 에셋 편집 기록부의 편집·undo·redo·기록 없는 편집과
    // 패키지 닫기(다시 읽기·삭제 포함 — 닫는 도중이 아니라 다음 Tick에서)마다 그 패키지 id로
    // 불린다. packages가 비면 "모름"이다 — 쓰는 패키지가 모두 바뀌었다고 본다. 여기서는 예약만
    // 하고(예: 다시 병합 요청) 무거운 일·여는 일은 tick에서 한다. 비면 부르지 않는다.
    void (*packagesChanged)(void* context, World& world,
                            Span<const AssetId> packages) noexcept = nullptr;
    // 선택 — 프레임 처리다(40.19절 3 — UE ULandscapeSubsystem::Tick의 TickLayers 자리). 셸
    // 프레임마다 불린다(모달 프레임·Tryout 세션 중 제외). 열린 Interactive 편집(끌기) 중에도
    // 불리므로 그때 무엇을 할지는 서비스가 정한다. 비면 부르지 않는다.
    void (*tick)(void* context, World& world) noexcept = nullptr;
    // 선택 — tick이 한동안 오지 않는다(40.19절 3 — Tryout 세션이 시작됐다). 멈춘 뒤 한 번 불리고,
    // 다음 tick이 다시 시작을 뜻한다. 남은 일이 있어도 진행 표시나 World의 프레임 요구를 여기서
    // 거둔다. 한 번도 tick을 받지 않은 서비스에도 온다. 비면 부르지 않는다.
    void (*suspended)(void* context, World& world) noexcept = nullptr;
    // 함수들에 넘기는 값이다(등록이 남은 동안 산다).
    void* context = nullptr;
    // 등록한 모듈의 코드 lease다(ModuleStartContext::Lease 사본 — 항목이 남은 동안 코드를 보존).
    ModuleLease lease{};
};

} // namespace rocks::editor
