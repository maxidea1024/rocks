#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 IK 리타기터(IKRetargeter) A2f 임포터 unreal_ik_retargeter다(Docs/Design/UnrealExchange
// 26.6절). 에셋 JSON(역할 asset)을 다시 검사하고 ExchangePoseRetarget 변환으로 PoseRetarget을 만든
// 뒤 태그를 단다. 종류별 임포터(ExchangeServiceKind)가 서비스 임포트로 부른다.
//
// 사용 예(임포터 표 등록 — 묶음은 UnrealExchangeImporterSet):
//   UnrealIkRetargeterImporter importer;
//   auto registered = table.Register(importer);
namespace rocks {

inline constexpr StringView UnrealIkRetargeterImporterName = "unreal_ik_retargeter";

// 수명: 표 등록 토큰보다 오래 산다.
class ROCKS_UNREALEXCHANGE_API UnrealIkRetargeterImporter final : public AssetImporter {
public:
    UnrealIkRetargeterImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 실패(context.Fail — 코드 / 오류 / detail): 문서·클래스·objectPath·blob 원본은 텍스처 임포터와
    // 같다(UnrealTextureImporter.h), 변환 실패는 그 코드·detail(ExchangePoseRetarget::Build), rig
    // 에셋이 IkRig가 아니면 TypeMismatch / TypeMismatch / 0, 출력·태그 오류, Registry 오류.
    // 경고: 변환의 경고. 만든 리타깃의 잘못(ValidatePoseRetarget)은 로그로만 알린다.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
