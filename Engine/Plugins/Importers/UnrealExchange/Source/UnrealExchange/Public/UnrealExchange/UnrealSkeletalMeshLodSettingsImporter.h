#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 스킨 메시 LOD 설정 A2f 임포터 unreal_skeletal_mesh_lod_settings다(Docs/Design/UnrealExchange
// 27.2절): 에셋 JSON(역할 asset)을 다시 검사하고 설정 표(ExchangeSkeletalMeshLodSettings.h)로
// SkeletalMeshLodSettings를 채운 뒤 태그를 단다. 종류별 임포터(ExchangeServiceKind)가 서비스
// 임포트로 부르고, 묶음 파일이 그 자리에 있으면 일반 asset-reimport도 같은 결과를 낸다.
//
// 사용 예(임포터 표 등록 — 묶음은 UnrealExchangeImporterSet):
//   UnrealSkeletalMeshLodSettingsImporter importer;
//   auto registered = table.Register(importer);
namespace rocks {

// 임포터 이름이다(27.2절 1번).
inline constexpr StringView UnrealSkeletalMeshLodSettingsImporterName =
    "unreal_skeletal_mesh_lod_settings";

// 수명: 표 등록 토큰보다 오래 산다.
class ROCKS_UNREALEXCHANGE_API UnrealSkeletalMeshLodSettingsImporter final : public AssetImporter {
public:
    UnrealSkeletalMeshLodSettingsImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 27.2절 1번 순서로 검사하고 출력을 채운다. 실패(context.Fail — 코드 / 오류): 문서·클래스·
    // objectPath·blob 원본은 텍스처 임포터와 같다(UnrealTextureImporter.h), 설정 덤프 내용은
    // InvalidSource / CorruptData(번역·ImportJson 거부)다. 출력·태그·Registry 오류와 할당 실패는
    // 진단 없이 그 오류다. 경고: 설정 번역의 UnsupportedSetting(detail = 행 번호).
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
