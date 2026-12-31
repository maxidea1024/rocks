#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialShaderBundleRecord.h>
#include <MaterialCook/MaterialShaderBundleTable.h>
#include <MaterialSchema/MaterialAttributeTable.h>
#include <MaterialSchema/MaterialNodeLibraryListener.h>
#include <MaterialSchema/MaterialNodeSnapshot.h>
#include <Object/TypeRegistry.h>
#include <Platform/Sync.h>
#include <ShaderCore/ShaderFormatFacts.h>

// Material 쿠킹 처리기다(Docs/Design/MaterialSystem 12.8절 MS3d3). 쿠킹 대상 머티리얼의 번역 입력을
// 모으고, (품질, 셰이더 형식) 대상마다 번역 너겟을 찾거나 번역해(결과 공유·verify 포함) 파라미터
// 테이블·artifact·(형식, 품질) 테이블을 쿠킹 패키지에 쓰고, 셰이더 묶음 Record를 (AssetId,
// cookKey)로 너겟에 둔다. 에디터 객체는 바꾸지 않는다(쓰기 동안만 필드를 채우고 되돌린다 —
// CurveTable 처리기와 같은 규칙).
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   MaterialCookProcessor materials(allocator, formats, nullptr);
//   (void)RegisterMaterialCookProcessor(&materials, table);
//
// 노드: 쿠킹 pass(BeginPass–EndPass) 동안은 시작할 때의 노드 스냅숏으로 키를 쓰고 번역한다. pass
// 밖에서 부른 호출은 그 호출을 시작할 때의 노드를 쓴다(지형 14.6.1절).
//
// 스레드: 쿠킹 실행기 스레드(Registry 소유 스레드) 전용이다. ClassifyBuildDependency는 어느
// 스레드에서나 부른다. 노드 등록이 바뀐 알림은 다른 스레드에서 와도 된다. 수명: 프로세스의 노드
// 라이브러리보다 먼저 없앤다.
namespace rocks {

// 처리기 정체다(artifact 배치·처리 규칙이 바뀌면 버전 Guid를 올린다 — 2: 스킨 입력의 기본
// StaticMesh 입력, MaterialSystem 8.4절 개정 126, 3: 참조 표를 늘 다시 만든다, 12.8절 개정 184, 4:
// 스플라인 메시 입력도 기본 StaticMesh 입력을 더한다, 8.4절 개정 179, 5: artifact의 텍스처 배율,
// TextureStreaming 5.7.6절, 6: 물리 재질 출력, 21.5절).
inline constexpr NuggetProcessorId MaterialCookProcessorId{
    Guid{0x524f434b4d415443ull, 0x0000000000000001ull},
    Guid{0x524f434b4d415456ull, 0x0000000000000006ull}};

class ROCKS_MATERIALCOOK_API MaterialCookProcessor final : public CookProcessor {
public:
    // formats는 알려진 형식 정의 전부의 사실이다(등록 때는 프로필을 모르므로 Cook이 프로필 형식을
    // 이 테이블에서 고른다 — 빌린다, 처리기보다 오래 산다). attributes는 custom 속성
    // 테이블이다(null이면 내장).
    MaterialCookProcessor(Allocator& allocator, Span<const shader::ShaderFormatFacts> formats,
                          const material::MaterialAttributeTable* attributes) noexcept;
    ~MaterialCookProcessor() override;

    MaterialCookProcessor(const MaterialCookProcessor&) = delete;
    MaterialCookProcessor& operator=(const MaterialCookProcessor&) = delete;

    // 형식 사실을 바꾼다(호스트가 등록 뒤 형식 정의를 읽어 넘긴다 — 빌린다).
    void SetFormats(Span<const shader::ShaderFormatFacts> formats) noexcept {
        formats_ = formats;
    }

    // 쿠킹 렌더 경로(ShaderRenderPathBits — CookRenderPathBits)다. 표면 저장 방식을 정하므로 설정
    // 키에 들어간다(LayeredSurface 8.4절). RegisterMaterialCookProcessor가 테이블의 쿠킹 규칙에서
    // 채운다.
    void SetRenderPaths(uint32 renderPaths) noexcept {
        renderPaths_ = renderPaths;
    }

