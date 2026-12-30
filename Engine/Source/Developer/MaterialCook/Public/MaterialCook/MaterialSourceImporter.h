#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>

// 머티리얼 텍스트 원본(`.rmaterial`) 임포터다(Docs/Design/MaterialSystem 4.7절 EC4a). 원본은 JSON5
// 객체 {"format": "rocks.material-source", "formatVersion": 1, "properties": {경로: 값}, "graph":
// rocks.graph-document}다. 대표 에셋 Material을 만들어 속성을 대입하고(asset-set 값 표기), 그래프를
// 읽어 머티리얼 그래프 스키마로 검증하고, 참조 필드(referencedTextures·parameterCollections)를
// 그래프에서 동기화한다. 재임포트는 기존 에셋을 제자리 갱신하므로 원본 properties에 없는 칸은 지금
// 값을 둔다(임포터 공통 계약). 엔진 기본 머티리얼(11.3절)과 시험 머티리얼이 이 형식을 쓴다.
//
// 사용 예(명령 호스트 — 제품 임포터 묶음):
//   MaterialSourceImporter material;
//   (void)RegisterMaterialSourceImporter(&material, table, tokens);
//
// 스레드: 임포트 문맥의 Registry 소유 스레드 전용이다.
namespace rocks {

inline constexpr StringView MaterialSourceImporterName = "material_source";
inline constexpr uint32 MaterialSourceImporterVersion = 1;
// 원본 형식 이름과 버전이다.
inline constexpr StringView MaterialSourceFormat = "rocks.material-source";
inline constexpr uint32 MaterialSourceFormatVersion = 1;

class ROCKS_MATERIALCOOK_API MaterialSourceImporter final : public AssetImporter {
public:
    MaterialSourceImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 오류(진단): 원본 형식(JSON 문법·최상위 키·format·formatVersion·properties·graph 모양)
    // InvalidSource(detail 0), 속성 대입 실패·쓸 수 없는 칸(그래프·배치·쿠킹 칸·참조 동기화 필드)
    // InvalidSource(detail = properties 키 번호 1부터), 그래프 읽기·검증 오류 InvalidSource(영어
    // Log에 위치·노드·사유), 그래프가 가리키는 에셋을 열 수 없음 MissingDependency(related는
    // 영어 Log), 할당 실패.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

// importer(MaterialSourceImporter*)를 table에 등록하고 토큰을 tokens 뒤에 더한다(제품 임포터 묶음
// — CommandletHost). 오류: state null InvalidArgument, 등록 오류, 할당 실패.
ROCKS_MATERIALCOOK_API Result<void>
RegisterMaterialSourceImporter(void* state, AssetImporterTable& table,
                               Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks
