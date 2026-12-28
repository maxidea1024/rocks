#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>
#include <UnrealExchange/ExchangeSettings.h>

// 교환 물리 재질 마스크 A2f 임포터 unreal_physical_material_mask다(Docs/Design/UnrealExchange
// 19.5절): 에셋 JSON(역할 asset)과 그림 blob을 다시 검사하고, 그림의 색을 번호로 바꿔
// PhysicalMaterialMask를 채운 뒤 태그를 단다. 종류별 임포터(ExchangeServiceKind)가 서비스 임포트로
// 부르고, 묶음 파일이 그 자리에 있으면 일반 asset-reimport도 같은 결과를 낸다.
//
// 사용 예(임포터 표 등록 — 묶음은 UnrealExchangeImporterSet):
//   UnrealPhysicalMaterialMaskImporter importer;
//   auto registered = table.Register(importer);
namespace rocks {

// 임포터 이름이다(19.5절 1번).
inline constexpr StringView UnrealPhysicalMaterialMaskImporterName =
    "unreal_physical_material_mask";

// 마스크 설정 번역 표다(19.5절 2번 — UPhysicalMaterialMask 덤프의 최상위 키마다 행 하나, 정적
// 수명). 경고 detail은 이 표의 행 번호다.
ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow>
ExchangePhysicalMaterialMaskSettingRows() noexcept;

// 수명: 표 등록 토큰보다 오래 산다.
class ROCKS_UNREALEXCHANGE_API UnrealPhysicalMaterialMaskImporter final : public AssetImporter {
public:
    UnrealPhysicalMaterialMaskImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 19.5절 순서로 검사하고 출력을 채운다. 그림이 틀리면 출력을 만들지 않는다. 실패(context.Fail —
    // 코드 / 오류): 문서·클래스·objectPath·blob 원본은 텍스처 임포터와
    // 같다(UnrealTextureImporter.h). data.mask가 없음 CorruptBundle / CorruptData, 그림 모양 위반은
    // 텍스처 원본 변환과 같다. 8·16 bit 정수가 아닌 그림 UnsupportedSourceFormat / Unsupported, 한
    // 변이 MaxMaterialMaskSize를 넘음 InvalidSource / CapacityExceeded, 설정 덤프 내용과 검증
    // InvalidSource / CorruptData. 출력·태그· Registry 오류와 할당 실패는 진단 없이 그 오류다.
    // 경고: 여덟 색이 아닌 텍셀이 있으면 UnknownMaskColors(detail = 텍셀 수), 설정 번역의
    // UnsupportedSetting(detail = 행 번호).
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
