#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 AnimMontage A2f 임포터 unreal_anim_montage다(Docs/Design/UnrealExchange 21.6절): 에셋
// JSON(역할 asset)을 다시 검사하고 ExchangeAnimationComposition 변환과
// ImportAnimationComposition(21.5절)으로 AnimationComposition을 만든 뒤 태그를 단다. 종류별
// 임포터(ExchangeServiceKind)가 서비스 임포트로 부른다.
//
// 사용 예(임포터 표 등록 — 묶음은 UnrealExchangeImporterSet):
//   UnrealAnimMontageImporter importer;
//   auto registered = table.Register(importer);
namespace rocks {

inline constexpr StringView UnrealAnimMontageImporterName = "unreal_anim_montage";

// 수명: 표 등록 토큰보다 오래 산다.
class ROCKS_UNREALEXCHANGE_API UnrealAnimMontageImporter final : public AssetImporter {
public:
    UnrealAnimMontageImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 실패(context.Fail — 코드 / 오류 / detail): 문서·클래스·objectPath·blob 원본은 텍스처 임포터와
    // 같다(UnrealTextureImporter.h), 변환 실패는 그 코드·detail(ExchangeAnimationComposition::
    // Build), 출력·태그 오류, ImportAnimationComposition의 오류(변환이 만든 진단 없는 실패는 그
    // 오류 그대로). 경고: 변환의 경고와 ImportAnimationComposition의
    // 경고, 파생이면 UE가 부모에서 복사하지 않는 설정이 부모와 다를 때마다
    // UnsupportedSetting(detail = 그 행, 21.9절).
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
