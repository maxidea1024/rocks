#pragma once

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

// 에디터 패키지 원천의 머티리얼 셰이더 묶음 구독자다(Docs/Design/MaterialSystem 11.6절 SP-AS6
// "MDS-2 구현 세부"). 원천이 패키지를 준비하면 처음 보는 (AssetId, cookKey)의 머티리얼 묶음을
// 쿠킹과 같은 규칙(CollectMaterialShaderBundles)으로 읽어 후보로 두고, 어느 AssetManager(로더)가
// 그 항목을 받아 쥐는 동안 그 묶음을 개발 묶음 표(DevelopmentMaterialBundles)에 올린다. 개발
// 셰이더 공급자가 그 표로 Project 셰이더 라이브러리를 다시 만든다(UE 에디터가 로드한 머티리얼의
// 셰이더 맵을 비동기 컴파일하는 것에 대응).
//
// 사용 예(원천을 만드는 셸 — 원천 처리기 표 옆에서):
//   EditorSourceMaterialBundlesDesc desc;
//   desc.table = &processors.bundles;          // 머티리얼 처리기가 Record를 쓰는 실행 안 표
//   desc.rebuilder = &processors.rebuilder;    // MaterialEditorShaderSetRebuilder
//   desc.formats = processors.formats.View();  // LoadMaterialCookFormats 표
//   desc.shaderTypes = &shaderTypes;           // Freeze된 등록부
//   auto bundles = EditorSourceMaterialBundles::TryCreate(desc);
//   if (!bundles) { return bundles.Error(); }
//   auto token = source.AddListener(*bundles.Value());   // 원천 Initialize 직후, 첫 client 전
//   ...
//   source.RemoveListener(token.Value());                 // 원천을 파괴하기 전
//   bundles.Value().Reset();
//
// 오류 처리: listener 함수(OnPrepared·OnEntriesChanged)는 값을 돌려주지 않으므로 실패를 영어 Log
// Error로 남기고 Stats().failures를 센다. 같은 일을 하는 Prepared·EntriesChanged는 Result를
// 돌려준다(시험·진단).
//
// 스레드: 원천 스레드(Game)에서만 부른다(Stats 포함). 올린 snapshot은 바꾸지 않으므로 공급자 스레드가
// 함께 읽는다.
//
// 수명: desc가 가리키는 것은 모두 이 객체보다 오래 산다. 묶음 객체·snapshot은 MaterialCook 모듈의
// 프로세스 수명 allocator에서 잡으므로 이 객체가 먼저 파괴돼도 공급자가 쥔 snapshot은 유효하다.
// 파괴는 표를 비우지 않는다(모든 client를 먼저 파괴하므로 마지막 snapshot은 이미 비어 있다).
namespace rocks {

struct EditorSourceMaterialBundlesDesc {
    // 원천 처리기 표의 머티리얼 처리기가 Record를 쓰는 실행 안 표다(MaterialCookProcessor::
    // SetBundleTable로 건 것). null이면 너겟·rebuilder만 본다.
    MaterialShaderBundleTable* table = nullptr;
    // 원천 처리기의 다시 만들기 hook이다(null이면 없음).
    MaterialShaderSetRebuilder* rebuilder = nullptr;
    // 처리기와 같은 LoadMaterialCookFormats 표다(필수 — job 수 열거·기본 머티리얼 완결 검사).
    Span<const shader::ShaderFormatFacts> formats{};
    // Freeze된 셰이더 타입 등록부다(필수).
    const shader::ShaderTypeRegistry* shaderTypes = nullptr;
    // 올릴 표다. null이면 프로세스 표 shader::DevelopmentMaterialBundles()다.
    shader::DevelopmentMaterialBundleTable* output = nullptr;
};

// 지금 상태와 누계다(시험·진단).
struct EditorSourceMaterialBundlesStats {
    // 후보 수(처음 본 (AssetId, cookKey) — 묶음이 없는 것 포함)와 그중 어느 client가 쥔 수다.
    usize candidates = 0;
    usize held = 0;
    // CollectMaterialShaderBundles 호출 수와 거기 넘긴 항목 누계다.
    uint64 collects = 0;
    uint64 collectedPackages = 0;
    // Collect가 sink.Report로 남긴 수(문구는 Collect가 영어 Log로 남겼다)다.
    uint64 reports = 0;
    // 표에 올린 수와 실패 수(Log Error를 남긴 수)다.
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

    // 준비 하나가 끝났다: request.packages 중 처음 보는 (AssetId, cookKey)만 Collect해 후보로 둔다
    // (이미 본 항목은 조회 한 번). editorPackages가 있으면 Collect가 연 패키지를 닫는다. snapshot은
    // 바꾸지 않는다(밀린 올리기만 다시 한다). 오류: request.allocator null InvalidArgument, Collect
    // 오류(그대로 — 후보를 넣지 않아 다음 준비가 다시 읽는다), 닫기 실패, 할당 실패.
    Result<void> Prepared(const CookArtifactRequest& request) noexcept;

    // client 하나의 항목이 바뀌었다(removed는 놓은 항목, added는 새로 쥔 항목). 후보의 보유 수를
    // 고치고, 보유 묶음이 바뀌었으면 snapshot을 올린다. 보유 수가 0이 된 후보는 지운다. 후보가
    // 없는 항목은 건너뛴다. 오류: 올리기 할당 실패(보유 수는 고친 채 — 다음 호출이 다시 올린다).
    Result<void> EntriesChanged(Span<const CookedManifestEntry* const> removed,
                                Span<const CookedManifestEntry* const> added) noexcept;

    // EditorAssetSourceListener: 위 함수를 부르고 실패는 영어 Log Error로 남긴다.
    void OnPrepared(const CookArtifactRequest& request) noexcept override;
    void OnEntriesChanged(const EditorAssetSourceClient& client,
                          Span<const CookedManifestEntry* const> removed,
                          Span<const CookedManifestEntry* const> added) noexcept override;

    // (asset, cookKey) 후보의 묶음이다(후보가 없거나 묶음이 없으면 빈 Span — 다음 변경 함수
    // 호출까지 유효하다).
    Span<const SharedPtr<const shader::DevelopmentMaterialBundle>>
    CandidateBundles(AssetId asset, const ContentHash& cookKey) const noexcept;

    // (asset, cookKey)가 후보인가.
    bool HasCandidate(AssetId asset, const ContentHash& cookKey) const noexcept;

    EditorSourceMaterialBundlesStats Stats() const noexcept;

    // 내부 상태(후보 표·binding)다. 정의는 cpp에 있다.
    struct State;

    // TryCreate가 쓴다(UniquePtr::TryMake가 부를 수 있게 공개). 직접 부르지 않는다.
    explicit EditorSourceMaterialBundles(UniquePtr<State> state) noexcept;

private:
    UniquePtr<State> state_;
};

} // namespace rocks
