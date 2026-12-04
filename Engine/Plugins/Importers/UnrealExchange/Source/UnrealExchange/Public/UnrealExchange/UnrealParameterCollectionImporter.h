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
    // scalarBaseOverrides·vectorBaseOverrides를 쓴다. 재임포트도 새 임포트와 같은 결과다: 배열 넷은
    // 먼저 비우고 base는 Reference 행이 늘 덤프되는 값(null 포함)으로 덮는다.
    //
    // 실패(context.Fail — 코드 / 오류 / detail): 문서·클래스·objectPath는 텍스처 임포터와 같다
    // (UnrealTextureImporter.h), 파라미터 원소 모양 CorruptBundle / CorruptData(detail = 원소
    // 번호), 설정 번역의 CorruptData와 ImportJson 거부는 InvalidSource / CorruptData.
    // 출력·태그·Registry 오류와 할당 실패는 진단 없이 그 오류다. 경고: 모르는 키·멤버
    // UnsupportedSetting(detail = ExchangeUnknownSettingDetail).
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
