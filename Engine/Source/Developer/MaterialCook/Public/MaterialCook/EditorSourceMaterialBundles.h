#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <MaterialCook/MaterialShaderBundleTable.h>
#include <MaterialCook/MaterialShaderSetRebuilder.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <ShaderCore/ShaderFormatFacts.h>

// 에디터 패키지 소스의 머티리얼 셰이더 묶음 구독자다(Docs/Design/MaterialSystem 11.6절 SP-AS6
// "MDS-2 구현 세부", 개정 136). 소스가 패키지를 준비하면 처음 보는 (AssetId, cookKey)의 머티리얼
// 묶음을 쿠킹과 같은 규칙(CollectMaterialShaderBundles)으로 읽어 후보로 두고, 어느 AssetManager
// (로더)가 그 항목을 받아 쥐는 동안 그 묶음을 개발 묶음 테이블(DevelopmentMaterialBundles)에
// 올린다. 보유 수는 후보와 따로 센다. 후보 없이 넘겨진 항목은 다시 읽을 목록에 두고 다음 준비가
// 읽어 그때 올린다. 그 사이 머티리얼 노드 등록이 바뀌었으면 옛 키로 다시 만들지
// 않는다(지형 14.6.1절). 후보는 보유 수가 0이 되는 순간 그 판이 저장으로 대체됐을 때(그 asset의
// 최신 판이 아님)만 지운다. 개발 셰이더 공급자가 그 테이블로 Project 셰이더 라이브러리를 다시
// 만든다(UE 에디터가 로드한 머티리얼의 셰이더 맵을 비동기 컴파일하는 것에 대응).
//
// 사용 예(소스를 만드는 셸 — 소스 처리기 테이블 옆에서):
//   EditorSourceMaterialBundlesDesc desc;
//   desc.table = &processors.bundles;          // 머티리얼 처리기가 Record를 쓰는 실행 안 테이블
//   desc.rebuilder = &processors.rebuilder;    // MaterialEditorShaderSetRebuilder
//   desc.formats = processors.formats.View();  // LoadMaterialCookFormats 테이블
//   desc.shaderTypes = &shaderTypes;           // Freeze된 등록부
//   auto bundles = EditorSourceMaterialBundles::TryCreate(desc);
//   if (!bundles) { return bundles.Error(); }
//   auto token = source.AddListener(*bundles.Value());   // 소스 Initialize 직후, 첫 client 전
//   ...
//   source.RemoveListener(token.Value());                 // 소스를 파괴하기 전
//   bundles.Value().Reset();
//
// 오류 처리: 조용히 빼지 않는다. 묶음 읽기 실패(한꺼번에 실패하면 항목마다 다시 읽는다), 닫기
// 실패, 올리기 실패(밀림 — 다음 호출이 다시 올린다), 후보 없이 넘겨진 머티리얼은 영어 Log Error와
// Stats().failures다. Prepared·EntriesChanged가 돌려주는 실패는 처음 단계의 할당 실패·잘못된
// 인자뿐이고, listener 함수가 그것을 Error로 남긴다.
//
// 스레드(개정 136 — AssetSystem 22.4.2 AS5f): 소스가 Thread 방식이면 OnPrepared는 준비 스레드,
// OnEntriesChanged는 Game 스레드에서 오고 둘이 동시에 돌 수 있다. 상태는 잠금 하나로 지키고,
// Prepared의 Collect·닫기는 잠금 밖에서 하므로 프레임 안의 OnEntriesChanged가 Collect를 기다리지
// 않는다. 모든 공개 함수는 어느 스레드에서나 부른다(Prepared끼리는 겹치지 않는다 — 소스 계약). 올린
// snapshot은 바꾸지 않으므로 공급자 스레드가 함께 읽는다. 잠금 순서는 구독자 → 묶음 테이블이다.
//
// 수명: desc가 가리키는 것은 모두 이 객체보다 오래 산다. 묶음 객체·snapshot은 MaterialCook 모듈의
// 프로세스 수명 allocator에서 잡으므로 이 객체가 먼저 파괴돼도 공급자가 쥔 snapshot은 유효하다.
// 파괴는 테이블을 비우지 않는다(모든 client를 먼저 파괴하므로 마지막 snapshot은 이미 비어 있다).
// 올리기가 밀려 있으면 파괴가 한 번 더 올린다(실패는 Error 로그).
namespace rocks {

// table·rebuilder는 소스 전용 처리기 인스턴스여야 한다(소스가 Thread 방식이면 준비 스레드의
// OnPrepared가 쓴다 — 셸 쿠킹과 같이 쓰면 데이터 경합이다, AssetSystem 22.4.2 2절).
struct EditorSourceMaterialBundlesDesc {
    // 소스 처리기 테이블의 머티리얼 처리기가 Record를 쓰는 실행 안
    // 테이블이다(MaterialCookProcessor:: SetBundleTable로 건 것). null이면 너겟·rebuilder만 본다.
    MaterialShaderBundleTable* table = nullptr;
    // 소스 처리기의 다시 만들기 hook이다(null이면 없음).
    MaterialShaderSetRebuilder* rebuilder = nullptr;
    // 처리기와 같은 LoadMaterialCookFormats 테이블이다(필수 — job 수 열거·기본 머티리얼 완결 검사).
    Span<const shader::ShaderFormatFacts> formats{};
    // Freeze된 셰이더 타입 등록부다(필수).
    const shader::ShaderTypeRegistry* shaderTypes = nullptr;
    // 올릴 테이블이다. null이면 프로세스 테이블 shader::DevelopmentMaterialBundles()다.
    shader::DevelopmentMaterialBundleTable* output = nullptr;
};

// 지금 상태와 누계다(시험·진단).
struct EditorSourceMaterialBundlesStats {
    // 후보 수(처음 본 머티리얼 (AssetId, cookKey) — 묶음이 없는 것 포함)와 어느 client가 쥔
    // 머티리얼 항목 수(후보가 없는 것 포함)다.
    usize candidates = 0;
    usize held = 0;
    // CollectMaterialShaderBundles 호출 수와 거기 넘긴 항목 누계다.
    uint64 collects = 0;
    uint64 collectedPackages = 0;
    // Collect가 sink.Report로 남긴 수(문구는 Collect가 영어 Log로 남겼다)다.
    uint64 reports = 0;
    // 테이블에 올린 수와 실패 수(Log Error를 남긴 수)다.
    uint64 publishes = 0;
    uint64 failures = 0;
};

class ROCKS_MATERIALCOOK_API EditorSourceMaterialBundles final : public EditorAssetSourceListener {
public:
    // 오류: formats가 빔·shaderTypes null InvalidArgument, 할당 실패.
    static Result<UniquePtr<EditorSourceMaterialBundles>>
    TryCreate(const EditorSourceMaterialBundlesDesc& desc) noexcept;

    ~EditorSourceMaterialBundles() noexcept;
    EditorSourceMaterialBundles(const EditorSourceMaterialBundles&) = delete;
    EditorSourceMaterialBundles& operator=(const EditorSourceMaterialBundles&) = delete;

    // 준비 하나가 끝났다: request.packages의 머티리얼 항목으로 최신 판을 고치고, 처음 보는
    // (AssetId, cookKey)만 Collect해 후보로 둔다(이미 본 항목은 조회 한 번). editorPackages가
    // 있으면 Collect가 연 패키지를 닫는다. 다시 읽을 목록도 항목마다 읽는다. 새 후보가 이미 보유
    // 중이거나 올리기가 밀려 있으면 올린다. 오류: request.allocator null InvalidArgument, 요청 단위
    // Collect 오류(설정·프로필 InvalidArgument — 항목마다 다시 읽지 않는다), 할당 실패(그 항목들은
    // 후보가 되지 않아 다음 준비가 다시 읽는다).
    Result<void> Prepared(const CookArtifactRequest& request) noexcept;

    // client 하나의 항목이 바뀌었다(removed는 놓은 항목, added는 새로 쥔 항목). 머티리얼 항목의
    // 보유 수를 고치고, 보유 묶음이 바뀌었거나 올리기가 밀려 있으면 snapshot을 올린다. 보유 수가
    // 0이 된 대체 후보는 지운다. 후보 없이 넘겨진 머티리얼은 Error 로그와 다시 읽을 목록이다.
    // 오류: 보유 수·목록 할당 실패.
    Result<void> EntriesChanged(Span<const CookedManifestEntry* const> removed,
                                Span<const CookedManifestEntry* const> added) noexcept;

    // EditorAssetSourceListener: 위 함수를 부르고 실패는 영어 Log Error로 남긴다.
    void OnPrepared(const CookArtifactRequest& request) noexcept override;
    void OnEntriesChanged(const EditorAssetSourceClient& client,
                          Span<const CookedManifestEntry* const> removed,
                          Span<const CookedManifestEntry* const> added) noexcept override;

    // (asset, cookKey) 후보의 묶음 공유 사본을 out에 담는다(out은 먼저 비운다 — 후보가 없거나
    // 묶음이 없으면 빈 채). 오류: 할당 실패.
    Result<void>
    CandidateBundles(AssetId asset, const ContentHash& cookKey,
                     Array<SharedPtr<const shader::DevelopmentMaterialBundle>>& out) const noexcept;

    // (asset, cookKey)가 후보인가.
    bool HasCandidate(AssetId asset, const ContentHash& cookKey) const noexcept;

    EditorSourceMaterialBundlesStats Stats() const noexcept;

    // 시험 전용: 내부 잠금이 지금 비어 있는가(TryLock — 잠갔으면 바로 푼다). 다른 스레드의
    // Prepared가 Collect 안에 멈춘 동안 잠금 밖인지 멈추지 않고 단언하는 데 쓴다.
    bool GateFreeForTest() const noexcept;

    // 내부 상태(후보 테이블·binding)다. 정의는 cpp에 있다.
    struct State;

    // TryCreate가 쓴다(UniquePtr::TryMake가 부를 수 있게 공개). 직접 부르지 않는다.
    explicit EditorSourceMaterialBundles(UniquePtr<State> state) noexcept;

private:
    UniquePtr<State> state_;
};

} // namespace rocks
