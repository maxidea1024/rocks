#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 머티리얼 인스턴스 A2f 임포터다(Docs/Design/UnrealExchange 8.7절 14번 UX4b2).
namespace rocks {

inline constexpr StringView UnrealMaterialInstanceImporterName = "unreal_material_instance";

class ROCKS_UNREALEXCHANGE_API UnrealMaterialInstanceImporter final : public AssetImporter {
public:
    UnrealMaterialInstanceImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 10.6절 6번 공통 검사 뒤 설정 행 표(parent·물리 재질·기본값이 아닌 미지원 칸 경고)를 쓰고,
    // 부모 사슬 끝 Material의 닫힘에서 파라미터 자리를 모아 UE override 배열(이름)을 Rocks
    // 키(owner, parameterId, callPath)로 펼쳐 override 배열 11종과 traitOverrides를 쓴다(재임포트도
    // 새 값).
    //
    // 실패(context.Fail — 코드 / 오류 / detail): 문서·클래스·objectPath는 텍스처 임포터와 같다
    // (UnrealTextureImporter.h), 부모가 null·이번 임포트에 없음·사슬 끝이 Material이 아님
    // MissingDependency / NotFound(detail 0), override 원소 모양 CorruptBundle / CorruptData
    // (detail = 배열 번호 << 32 | 원소 번호), 설정 번역·ImportJson 거부 InvalidSource /
    // CorruptData. 출력·태그·Registry·등록부 오류와 할당 실패는 진단 없이 그 오류다. 경고: 설정 행
    // 표의 경고, override 변환의 경고(WriteParameterOverrides), trait override의 값 표 밖 값·사용
    // 플래그 override·레이어 UnsupportedSetting.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
