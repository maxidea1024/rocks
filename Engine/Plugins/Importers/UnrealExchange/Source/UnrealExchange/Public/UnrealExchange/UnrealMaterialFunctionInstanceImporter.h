#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 머티리얼 함수 인스턴스 A2f 임포터다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b3b1).
namespace rocks {

inline constexpr StringView UnrealMaterialFunctionInstanceImporterName =
    "unreal_material_function_instance";

class ROCKS_UNREALEXCHANGE_API UnrealMaterialFunctionInstanceImporter final : public AssetImporter {
public:
    UnrealMaterialFunctionInstanceImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 10.6절 6번 공통 검사 뒤 부모(Hard)를 열어 부모 사슬 끝 함수의 닫힘에서 파라미터 자리를
    // 모으고, UE override 배열(이름)을 Rocks 키(parameterId, callPath)로 펼쳐 출력
    // MaterialFunctionInstance의 parent와 override 배열 11종을 쓴다(재임포트도 새 값).
    //
    // 실패(context.Fail — 코드 / 오류 / detail): 문서·클래스·objectPath는 텍스처 임포터와 같다
    // (UnrealTextureImporter.h), 부모가 null·이번 임포트에 없음·사슬 끝이 함수가 아님
    // MissingDependency / NotFound(detail 0), override 원소 모양 CorruptBundle / CorruptData
    // (detail = 배열 번호 << 32 | 원소 번호), ImportJson 거부 InvalidSource / CorruptData. 출력·
    // 태그·Registry·등록부 오류와 할당 실패는 진단 없이 그 오류다. 경고: 모르는 키
    // UnsupportedSetting(detail = ExchangeUnknownSettingDetail), override 변환의 경고
    // (WriteParameterOverrides), 자리 모으기의 호출 깊이·순환 UnsupportedSetting.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
