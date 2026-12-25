#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>

// 기본 도형 원본(`.rshape`) 임포터다(Docs/Design/RocksStrata 36.3절 24 STD227). 원본은 JSON5 객체
// {"format": "rocks.basic-shape", "formatVersion": 1, "shape": "Cube"}이고(shape는 Cube·Sphere·
// Cylinder·Cone·Plane·ShaderBall), BuildBasicShapeMesh로 지은 메시와 BuildBasicShapeCollision 단순 충돌로
// StaticMesh 하나를 만든다(슬롯 하나 "Material" — 머티리얼 비움). 엔진 `/Engine/BasicShapes` 다섯
// 에셋이 이 형식이다.
//
// 사용 예(명령 호스트 — 제품 임포터 묶음):
//   BasicShapeImporter shapes;
//   (void)RegisterBasicShapeImporter(&shapes, table, tokens);
//
// 스레드: 임포트 문맥의 Registry 소유 스레드 전용이다.
namespace rocks {

inline constexpr StringView BasicShapeImporterName = "basic_shape";
inline constexpr uint32 BasicShapeImporterVersion = 2;
// 원본 형식 이름과 버전이다.
inline constexpr StringView BasicShapeSourceFormat = "rocks.basic-shape";
inline constexpr uint32 BasicShapeSourceFormatVersion = 1;

class ROCKS_MESHTOOLS_API BasicShapeImporter final : public AssetImporter {
public:
    BasicShapeImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 오류(진단): 원본 형식(JSON 문법·최상위 키 format·formatVersion·shape 밖의 키·format·
    // formatVersion·모르는 shape) InvalidSource(영어 Log에 사유), 메시·충돌 짓기와 StaticMesh
    // 임포트는 ImportStaticMesh의 진단, 할당 실패.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

// importer(BasicShapeImporter*)를 table에 등록하고 토큰을 tokens 뒤에 더한다(제품 임포터 묶음).
// 오류: state null InvalidArgument, 등록 오류, 할당 실패.
ROCKS_MESHTOOLS_API Result<void>
RegisterBasicShapeImporter(void* state, AssetImporterTable& table,
                           Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks
