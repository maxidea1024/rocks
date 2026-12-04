#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 머티리얼 함수 A2f 임포터다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b3a 4).
namespace rocks {

inline constexpr StringView UnrealMaterialFunctionImporterName = "unreal_material_function";

class ROCKS_UNREALEXCHANGE_API UnrealMaterialFunctionImporter final : public AssetImporter {
public:
    UnrealMaterialFunctionImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 10.6절 6번 공통 검사 뒤 함수 그래프 번역(TranslateExchangeMaterialGraph — function 참, 일반
    // 용도면 sharedParameters 참)을 하고, 출력 MaterialFunction에 설정 행 표(usage·description·
    // userExposedCaption·exposeToLibrary·libraryCategories)와 graph·layout을 쓴 뒤 함수 스키마
    // 진단을 한다(그래프 번역 실패가 설정 경고보다 먼저다 — 머티리얼 임포터와 같은 순서는 설정
    // 번역이 출력과 무관한 경우뿐이다).
    //
    // 실패(context.Fail — 코드 / 오류 / detail): 문서·클래스·objectPath는 텍스처 임포터와 같다
    // (UnrealTextureImporter.h), 설정 행 표는 ApplyExchangeSettings, 그래프 번역은 그 변환의
    // 코드·detail, 스키마 진단의 오류 InvalidSource / InvalidArgument. 출력·태그·Registry·등록부
    // 오류와 할당 실패는 진단 없이 그 오류다. 경고: 설정·그래프 번역의 경고와 스키마 진단의 경고
    // (MaterialTranslationWarning).
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
