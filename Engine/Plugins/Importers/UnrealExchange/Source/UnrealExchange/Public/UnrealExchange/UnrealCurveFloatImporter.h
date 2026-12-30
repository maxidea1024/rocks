#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 스칼라 커브 A2f 임포터 unreal_curve_float다(Docs/Design/UnrealExchange 21.3절): 에셋
// JSON(역할 asset)을 다시 검사하고 data.curve를 FloatCurveAsset에 옮긴 뒤 태그를 단다. 종류별
// 임포터(ExchangeServiceKind)가 서비스 임포트로 부른다.
//
// 사용 예(임포터 표 등록 — 묶음은 UnrealExchangeImporterSet):
//   UnrealCurveFloatImporter importer;
//   auto registered = table.Register(importer);
namespace rocks {

inline constexpr StringView UnrealCurveFloatImporterName = "unreal_curve_float";

// 수명: 표 등록 토큰보다 오래 산다.
class ROCKS_UNREALEXCHANGE_API UnrealCurveFloatImporter final : public AssetImporter {
public:
    UnrealCurveFloatImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 실패(context.Fail — 코드 / 오류 / detail): 문서·클래스·objectPath·blob 원본은 텍스처 임포터와
    // 같다(UnrealTextureImporter.h), data.curve 형식·키 규칙 위반 InvalidSource / CorruptData, 설정
    // 덤프 내용 InvalidSource / CorruptData. 출력·태그·Registry 오류와 할당 실패는 진단 없이 그
    // 오류다. 경고: 설정 번역의 UnsupportedSetting(detail = 행 번호).
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
