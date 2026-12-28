#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>

// 물리 재질 마스크 임포터다(Docs/Design/PhysicsModule 14.12절, UE FPhysicalMaterialMaskImport).
// 그림 파일 하나(PNG·JPG·BMP·TGA)의 색을 번호로 바꿔 PhysicalMaterialMask의 크기와 텍셀을 쓴다. UV
// 채널과 주소 방식은 건드리지 않으므로, 빈 마스크를 만들어 설정한 뒤 넣거나 다시 임포트해도 남는다.
//
// 그림 확장자의 기본 임포터는 텍스처라 이 임포터는 기본 확장자가 없다. 새로 만들 때는
// `asset-import --importer=physical_material_mask`로 고르고, 새 에셋 메뉴로 만든 빈 마스크에는 에셋
// 메뉴의 "Import..."가 이 임포터를 쓴다(fillsExistingAsset).
//
// 사용 예(명령 호스트 — 제품 임포터 묶음):
//   PhysicalMaterialMaskImporter masks;
//   (void)RegisterPhysicalMaterialMaskImporter(&masks, table, tokens);
//
// 스레드: 임포트 문맥의 Registry 소유 스레드 전용이다.
namespace rocks {

inline constexpr StringView PhysicalMaterialMaskImporterName = "physical_material_mask";
inline constexpr uint32 PhysicalMaterialMaskImporterVersion = 1;

class ROCKS_MESHTOOLS_API PhysicalMaterialMaskImporter final : public AssetImporter {
public:
    PhysicalMaterialMaskImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 여덟 색이 아닌 텍셀이 있으면 경고 UnknownMaskColors(값 = 텍셀 수)를 남기고 성공한다.
    // 오류(진단): 읽지 못하는 파일은 image::DecodeImage의 진단, 한 변이 MaxMaterialMaskSize를
    // 넘거나 픽셀이 8·16 bit 정수가 아니거나 2차원이 아닌 그림이면 InvalidSource, 할당 실패.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

// importer(PhysicalMaterialMaskImporter*)를 table에 등록하고 토큰을 tokens 뒤에 더한다(제품 임포터
// 묶음). 오류: state null InvalidArgument, 등록 오류, 할당 실패.
ROCKS_MESHTOOLS_API Result<void>
RegisterPhysicalMaterialMaskImporter(void* state, AssetImporterTable& table,
                                     Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks
