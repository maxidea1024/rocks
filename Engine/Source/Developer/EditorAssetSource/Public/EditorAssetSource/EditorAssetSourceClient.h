#pragma once

#include <AssetRuntime/AssetLoader.h>
#include <AssetRuntime/AssetPackagePreparer.h>
#include <Core/Hash/ContentHash.h>
#include <EditorAssetSource/EditorAssetSource.h>

// 에디터 소스의 준비자 client다(Docs/Design/AssetSystem 22.4절 5 "client"·"AS5d2 세부"·"AS5d3
// 세부"). AssetManager 하나가 하나를 쓴다(EditorAssetSource::CreateClient →
// AssetManagerConfig::preparer). Begin은 에셋 하나의 준비 handle을 주고, 소스 Tick(또는
// Pump(CookAndDeliver))이 그 기록을 쿠킹하고, Pump가 결과 항목을 그 AssetManager 테이블로 넘긴다.
// 넘기기를 마친 handle은 Ready다.
//
// 사용 예:
//   auto client = source.CreateClient();
//   AssetManagerConfig config;
//   config.preparer = client.Value();
//   // 셸 프레임마다: source.Tick(); 그리고 AssetManager Pump가 client Pump(Deliver)를 부른다.
//   // 끝낼 때: AssetManager를 먼저 끝내고 source.DestroyClient(*client.Value()).
//
// 스레드: 소스를 Initialize한 스레드에서만 부른다(Result 함수는 WrongThread, Status·Release는
// platform::Fatal). handle은 Begin을 준 client에만 넘긴다(아니면 platform::Fatal).
namespace rocks {

class ROCKS_EDITORASSETSOURCE_API EditorAssetSourceClient final : public AssetPackagePreparer {
public:
    // 생성 열쇠다. EditorAssetSource만 만들 수 있다 — client는 CreateClient로만 생긴다(소스의
    // client 목록·Describe 수와 어긋나지 않게).
    class CreationKey {
        friend class EditorAssetSource;
        CreationKey() noexcept = default;
    };

    EditorAssetSourceClient(CreationKey key, EditorAssetSource::Impl& source) noexcept;
    ~EditorAssetSourceClient();
    EditorAssetSourceClient(const EditorAssetSourceClient&) = delete;
    EditorAssetSourceClient& operator=(const EditorAssetSourceClient&) = delete;

    // asset을 준비한다. 아직 쿠킹하지 않은 기록 중 그 폐포(Begin 때 셸 색인의 Hard·처리기가
    // Follow한 Soft·bundle 구성원 — 처리기가 Skip한 간선은 빼고, AssetSystem 10.2절 "IG1c1 개정")에
    // asset이 든 것이 있으면 그 기록에 붙고(우선순위를 올린다), 없으면 새 기록이다(끝난 기록에는
    // 붙지 않는다). 오류(테이블은 그대로): 다른 스레드 WrongThread, priority가 LoadPriority 값이
    // 아님 InvalidArgument, 소스 고장 상태면 그 오류, 색인에 없음 NotFound, 같은 id 파일 둘
    // AlreadyExists, EditorOnly 클래스 InvalidArgument, 타입 조회·PrimaryAsset 판정 오류(새 기록일
    // 때만), 할당 실패.
    Result<AssetPrepareHandle> Begin(AssetId asset, LoadPriority priority) noexcept override;

    // handle의 우선순위를 바꾸고 기록 우선순위를 남은 handle의 최댓값으로 다시 정한다. 쿠킹을
    // 시작했거나 끝난 기록에는 효과가 없다. 오류: priority가 LoadPriority 값이 아님
    // InvalidArgument, 원천 listener 안 WrongContext. 모르는 handle·다른 스레드는
    // platform::Fatal이다.
    Result<void> SetPriority(AssetPrepareHandle handle, LoadPriority priority) noexcept override;

    // 준비 상태다: handle 실패가 있으면 Failed(그 error·diagnostic — 기록도 실패여도 handle 쪽),
    // 기록이 실패면 Failed(기록 error·diagnostic), 넘기기를 마쳤으면 Ready, 그 밖은 Pending이다.
    // 모르는 handle(범위 밖·놓음·세대 다름·다른 client)·다른 스레드는 platform::Fatal이다.
    AssetPrepareStatus Status(AssetPrepareHandle handle) const noexcept override;

    // 관심을 놓는다. 그 기록에 붙은 handle이 모두 놓이면 기록을 버린다(쿠킹 전이면 쿠킹하지
    // 않는다). 모르는 handle·다른 스레드는 platform::Fatal이다.
    void Release(AssetPrepareHandle handle) noexcept override;

    // 이 client의 쿠킹을 마친 기록을 sink로 넘긴다(22.4절 5 "AS5d3 세부" 넘기기 한 번 — 쿠킹
    // 순번 순, 더 새 판은 옛 판이 덮지 않는다). CookAndDeliver면 먼저 이 client handle이 붙은
    // Pending 기록을 모두(우선순위 → Begin 순) 쿠킹한다. 기록 하나의 넘기기·쿠킹 실패는 그
    // handle들의 Failed이고 Pump 오류가 아니다. Draining이면 그 기록은 다음 Pump로 미룬다.
    // Thread 방식(22.4.2 5)에서는 두 work 모두 먼저 끝난 준비 일을 거둔다(다른 client 기록이어도
    // — 그 기록은 그 client의 Pump가 넘긴다). CookAndDeliver는 진행 중인 일이 있으면 그 끝을
    // 기다려 거둔 뒤 자기 기록을 넘기고 기다린다.
    // 오류: 다른 스레드 WrongThread, 모르는 work InvalidArgument, 거두기가 만난 준비 스레드의 닫기
    // 오류(두 work 모두 — 소스는 고장 상태가 된다), CookAndDeliver에서 소스가 고장 상태(또는 그
    // Pump 중 고장)면 이미 쿠킹한 기록을 넘긴 뒤 그 오류다. sink는 이 호출 동안만 쓴다.
    Result<void> Pump(AssetEntrySink& sink, AssetPrepareWork work) noexcept override;

