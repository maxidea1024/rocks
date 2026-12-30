#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 Blend Space A2f 임포터 unreal_blend_space다(Docs/Design/UnrealExchange 23.6절). 네 클래스
// (BlendSpace, BlendSpace1D, AimOffsetBlendSpace, AimOffsetBlendSpace1D)를 모두 받는다. 에셋
// JSON(역할 asset)을 다시 검사하고 ExchangeAnimationBlend 변환과 ImportAnimationBlend(23.5절)로
// AnimationBlend를 만든 뒤 태그를 단다. 종류별 임포터(ExchangeServiceKind)가 서비스 임포트로
// 부른다.
//
// 사용 예(임포터 표 등록 — 묶음은 UnrealExchangeImporterSet):
//   UnrealBlendSpaceImporter importer;
//   auto registered = table.Register(importer);
namespace rocks {

inline constexpr StringView UnrealBlendSpaceImporterName = "unreal_blend_space";

// 수명: 표 등록 토큰보다 오래 산다.
class ROCKS_UNREALEXCHANGE_API UnrealBlendSpaceImporter final : public AssetImporter {
public:
    UnrealBlendSpaceImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 실패(context.Fail — 코드 / 오류 / detail): 문서·클래스·objectPath·blob 원본은 텍스처 임포터와
    // 같다(UnrealTextureImporter.h), 변환 실패는 그 코드·detail(ExchangeAnimationBlend::Build),
    // 출력·태그 오류, ImportAnimationBlend의 오류(변환이 만든 진단 없는 실패는 그 오류 그대로).
    // 경고: 변환의 경고와 ImportAnimationBlend의 경고.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
