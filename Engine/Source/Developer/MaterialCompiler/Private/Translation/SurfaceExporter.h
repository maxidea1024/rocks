#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Result.h>

#include <RenderData/MaterialEnums.h>

#include "SurfaceClosurePlan.h"
#include "SurfaceClosureTree.h"
#include "SurfaceMath.h"
#include "SurfaceRecord.h"

// 표면 기록 트리를 closure 하나로 접어 고전 칸(SurfaceAttributes)으로 내보낸다(Docs/Design/
// MaterialSystem 6.11절 MS2d2). 출력 노드의 LoweringContext 안에서 쓴다(만든 IR 값의 위치는 출력
// 노드다).
//
// 사용 예:
//   SurfaceExporter exporter(translator, context);
//   SurfaceRecord exported;
//   auto done = exporter.Export(surface, exported); // false면 진단을 냈다
namespace rocks::material::detail {

class LoweringContext;
class Translator;

class SurfaceExporter {
public:
    SurfaceExporter(Translator& translator, LoweringContext& context) noexcept;

    SurfaceExporter(const SurfaceExporter&) = delete;
    SurfaceExporter& operator=(const SurfaceExporter&) = delete;

    // surface(SurfaceRef)를 내보낸다. out은 고전 칸과 coverage다(쓰지 않는 칸은 NoIrValue). 그래프
    // 오류를 진단했으면 false다.
    Result<bool> Export(IrValueId surface, SurfaceRecord& out) noexcept;

    // slab만 흐르는 불투명 표면을 plan의 closure 여럿과 연산으로 내보낸다(LayeredSurface 8.9절).
    // plan은 같은 뿌리의 예산 결과다. 오류: 트리와 plan이 다르면 CorruptData.
    Result<void> ExportClosures(IrValueId surface, const SurfaceClosurePlan& plan,
                                SurfaceClosureTree& out) noexcept;
    // closure를 화소 하나로 풀 때 나올 수 있는 셰이딩 모델 집합이다(1 << ShadingModel).
    Result<uint32> ClosureShadingModels(const SurfaceClosureTree& tree) noexcept;

private:
    // 접은 slab 하나다(같은 기록·두께·층 위치면 다시 접지 않는다 — DAG가 지수로 늘지 않게).
    struct FoldedSlab {
        IrValueId surface = NoIrValue;
        IrValueId thickness = NoIrValue;
        bool bottom = true;
        SurfaceSlab slab;
    };

    // slab이 되는 셰이딩 모델을 정하는 조건이다(Bool 값 — 위가 우선).
    struct SlabModelConditions {
        IrValueId profile = NoIrValue;
        IrValueId strongProfile = NoIrValue;
        IrValueId weakProfile = NoIrValue;
        IrValueId wrap = NoIrValue;
        IrValueId foliage = NoIrValue;
        IrValueId cloth = NoIrValue;
        IrValueId clearCoat = NoIrValue;
        IrValueId thin = NoIrValue;
    };

