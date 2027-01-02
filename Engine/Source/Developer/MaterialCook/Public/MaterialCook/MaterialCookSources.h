#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialCollectionLayout.h>
#include <MaterialCompiler/MaterialFontFacts.h>
#include <MaterialCompiler/MaterialSourceProvider.h>
#include <MaterialCompiler/MaterialSparseVolumeTextureFacts.h>
#include <MaterialCompiler/MaterialVirtualTextureFacts.h>
#include <MaterialCompiler/MaterialTextureFacts.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookReference.h>
#include <NodeGraph/GraphDocument.h>

// 번역 입력 모으기다(Docs/Design/MaterialSystem 12.8절 MS3c "번역 입력 모으기"). 루트 그래프의 참조
// 선언(19.4.3절)에서 시작해 함수·다른 머티리얼·레이어 그래프의 참조를 전이로 따라가며 패키지를
// 열고, 번역이 읽을 값을 복사해 소유한다(에셋 객체 Borrow는 모으는 동안만 쓴다): 그래프
// snapshot(함수 인스턴스는 기반 함수 그래프 — override는 MS6), 색 커브 네 채널과 조정, 커브 atlas
// 행 목록, 텍스처 사실, 파라미터 컬렉션 layout(base 사슬 — UE GetParameterIndex 배치), 사용자
// aggregate 칸 목록(중첩 aggregate까지 — 6.12절 개정 88). 그 자체가
// 번역 입력의 원본 공급(MaterialSourceProvider)이다.
//
// 사용 예:
//   MaterialCookSources sources(allocator);
//   if (auto gathered = sources.Gather(gather, material.graph); !gathered) { ... }
//   input.sources = &sources;
//   input.textures = sources.Textures();
//   input.sparseVolumeTextures = sources.SparseVolumeTextures();
//   input.virtualTextures = sources.VirtualTextures();
//   input.fonts = sources.Fonts();
//   input.collections = sources.Collections();
//
// 수명: 번역이 끝날 때까지 산다. 스레드: Registry 소유 스레드 전용이다.
namespace rocks {

class ROCKS_MATERIALCOOK_API MaterialCookSources final : public material::MaterialSourceProvider {
public:
    explicit MaterialCookSources(Allocator& allocator) noexcept;
    ~MaterialCookSources() override;

    MaterialCookSources(const MaterialCookSources&) = delete;
    MaterialCookSources& operator=(const MaterialCookSources&) = delete;

    // root 그래프에서 시작해 참조 닫힘을 모은다(앞서 모은 것을 비운다). 열지 못한 참조·역할
    // 클래스가 아닌 대상은 References에 object null로 남고 공급에서 빠진다(번역이 그 노드에서
    // 진단한다). extra는 그래프 밖에서 더 여는 참조다(인스턴스 유효 레이어 스택의 함수 — 12.10절
    // MS7a 4항). 오류: context의 registry·opener·nodes가 null이면 InvalidArgument, Registry 조회
    // 오류(열기 실패 밖), 할당 실패.
    Result<void> Gather(const MaterialCookGatherContext& context,
                        const nodegraph::GraphDocument& root,
                        Span<const MaterialCookReference> extra = {}) noexcept;

    const material::MaterialGraphSnapshot* FindFunction(Guid asset) const noexcept override;
    const material::MaterialGraphSnapshot* FindMaterial(Guid asset) const noexcept override;
    const material::MaterialColorCurveSnapshot* FindColorCurve(Guid asset) const noexcept override;
    const material::MaterialCurveAtlasSnapshot* FindCurveAtlas(Guid asset) const noexcept override;
    const material::MaterialAggregateSnapshot* FindAggregate(Guid asset) const noexcept override;

    // 텍스처 사실이다(텍스처·atlas 참조마다 하나, AssetId 순).
    Span<const material::MaterialTextureFacts> Textures() const noexcept {
        return textures_.View();
    }

    // sparse volume texture 사실이다(참조마다 하나, AssetId 순 — 6.14절 6항).
    Span<const material::MaterialSparseVolumeTextureFacts> SparseVolumeTextures() const noexcept {
        return sparseVolumeTextures_.View();
    }

    // 런타임 가상 텍스처 사실이다(참조마다 하나, AssetId 순 — VirtualTexture 7.6절).
    Span<const material::MaterialVirtualTextureFacts> VirtualTextures() const noexcept {
        return virtualTextures_.View();
    }

    // 글꼴 사실이다(참조한 글꼴마다 하나, AssetId 순 — 6.15절 2항). 고른 페이지는 Texture 참조로도
    // 모은다.
    Span<const material::MaterialFontFacts> Fonts() const noexcept {
        return fonts_.View();
    }

    // 파라미터 컬렉션 layout이다(AssetId 순).
    Span<const material::MaterialCollectionLayout> Collections() const noexcept {
        return collections_.View();
    }

    // 모은 참조다((역할, AssetId, 글꼴 페이지) 순 — 중복 없음).
    Span<const MaterialCookReference> References() const noexcept {
        return references_.View();
    }

    // 참조를 읽으려고 거친 부모 에셋이다(함수 인스턴스 사슬의 부모와 기반 함수, 컬렉션의 base).
    // 참조 선언에는 없지만 내용이 바뀌면 번역도 바뀐다. 중복이 없다.
    Span<const AssetId> BaseAssets() const noexcept {
        return bases_.View();
    }

