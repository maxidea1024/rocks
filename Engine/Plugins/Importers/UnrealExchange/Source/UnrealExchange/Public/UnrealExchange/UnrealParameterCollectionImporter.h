#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 파라미터 컬렉션 A2f 임포터다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b3a 5).
namespace rocks {

inline constexpr StringView UnrealParameterCollectionImporterName = "unreal_parameter_collection";

class ROCKS_UNREALEXCHANGE_API UnrealParameterCollectionImporter final : public AssetImporter {
public:
    UnrealParameterCollectionImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 10.6절 6번 공통 검사 뒤 설정 행 표로 출력 ParameterCollection의 scalars·vectors·base(Hard)·
    // scalarBaseOverrides·vectorBaseOverrides를 쓴다(재임포트도 모든 필드를 새 값으로 — 표에 없는
    // 칸이 남지 않게 먼저 비운다).
    //
    // 실패(context.Fail — 코드 / 오류 / detail): 문서·클래스·objectPath는 텍스처 임포터와 같다
    // (UnrealTextureImporter.h), 설정 번역의 CorruptData와 ImportJson 거부는 InvalidSource /
    // CorruptData. 출력·태그·Registry 오류와 할당 실패는 진단 없이 그 오류다. 경고: 모르는 키
    // UnsupportedSetting.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