    // ExportClosures의 마디 하나다. next는 plan의 다음 자리, closures는 이 마디 아래 closure
    // 비트다. 돌려주는 값은 자식 번호(closure 또는 IrLayeredFirstOperator + 연산)다.
    Result<uint8> ExportClosureNode(IrValueId surface, IrValueId thickness,
                                    const SurfaceClosurePlan& plan, uint32& next,
                                    SurfaceClosureTree& out, uint8& closures) noexcept;
    // 예산이 끈 기능의 값을 지운다. 셰이더가 쓰는 단어 수가 센 수를 넘지 않는다.
    void LimitSlabFeatures(uint16 features, bool bottom, SurfaceSlab& slab) noexcept;
    SlabModelConditions SlabConditions(const SurfaceSlab& slab) noexcept;
    // 조건 사슬이 고르는 셰이딩 모델 번호 값이다.
    IrValueId SlabModel(const SlabModelConditions& conditions) noexcept;
    // underOperator면 고전 preset을 slab으로 바꿔 내보낸다(연산 아래 — 6.11절 MS2d2).
    Result<bool> ExportSurface(IrValueId surface, bool underOperator, SurfaceRecord& out) noexcept;
    // 뿌리 Select: 두 쪽을 내보내고 칸마다 고른다.
    Result<bool> ExportSelect(const SurfaceRecord& record, SurfaceRecord& out) noexcept;
    // 트리를 slab 하나로 접는다(thickness는 cm, bottom은 층 바닥 여부).
    Result<void> Fold(IrValueId surface, IrValueId thickness, bool bottom,
                      SurfaceSlab& out) noexcept;
    // slab 입력(raw — MeanFreePath는 입력 MFP, RadiusScale 자리는 MFP Scale)으로 slab 값 묶음을
    // 만든다(UE InternalGetSubstrateSlabBSDF). profile이면 Diffusion이 Profile이 된다.
    Result<void> BuildSlab(const SurfaceSlab& in, SlabSubsurface type, bool profile,
                           IrValueId thickness, bool bottom, SurfaceSlab& out) noexcept;
    // 고전 preset을 slab으로 바꾼다(UE SubstrateConvertLegacyMaterialDynamic).
    Result<void> LegacySlab(const SurfaceRecord& record, SurfaceSlab& out) noexcept;
    Result<void> LegacyModelSlab(const SurfaceRecord& record, ShadingModel model,
                                 SurfaceSlab& out) noexcept;
    // 연산 parameter blending이다(UE S:2853–3361).
    void BlendHorizontal(SurfaceSlab& background, SurfaceSlab& foreground, IrValueId mix,
                         SurfaceSlab& out) noexcept;
    void BlendAdd(SurfaceSlab& a, SurfaceSlab& b, SurfaceSlab& out) noexcept;
    void BlendVertical(SurfaceSlab& top, SurfaceSlab& base, SurfaceSlab& out) noexcept;
    void SelectSlab(IrValueId condition, const SurfaceSlab& whenTrue, const SurfaceSlab& whenFalse,
                    SurfaceSlab& out) noexcept;
    // 섞기 전 F90 굽기의 NoV다(그 slab의 노멀 — HLSLT:13597–13598).
    IrValueId SlabNoV(const SurfaceSlab& slab) noexcept;
    // Profile 병합 뒤 SSS 종류를 정리한다(RadiusScale 0이면 None, 그 밖은 MFP 0이면 None).
    IrValueId MergedSubsurface(IrValueId merged, IrValueId radiusScale, IrValueId mfp) noexcept;
    // slab의 F90을 F0에 굽는다(UE SubstrateBakeF90ToReflectivity).
    void BakeF90(SurfaceSlab& slab, IrValueId noV) noexcept;
    // 글린트를 평균 비율로 F0·F90에 굽고 없앤다(표면 하나나 섞은 slab은 조각을 담지 못한다).
    void BakeGlint(SurfaceSlab& slab) noexcept;
    // specular profile을 (NoV, 나머지 각도 1)의 색으로 F0·F90에 굽고 없앤다(UE
    // SubstrateBakeSpecularProfileToReflectivity). BakeF90 뒤에 부른다.
    void BakeSpecularProfile(SurfaceSlab& slab, IrValueId noV) noexcept;
    // slab을 고전 칸으로 내보낸다(UE SubstrateMaterialExportOut — origin은 경고 위치).
    Result<void> ExportSlab(const SurfaceSlab& slab, const Guid& origin,
                            SurfaceRecord& out) noexcept;
    // 칸 하나의 기본값이다(Select가 한쪽만 쓴 칸을 채운다 — DefaultSurfaceAttributes).
    IrValueId FieldDefault(SurfaceField field) noexcept;
    // 머티리얼 기본 subsurface profile 값이다(null asset id — 쿠킹이 기본 행으로 바꾼다).
    IrValueId DefaultProfile() noexcept;

    Translator& translator_;
    LoweringContext& context_;
    SurfaceMath math_;
    SystemAllocator scratch_;
    Array<FoldedSlab> folded_;
    IrValueId camera_ = NoIrValue;
};

} // namespace rocks::material::detail