    // 셸 색인 조회다. 오류: 다른 스레드 WrongThread, 논리 경로 형식 위반 InvalidArgument, 없음
    // NotFound, 같은 경로 파일 둘 AlreadyExists.
    Result<AssetId> FindByPath(StringView path) const noexcept override;

    // 색인 대표 타입이다(EditorOnly 클래스도 답한다). 오류: 다른 스레드 WrongThread, 없음 NotFound,
    // 같은 id 파일 둘 AlreadyExists.
    Result<TypeId> AssetType(AssetId asset) const noexcept override;

    // PrimaryAsset 판정과 bundle(이름 순, 구성원 AssetId 순)을 out에 채운다(out을 먼저 비운다 —
    // 실패하면 빈다). 오류: 다른 스레드 WrongThread, 없음 NotFound, 같은 id 파일 둘 AlreadyExists,
    // PrimaryAsset인데 형식이 틀린 bundle 태그 CorruptData, 판정 오류, 할당 실패.
    Result<void> PrimaryInfo(AssetId asset, AssetPrimaryInfo& out) const noexcept override;

    // 색인에서 type(과 등록된 파생)의 PrimaryAsset을 out에 AssetId 순으로 붙인다. 같은 id의 파일이
    // 둘인 항목은 넣지 않는다(읽을 수 없다). 쿠킹에서 빼는 에셋(neverCook 폴더, 대상에서 꺼진
    // 플러그인)은 넣는다. 실패하면 out은 그대로다. 오류: 다른 스레드
    // WrongThread, type이 0이면 InvalidArgument, 판정 오류, 할당 실패.
    Result<void> ListPrimaryAssets(TypeId type, Array<AssetId>& out) const noexcept override;

    // 소스의 저장하지 않은 레시피 창구다(AssetSystem 24.7절 — 늘 있다. client가 여럿이어도 하나를
    // 함께 쓴다). 받은 DerivedAssetUse는 소스를 파괴하기 전에 놓는다.
    DerivedAssetRecipes* DerivedRecipes() noexcept override;

    // 지난 판이 될 항목을 listener에게 added로 한 번 더 알린다(AssetSystem 22.9절). 새 판을 넘기면
    // 그 항목이 removed가 되지만 지난 판은 lease가 남은 동안 쓰이므로, 보유를 세는 listener가 그
    // 부속을 놓지 않게 한다. listener가 없으면 아무것도 하지 않는다. 오류: 할당 실패(알리지
    // 않는다).
    Result<void> HoldSuperseded(Span<const CookedManifestEntry* const> entries) noexcept override;

    // 지난 판 하나가 내려갔다: HoldSuperseded가 알린 항목을 removed로 알린다.
    void ReleaseSuperseded(AssetId asset, const ContentHash& cookKey) noexcept override;

    // 이 client가 sink로 넘긴 항목 복사본 수다(도구·시험). 다른 스레드는 platform::Fatal이다.
    usize DeliveredEntries() const noexcept;

private:
    // 파괴 직전 통지(ReportDestroyed)는 소스만 부른다.
    friend class EditorAssetSource;

    // Held Warning을 한 번만 남기려고 기억하는 (에셋, 디스크 쪽 cookKey) 쌍이다.
    struct HeldWarning {
        AssetId asset{};
        ContentHash cookKey{};
    };

    // 이 client의 넘길 기록을 쿠킹 순번 순으로 넘긴다(한 Pump에서 미룬 기록은 다시 고르지 않는다).
    void DeliverAll(AssetEntrySink& sink) noexcept;

    // 기록 하나를 넘긴다(넘기기 한 번 1–5 — 정의는 EditorPrepareDeliver.cpp).
    void DeliverRecord(AssetEntrySink& sink, uint32 record) noexcept;

    // Held Warning을 남기고 기억한다(이미 기억한 쌍이면 아무것도 하지 않는다).
    void WarnHeld(const CookedManifestEntry& entry) noexcept;

    // DestroyClient가 놓기 직전에 부른다: listener가 있고 넘긴 항목(붙든 지난 판 포함)이 있으면 그
    // 전부를 removed로
    // OnEntriesChanged를 부른다(통지 포인터 배열 — 할당 없음, 22.4.1 client 파괴).
    void ReportDestroyed() noexcept;

    EditorAssetSource::Impl* source_;
    // 넘긴 항목 복사본(id 오름차순 — 새 판 보호·경로 충돌의 전이 remove 재료)과 칸마다 그 항목을
    // 넘긴 기록의 쿠킹 순번이다.
    Array<CookedManifestEntry> delivered_;
    Array<uint64> deliveredOrder_;
    // 붙든 지난 판 항목이다(asset·type·cookKey만 옮긴 사본).
    Array<CookedManifestEntry> superseded_;
    // 기억한 Held Warning이다((에셋, cookKey) 오름차순).
    Array<HeldWarning> warned_;
    // listener 통지 포인터 배열이다(넘기기 1단계가 용량을 max(removed + added, 넘기기 뒤 복사본
    // 수 + 붙든 지난 판 수) 이상으로 잡는다 — 파괴 통지가 할당하지 않게, 22.4.1).
    Array<const CookedManifestEntry*> notify_;
};

} // namespace rocks
