#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 지형 grass 종류 A2f 임포터 unreal_grass_type이다(Docs/Design/UnrealExchange 24.2절): 에셋
// JSON(역할 asset)을 다시 검사하고 설정 테이블(ExchangeGrassTypeSettings.h)로 TerrainGrassType을
// 채운 뒤 값을 검증해 태그를 단다. 메시와 재질은 Soft로 가리킨다. 종류별
// 임포터(ExchangeServiceKind)가 서비스 임포트로 부르고, 묶음 파일이 그 자리에 있으면 일반
// asset-reimport도 같은 결과를 낸다.
//
// 사용 예(임포터 테이블 등록 — 묶음은 UnrealExchangeImporterSet):
//   UnrealGrassTypeImporter importer;
//   auto registered = table.Register(importer);
namespace rocks {

// 임포터 이름이다(24.2절 1번).
inline constexpr StringView UnrealGrassTypeImporterName = "unreal_grass_type";

// 수명: 테이블 등록 토큰보다 오래 산다.
class ROCKS_UNREALEXCHANGE_API UnrealGrassTypeImporter final : public AssetImporter {
public:
    UnrealGrassTypeImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 24.2절 1번 순서로 검사하고 출력을 채운다. 실패(context.Fail — 코드 / 오류 / detail): 문서·
    // 클래스·objectPath·blob 원본은 텍스처 임포터와 같다(UnrealTextureImporter.h), data에
    // usesQualityLevels(bool)가 없음 CorruptBundle / CorruptData, 설정 덤프 내용(번역·ImportJson
    // 거부 — 참조 대상의 타입 포함) InvalidSource / CorruptData, 범위 밖 값 InvalidSource /
    // CorruptData(detail = variety 번호). 출력·태그·Registry 오류와 할당 실패는 진단 없이 그
    // 오류다. 경고: 설정 번역의 UnsupportedSetting(detail = 최상위 행 번호).
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
