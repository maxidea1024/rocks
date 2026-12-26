#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <Core/Containers/Array.h>

// Plume 스크립트 텍스트 원본(`.rplumescript`) 임포터다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.13-BasicModules.ko.md PU4f1a). 원본은 JSON5 객체 {"format": "rocks.plume-script-source",
// "formatVersion": 1, "properties": {경로: 값}, "version": {"id": Guid, "properties": {경로: 값}},
// "graph": rocks.graph-document}다. 대표 에셋 PlumeScript와 버전 하위 객체 PlumeScriptVersion
// 하나를 만들어 속성을 대입하고(asset-set 값 표기 — Text 칸은 결정적 id의 Localized), 그래프를 읽어
// PlumeSchema로 검증하고 정규 순서로 저장한다. version.portDefaults([{"node": Guid, "class": 포트
// 타입 이름, "properties": 리플렉션 JSON 객체}])는 Input 노드의 기본 포트 객체를 판 holder
// "PortDefaults" 아래에 만든다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.8절 —
// 키가 없으면 빈 테이블). 엔진 기본 모듈·함수·동적
// 입력(Engine/SourceArt/Plume)과 시험 스크립트가 이 형식을 쓴다.
//
// 사용 예(명령 호스트 — 제품 임포터 묶음):
//   PlumeScriptSourceImporter plume;
//   (void)RegisterPlumeScriptSourceImporter(&plume, table, tokens);
//
// 스레드: 임포트 문맥의 Registry 소유 스레드 전용이다.
namespace rocks {

inline constexpr StringView PlumeScriptSourceImporterName = "plume_script_source";
inline constexpr uint32 PlumeScriptSourceImporterVersion = 1;
// 원본 형식 이름과 버전이다.
inline constexpr StringView PlumeScriptSourceFormat = "rocks.plume-script-source";
inline constexpr uint32 PlumeScriptSourceFormatVersion = 1;
// Text 칸 id 도메인이다(Docs/Design/Localization 6.4절 외부 데이터 재임포트 규칙 — id =
// DeriveGuid(도메인, [에셋 id, "", 필드 경로])).
inline constexpr StringView PlumeScriptSourceTextDomain = "Rocks.Text.Imported.v1";

class ROCKS_PLUMECOOK_API PlumeScriptSourceImporter final : public AssetImporter {
public:
    PlumeScriptSourceImporter() noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    // 오류(진단은 모두 InvalidSource — 영어 Log에 사유):
    // - 원본 형식(JSON 문법·최상위 키·format·formatVersion·properties·version·version 키·graph
    //   모양·version.id가 Guid가 아니거나 0): detail 0.
    // - 속성 대입 실패·쓸 수 없는 칸(properties의 versions·exposedVersion·versioningEnabled·
    //   liveConstants, version.properties의 graph·graphLayout·version.id — 첫 경로 조각 대소문자
    //   무시)·Text 칸 값이 문자열이 아님: detail = 키 번호(1부터, properties 다음
    //   version.properties 차례로 셈).
    // - 그래프 읽기·검증 오류, 모르는 노드 종류, 역할 검사(role이 Module·Function·DynamicInput이
    //   아님, 꺼지지 않은 출력 노드가 하나가 아님, 출력 노드 역할이 role과 다름): detail 0.
    // 할당 실패는 OutOfMemory, 이 구성원의 주 출력 id(MemberAsset)가 비면 InvalidArgument, 에디터
    // 데이터가 없는 빌드(ROCKS_WITH_EDITOR_DATA 0)는 Unsupported다.
    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
};

// importer(PlumeScriptSourceImporter*)를 table에 등록하고 토큰을 tokens 뒤에 더한다(제품 임포터
// 묶음). 오류: state null InvalidArgument, 등록 오류, 할당 실패.
ROCKS_PLUMECOOK_API Result<void>
RegisterPlumeScriptSourceImporter(void* state, AssetImporterTable& table,
                                  Array<AssetImporterRegistration>& tokens) noexcept;

} // namespace rocks
