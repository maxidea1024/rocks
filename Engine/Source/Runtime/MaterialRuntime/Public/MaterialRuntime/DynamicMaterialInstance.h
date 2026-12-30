#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <MaterialRuntime/DynamicMaterialReferenceCounts.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <MaterialSchema/ParameterKey.h>

// 실행 중 파라미터를 바꾸는 머티리얼 인스턴스다(Docs/Design/MaterialSystem 9.6절, UiToolkit 41.12절
// b4 3항 — UE UMaterialInstanceDynamic의 값 표). 부모의 평탄화된 파라미터 표를 복사해 쥐고, 값만
// 바꾼다. 장치 자원·렌더러 등록은 소유자(UI MaterialBrush, 월드 컴포넌트)가 한다. 소유자는 값이
// 바뀐 것을 Version()으로 알고 렌더러에 보낸다.
//
// 부모 표는 렌더 표 공간이다: 머티리얼이면 Material::parameters와 referencedTextures 수, 머티리얼
// 인스턴스면 BuildMaterialTextureTable을 거친 parameters와 그 표 크기(텍스처 override가 덧붙은
// 번호 — 41.12절 3항).
//
// 텍스처 값은 텍스처 칸 번호다. 처음 칸 수(BaseTextureCount) 뒤의 번호는 소유자가 붙인 런타임
// 칸이다 (MaterialSystem 9.6절). 소유자는 칸을 붙이면 SetTextureCount로 전체 수를 먼저 알린다.
//
// sparse volume texture(SVT) 값은 SVT 표 번호다(번호 공간이 텍스처와 따로다 — MaterialSystem 6.14절
// 9항). 머티리얼이면 referencedSparseVolumeTextures, 인스턴스면
// BuildMaterialSparseVolumeTextureTable 표다. 런타임 칸은 없다 — 표 안의 SVT만 고른다.
//
// 런타임 가상 텍스처 값은 가상 텍스처 표 번호이고, 텍스처처럼 소유자가 표 뒤에 런타임 칸을 붙인다
// (VirtualTexture 7.7절). 칸을 붙이면 SetVirtualTextureCount로 전체 수를 먼저 알린다.
//
// 사용 예:
//   material::DynamicMaterialReferenceCounts counts;
//   counts.textures = static_cast<uint32>(material.referencedTextures.Size());
//   auto instance = material::DynamicMaterialInstance::TryCreate(material.parameters.View(),
//   counts,
//                                                                allocator);
//   auto slot = instance.Value().FindSlot(glowName);   // 한 번 얻어 둔다
//   (void)instance.Value().SetScalar(slot.Value(), 0.5f);
//   if (instance.Value().Version() != sent) { Send(instance.Value().Parameters()); }
//
// 스레드: 한 스레드에서 쓴다(동기화 없음). 이동만 된다 — 이동한 원본은 빈 표가 된다.
namespace rocks::material {

class ROCKS_MATERIALRUNTIME_API DynamicMaterialInstance {
public:
    // parent를 깊게 복사해 만든다. counts는 parent의 참조 값이 쓰는 번호 공간들의 크기다. 오류:
    // parent가 CompareParameterKeys 순으로 정렬·유일이 아니거나 참조 값이 그 종류의 크기 이상이면
    // CorruptData, 할당 실패.
    static Result<DynamicMaterialInstance> TryCreate(Span<const MaterialParameterInfo> parent,
                                                     const DynamicMaterialReferenceCounts& counts,
                                                     Allocator& allocator) noexcept;

    DynamicMaterialInstance(DynamicMaterialInstance&& other) noexcept;
    DynamicMaterialInstance& operator=(DynamicMaterialInstance&& other) noexcept;
    DynamicMaterialInstance(const DynamicMaterialInstance&) = delete;
    DynamicMaterialInstance& operator=(const DynamicMaterialInstance&) = delete;
    ~DynamicMaterialInstance() noexcept = default;

    // 키로 slot을 찾는다(이진 탐색). 오류: 없으면 NotFound.
    Result<uint32> FindSlot(const ParameterKey& key) const noexcept;
    // 전역 scope 파라미터 가운데 이름이 같은 것의 slot이다(UE SetScalarParameterValue(FName)의 편의
    // 판 — 매 프레임 부르지 말고 slot을 한 번 얻어 둔다). 함수 호출·레이어 scope는 키로만 찾는다.
    // 오류: 없으면 NotFound, 둘 이상이면 InvalidArgument(다른 에셋의 같은 이름 — 키로 찾는다), 표의
    // 이름과 다른 pool의 이름이면 WrongContext(Name은 pool까지 비교한다 — MaterialSystem 9.6절).
    Result<uint32> FindSlot(Name name) const noexcept;