    // 모은 그래프 snapshot 수와 index번째다(함수·머티리얼 — 모은 순서).
    usize GraphCount() const noexcept;
    const material::MaterialGraphSnapshot& Graph(usize index) const noexcept;

    // asset 텍스처의 사실이다(없으면 nullptr).
    const material::MaterialTextureFacts* FindTexture(Guid asset) const noexcept;

    // asset sparse volume texture의 사실이다(없으면 nullptr).
    const material::MaterialSparseVolumeTextureFacts*
    FindSparseVolumeTexture(Guid asset) const noexcept;

    // asset 가상 텍스처의 사실이다(없으면 nullptr).
    const material::MaterialVirtualTextureFacts* FindVirtualTexture(Guid asset) const noexcept;

    // asset 글꼴의 사실이다(없으면 nullptr).
    const material::MaterialFontFacts* FindFont(Guid asset) const noexcept;

    // asset을 PhysicalMaterial 역할로 모았고 그 클래스의 객체를 찾았는가다.
    bool HasPhysicalMaterial(Guid asset) const noexcept override;

    // asset 컬렉션의 layout이다(없으면 nullptr).
    const material::MaterialCollectionLayout* FindCollection(Guid asset) const noexcept;

    // asset 컬렉션의 기본값이다(layout의 float4 순, 없으면 비었다). 번역과 번역 키에는 들어가지
    // 않는다. 에디터의 미리보기가 그릴 때 쓴다.
    Span<const Vec4> CollectionValues(Guid asset) const noexcept;

private:
    struct OwnedGraph;
    struct OwnedCurve;
    struct OwnedAtlas;
    struct OwnedCollection;
    struct OwnedAggregate;
    struct OwnedFont;

    Result<void> Visit(const MaterialCookGatherContext& context, MaterialCookReference& reference,
                       Array<MaterialCookReference>& pending) noexcept;
    Result<void> AddGraph(const MaterialCookGatherContext& context, Guid asset, ObjectHandle object,
                          bool material, Array<MaterialCookReference>& pending) noexcept;
    // 함수 인스턴스 사슬(부른 인스턴스 → 부모)의 override를 graph 테이블로 합치고 텍스처 override
    // 대상을 pending에 넣는다(12.9절 MS6c 1항).
    Result<void> CollectFunctionOverrides(const MaterialCookGatherContext& context,
                                          Span<const ObjectHandle> instances, OwnedGraph& graph,
                                          Array<MaterialCookReference>& pending) noexcept;
    Result<void> AddCurve(const MaterialCookGatherContext& context, Guid asset,
                          ObjectHandle object) noexcept;
    Result<void> AddAtlas(const MaterialCookGatherContext& context, Guid asset,
                          ObjectHandle object) noexcept;
    // 칸 목록을 복사하고 중첩 aggregate를 pending에 넣는다(6.12절 개정 88).
    Result<void> AddAggregate(const MaterialCookGatherContext& context, Guid asset,
                              ObjectHandle object, Array<MaterialCookReference>& pending) noexcept;
    Result<void> AddTexture(const MaterialCookGatherContext& context, Guid asset,
                            ObjectHandle object) noexcept;
    Result<void> AddSparseVolumeTexture(const MaterialCookGatherContext& context, Guid asset,
                                        ObjectHandle object) noexcept;
    Result<void> AddVirtualTexture(const MaterialCookGatherContext& context, Guid asset,
                                   ObjectHandle object) noexcept;
    // 글꼴의 사실을 모으고 reference의 페이지가 있으면 그 텍스처를 pending에 넣는다(6.15절 2항).
    Result<void> AddFont(const MaterialCookGatherContext& context,
                         const MaterialCookReference& reference,
                         Array<MaterialCookReference>& pending) noexcept;
    Result<void> AddCollection(const MaterialCookGatherContext& context, Guid asset,
                               ObjectHandle object, MaterialCookReference& reference) noexcept;
    // object의 패키지를 BaseAssets에 더한다(패키지가 없거나 이미 있으면 그대로다).
    Result<void> AddBase(const MaterialCookGatherContext& context, ObjectHandle object) noexcept;
    // collection의 base 사슬을 BaseAssets에 더한다. 끊기거나 도는 사슬이면 거기서 멈춘다.
    Result<void> AddCollectionBases(const MaterialCookGatherContext& context,
                                    ObjectHandle collection) noexcept;
    void Clear() noexcept;

    Allocator* allocator_;
    Array<UniquePtr<OwnedGraph>> graphs_;
    Array<UniquePtr<OwnedCurve>> curves_;
    Array<UniquePtr<OwnedAtlas>> atlases_;
    Array<UniquePtr<OwnedCollection>> ownedCollections_;
    Array<UniquePtr<OwnedAggregate>> aggregates_;
    Array<UniquePtr<OwnedFont>> ownedFonts_;
    Array<material::MaterialTextureFacts> textures_;
    Array<material::MaterialSparseVolumeTextureFacts> sparseVolumeTextures_;
    Array<material::MaterialVirtualTextureFacts> virtualTextures_;
    Array<material::MaterialFontFacts> fonts_;
    Array<material::MaterialCollectionLayout> collections_;
    Array<MaterialCookReference> references_;
    Array<AssetId> bases_;
};

} // namespace rocks