    // 실행 안 셰이더 묶음 테이블이다(null이면 너겟만 — 12.8절 MS3d4). 처리기가 만든 Record를
    // (AssetId, cookKey)로 넣는다.
    void SetBundleTable(MaterialShaderBundleTable* table) noexcept {
        bundleTable_ = table;
    }

    NuggetProcessorId Identity() const noexcept override {
        return MaterialCookProcessorId;
    }

    // 지금 노드 스냅숏을 고정한다(겹치면 처음 것을 쓴다). 오류: 할당 실패.
    Result<void> BeginPass() const noexcept override;
    // 마지막 pass가 끝나면 고정을 푼다. 그 사이 등록이 바뀌었으면 만들어 둔 catalog도 놓는다.
    void EndPass() const noexcept override;

    // 지금 부르면 쓸 노드의 번호다(pass 중이면 고정한 스냅숏, 아니면 라이브러리의 번호).
    uint64 NodeRevision() const noexcept;

    // 시험 전용: 노드 스냅숏이나 그것으로 만든 catalog를 쥐고 있는가다(쥐면 등록한 모듈을 내릴 수
    // 없다).
    bool HoldsNodesForTest() const noexcept;

    // 번역 결과를 바꾸지만 패키지 콘텐츠·SCC에 없는 입력의 서명이다(노드 정의 서명, custom
    // 속성 테이블, 형식 사실 전부, 계약·형식 버전 — 12.8절 MS3d3 "정체·cookKey").
    void WriteSettingsKey(NuggetKeyWriter& writer,
                          const AssetIndexEntry& entry) const noexcept override;
    // 사용 대상 유도(12.8절 MS3g — DeriveMaterialVertexInputs)를 cookKey에 쓴다(수 + 이름).
    Result<bool> WriteDerivedKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                 const AssetIndex& index) const noexcept override;

    // 대상 프로필이 Polyte를 켰으면 Soft를 따라간다. 머티리얼과 인스턴스의 Soft 참조는 Polyte 대체
    // 머티리얼(virtualizedGeometryOverride)뿐이다(Docs/Design/Polyte 12.1절). 끈 프로필은 그것을
    // 그리지 않으므로 Default다. MaterialInstance 처리기도 이 답을 쓴다.
    CookDependencyRule
    ClassifyCookDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                           const PackageDependencyEntry& dependency) const noexcept override;

    // 함수·머티리얼은 거쳐 가고, 참조 표에 드는 타입(텍스처·컬렉션·profile·SVT)은 따라간다(12.8절
    // 개정 184). MaterialInstance와 함수의 처리기도 이 답을 쓴다. 타입 등록소가 없으면 Default다.
    CookDependencyRule
    ClassifyBuildDependency(const AssetIndexEntry& entry, const TargetProfile& profile,
                            const AssetIndexEntry& target) const noexcept override;

    // 의존 에셋의 타입을 보는 등록소다(빌린다 — RegisterMaterialCookProcessor가 표의 것을 건다).
    void SetTypes(TypeRegistry& types) noexcept {
        types_ = &types;
    }

    // 오류: 대표 에셋이 Material이 아님 TypeMismatch, 의존 열기 없음·형식 사실 없음
    // InvalidArgument, 번역 오류·파라미터 충돌
    // MaterialTranslationFailed(detail = 진단 코드), 번역 의존이 모은 참조 밖
    // MaterialDependencyUndeclared, verify 불일치 NuggetMismatch, 쓰기 오류, 할당 실패(진단
    // None).
    Result<void> Cook(CookContext& context) const noexcept override;

    // MaterialInstance 쿠킹이다(12.9절 MS6b 8항 — MaterialInstanceCookProcessor가 부른다). static
    // 변형이면 루트 Material 그래프를 유효 traits·static 값으로 Cook과 같은 길로 번역해
    // staticPermutation에 쓰고 셰이더 묶음 Record를 (인스턴스 AssetId, cookKey)로 둔다. 변형이
    // 아니면 빈 Record와 빈 staticPermutation이다. 레이어 스택 override는 유효 레이어 스택을 번역
    // 입력으로 넘긴다(12.10절 MS7a). 오류: 대표
    // 에셋이 MaterialInstance가 아님 TypeMismatch, 사슬이 MaterialInstance·Material이 아닌 객체에
    // 닿음 TypeMismatch(code None), 사슬 초과 CorruptData, 그 밖은 Cook과 같다.
    Result<void> CookInstance(CookContext& context) const noexcept;

    // Cook(Material)·CookInstance(MaterialInstance)의 1–9단계와 같은 길로 셰이더 묶음 Record만
    // out에 만든다(12.8절 MS3d4b 다시 만들기 — 너겟 Put·실행 안 테이블·패키지 쓰기를 하지 않는다,
    // 늘 새로 번역하려면 context.nuggets를 null로 둔다). context.sink는 쓰지 않는다. 오류: Cook과
    // 같다(context.failure).
    //
    // 사용 예:
    //   MaterialShaderBundleRecord record(allocator);
    //   if (auto built = processor.BuildBundles(context, record); !built) { /* failure */ }
    Result<void> BuildBundles(CookContext& context, MaterialShaderBundleRecord& out) const noexcept;