    // 값을 바꾼다. 값 검사는 하지 않는다(NaN도 그대로 — UE와 같다). 값이 실제로 바뀌면(비트 비교)
    // Version이 1 오른다. 오류: slot 범위 밖 InvalidArgument, static 종류(StaticSwitch·
    // StaticComponentMask·StaticEnum·ParameterCollection)와 아직 적용하지 않는 종류
    // (TextureCollection·Font) Unsupported, 그 밖의 종류가 다르면
    // TypeMismatch.
    Result<void> SetScalar(uint32 slot, float value) noexcept;
    Result<void> SetVector(uint32 slot, const LinearColor& value) noexcept;
    Result<void> SetDoubleVector(uint32 slot,
                                 const double (&value)[MaterialParameterComponents]) noexcept;
    // DynamicBool이다(defaults[0] 1.0/0.0 — 인스턴스 해석기와 같다).
    Result<void> SetBool(uint32 slot, bool value) noexcept;
    // Texture다. reference는 NoMaterialReference(텍스처 없음 — 렌더러의 기본 흰 텍스처)이거나
    // TextureCount() 미만이어야 한다. 그 밖은 InvalidArgument다(위 오류에 더해).
    Result<void> SetTexture(uint32 slot, uint32 reference) noexcept;
    // SparseVolumeTexture다(UE SetSparseVolumeTextureParameterValue). reference는
    // NoMaterialReference(없음 — 0 표본)이거나 SparseVolumeTextureCount() 미만이어야 한다. 그 밖은
    // InvalidArgument다(위 오류에 더해).
    Result<void> SetSparseVolumeTexture(uint32 slot, uint32 reference) noexcept;
    // RuntimeVirtualTexture다(UE SetRuntimeVirtualTextureParameterValue). reference는
    // NoMaterialReference(없음 — 비어 있는 것으로 읽는다)이거나 VirtualTextureCount() 미만이어야
    // 한다. 그 밖은 InvalidArgument다(위 오류에 더해).
    Result<void> SetVirtualTexture(uint32 slot, uint32 reference) noexcept;

    // 런타임 칸을 포함한 전체 텍스처 칸 수를 알린다. Version은 오르지 않는다(값이 아니다).
    // 오류: count < BaseTextureCount(), 또는 어떤 텍스처 값이 count 이상이면 InvalidArgument.
    Result<void> SetTextureCount(uint32 count) noexcept;
    // 가상 텍스처 칸 수다. 규칙은 SetTextureCount와 같다.
    Result<void> SetVirtualTextureCount(uint32 count) noexcept;

    // 값이 바뀔 때마다 1 오른다(처음 0).
    uint64 Version() const noexcept {
        return version_;
    }

    Span<const MaterialParameterInfo> Parameters() const noexcept {
        return parameters_.View();
    }

    uint32 ParameterCount() const noexcept {
        return static_cast<uint32>(parameters_.Size());
    }

    // 오류: slot 범위 밖 InvalidArgument.
    Result<MaterialParameterType> SlotType(uint32 slot) const noexcept;

    // 만들 때의 텍스처 칸 수다(부모 번호 공간).
    uint32 BaseTextureCount() const noexcept {
        return baseTextureCount_;
    }

    uint32 TextureCount() const noexcept {
        return textureCount_;
    }

    // SVT 표 크기다(만들 때 정하고 바뀌지 않는다).
    uint32 SparseVolumeTextureCount() const noexcept {
        return sparseVolumeTextureCount_;
    }

    // 런타임 칸을 포함한 가상 텍스처 칸 수다.
    uint32 VirtualTextureCount() const noexcept {
        return virtualTextureCount_;
    }

    // 부모 표의 참조 값이다(되돌리기용 — NoMaterialReference일 수 있다). 그 파라미터 종류의 표
    // 번호다. 오류: slot 범위 밖 InvalidArgument, 참조 값이 없는 종류(HasReferenceValue)면
    // TypeMismatch.
    Result<uint32> ParentTexture(uint32 slot) const noexcept;

private:
    DynamicMaterialInstance(Array<MaterialParameterInfo>&& parameters,
                            Array<uint32>&& parentTextures,
                            const DynamicMaterialReferenceCounts& counts) noexcept;

    Result<MaterialParameterInfo*> Writable(uint32 slot, MaterialParameterType type) noexcept;
    // components 개 값을 비트 비교로 바꾸고 바뀌면 version을 올린다.
    void Store(MaterialParameterInfo& parameter, const double* values, usize components) noexcept;
    // type 파라미터의 번호를 바꾼다(count는 그 종류의 번호 공간 크기).
    Result<void> StoreReference(uint32 slot, MaterialParameterType type, uint32 reference,
                                uint32 count) noexcept;
    // type 값이 모두 count 안이면 참이다.
    bool ReferencesFit(MaterialParameterType type, uint32 count) const noexcept;

    Array<MaterialParameterInfo> parameters_;
    // slot마다 부모의 참조 값이다(참조 값이 없는 종류는 NoMaterialReference).
    Array<uint32> parentTextures_;
    uint32 baseTextureCount_ = 0;
    uint32 textureCount_ = 0;
    uint32 sparseVolumeTextureCount_ = 0;
    uint32 baseVirtualTextureCount_ = 0;
    uint32 virtualTextureCount_ = 0;
    uint64 version_ = 0;
};

} // namespace rocks::material
