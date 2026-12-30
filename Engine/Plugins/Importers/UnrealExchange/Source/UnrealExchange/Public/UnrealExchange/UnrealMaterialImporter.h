#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 머티리얼 A2f 임포터다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b2).
namespace rocks {

inline constexpr StringView UnrealMaterialImporterName = "unreal_material";

class ROCKS_UNREALEXCHANGE_API UnrealMaterialImporter final : public AssetImporter {
public:
    UnrealMaterialImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 10.6절 6번 공통 검사 뒤 설정 번역(TranslateExchangeMaterialSettings)·그래프 번역
    // (TranslateExchangeMaterialGraph — 노드 등록부는 임포트마다 MaterialCookCatalog)으로 출력
    // Material의 traits·usage·preview(PreviewMesh 참조 포함)·graph·layout을 쓰고, 머티리얼 스키마
    // 진단과 참조 동기화(SyncMaterialReferences)를 한다.
    //
    // 실패(context.Fail — 코드 / 오류 / detail): 문서·클래스·objectPath는 텍스처 임포터와
    // 같다(UnrealTextureImporter.h), 설정·그래프 번역은 그 변환의 코드·detail, 스키마 진단의 오류
    // InvalidSource / InvalidArgument, 열 수 없는 참조 MissingDependency / NotFound. 출력·태그·
    // Registry·등록부 오류와 할당 실패는 진단 없이 그 오류다. 경고: 두 변환의 경고와 스키마 진단의
    // 경고(MaterialTranslationWarning).
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