private:
    // 대표 에셋으로 받는 타입이다.
    enum class Accept : uint8 {
        Material,
        Instance,
        Both
    };

    // Cook·CookInstance·BuildBundles의 공용 길이다(bundlesOut이 있으면 묶음만 넘기고 끝낸다).
    Result<void> Run(CookContext& context, MaterialShaderBundleRecord* bundlesOut,
                     Accept accept) const noexcept;
    // Run의 MaterialInstance 길이다(asset = 대표 인스턴스).
    Result<void> RunInstance(CookContext& context, ObjectHandle asset,
                             const MaterialCookCatalog& catalog,
                             MaterialShaderBundleRecord* bundlesOut) const noexcept;

    static void OnNodesChanged(void* context) noexcept;

    // 이번 호출이 쓸 노드 스냅숏이다(pass 중이면 고정한 것).
    Result<SharedPtr<const material::MaterialNodeSnapshot>> Nodes() const noexcept;

    // Registry NamePool의 노드 카탈로그다(키·모으기·번역이 같은 풀을 쓴다). 풀과 노드 번호가 같으면
    // 만들어 둔 것을 준다. 부른 쪽은 쓰는 동안 돌려받은 공유 포인터를 쥔다.
    Result<SharedPtr<const MaterialCookCatalog>> CatalogFor(NamePool& names) const noexcept;

    Allocator* allocator_;
    Span<const shader::ShaderFormatFacts> formats_;
    uint32 renderPaths_ = shader::ShaderRenderPathForwardPlus;
    const material::MaterialAttributeTable* attributes_;
    MaterialShaderBundleTable* bundleTable_ = nullptr;
    TypeRegistry* types_ = nullptr;
    // 아래 네 칸을 지킨다. lock 순서는 라이브러리 구독 lock → 이 lock → 라이브러리 lock이다.
    mutable platform::Mutex nodesMutex_;
    mutable SharedPtr<const material::MaterialNodeSnapshot> pinned_;
    mutable usize pinCount_ = 0;
    mutable SharedPtr<const MaterialCookCatalog> catalog_;
    mutable NamePool* catalogNames_ = nullptr;
    // 구독은 위 칸이 모두 만들어진 뒤에 시작하고 가장 먼저 끝난다.
    material::MaterialNodeLibraryListener nodesListener_;
};

// 쿠킹 처리기 등록이다(state = MaterialCookProcessor*, 명령 동안 산다). 표에 쿠킹 규칙이 있으면
// (CookProcessorTable::SetSettings) 처리기의 렌더 경로를 그 값으로 바꾼다. 처리기에 표의 타입
// 등록소를 건다. 오류: null state와
// 잘못된 renderPaths InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_MATERIALCOOK_API Result<void>
RegisterMaterialCookProcessor(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
