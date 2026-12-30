#pragma once

#include <AssetDatabase/AssetImporter.h>

// 교환 물리 에셋 A2f 임포터 unreal_physics_asset이다(Docs/Design/UnrealExchange 22.2절): 에셋
// JSON(역할 asset)을 다시 검사하고 body·constraint·충돌 끔 쌍을 옮겨 PhysicsAsset을 통째로 다시 쓴
// 뒤 ValidatePhysicsAsset으로 검증해 태그를 단다. 종류별 임포터(ExchangeServiceKind)가 서비스
// 임포트로 부르고, 묶음 파일이 그 자리에 있으면 일반 asset-reimport도 같은 결과를 낸다.
//
// 사용 예(임포터 표 등록 — 묶음은 UnrealExchangeImporterSet):
//   UnrealPhysicsAssetImporter importer;
//   auto registered = table.Register(importer);
namespace rocks {

// 임포터 이름이다(22.2절 1번).
inline constexpr StringView UnrealPhysicsAssetImporterName = "unreal_physics_asset";

// 수명: 표 등록 토큰보다 오래 산다.
class ROCKS_UNREALEXCHANGE_API UnrealPhysicsAssetImporter final : public AssetImporter {
public:
    UnrealPhysicsAssetImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 22.2절 1번 순서로 검사하고 출력을 채운다. 실패(context.Fail — 코드 / 오류 / detail): 문서·
    // 클래스·objectPath·blob 원본은 텍스처 임포터와 같다(UnrealTextureImporter.h), 덤프 형식
    // CorruptBundle / CorruptData와 설정 번역 거부 InvalidSource / CorruptData(detail = body·
    // constraint·쌍 번호, 최상위 값은 행 번호), 물리 재질 참조가 다른 클래스 TypeMismatch(detail =
    // body 번호), 볼록 형상·검증(ValidatePhysicsAsset) 위반 InvalidSource / CorruptData(detail =
    // body·constraint·쌍 번호). 출력·태그·Registry 오류와 할당 실패는 진단 없이 그 오류다. 경고:
    // UnsupportedSetting(detail = 행 번호)·UnsupportedCollisionShape(detail = 형상 종류).
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
