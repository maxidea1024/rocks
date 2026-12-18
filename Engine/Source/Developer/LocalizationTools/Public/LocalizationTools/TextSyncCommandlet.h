#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// text-sync 명령이다(Docs/Design/Localization 7.3절 "LZ3h 구현 규칙" — 루트와 모듈 찾기·명령,
// LZ3h3). 저장소(엔진·엔진 플러그인)와 선택한 프로젝트(프로젝트·프로젝트 플러그인)의 모듈 소스에서
// `Loc` 호출을 모아(ScanCodeTexts) 번역 파일을 맞춘다(SyncTextFiles). RocksCommandlet이 등록하고,
// 시험은 프로세스 안에서 부른다.
//
// 사용법: text-sync [--root=<저장소 폴더>] [--project=<프로젝트 폴더>] [--date=YYYY-MM-DD]
//                   [--check]
//   --root    없으면 엔진 폴더(FindEngineDirectory)의 부모다. 그 아래 `Engine` 폴더가 있어야 한다.
//   --project 프로젝트 폴더(`Source`·`Plugins`·`Content/Localization`)다.
//   --date    Retired에 적는 날짜다. 없으면 오늘 UTC 날짜다.
//   --check   파일을 쓰지 않고 바꿀 파일만 알린다(바뀔 것이 있으면 종료 1).
//
// 출력: 진단은 표준 오류에 `<경로>:<행>:<열>: error|warning: <메시지>`(경로는 저장소·프로젝트 폴더
// 기준 상대), 표준 출력에 바꾼 파일(`wrote`·`removed`, check면 `would write`·`would remove`),
// 언어별 바뀐 항목 수, 끝줄 요약(`text-sync: N modules, N texts[, N metadata texts][, N assets,
// N asset texts], N written, N removed` — 메타데이터 수는 TextSyncCommandContext가 있을 때, 에셋
// 수는 그 assets 공급이 있을 때)이다.
//
// 사용 예(호스트):
//   registry.Register({"text-sync", "Synchronize the translation files with the Loc calls.",
//                      &RunTextSyncCommand, nullptr});
namespace rocks {

// 종료 코드다. Failed는 문구·번역 파일 오류, 귀속 파일 오류·모으지 못한 메타데이터 항목
// (TextSyncCommandContext가 있을 때), check의 바뀜, IO·할당 실패(`text-sync: failed (<오류
// 이름>)` — IO 실패면 ` at <경로>`)다. Usage는 모르는 인자·같은 인자 두 번·빈 값·틀린 날짜·`Engine`
// 폴더가 없는 저장소 폴더·없는 프로젝트 폴더·엔진 폴더를 찾지 못함이다.
inline constexpr int32 TextSyncCommandSuccess = 0;
inline constexpr int32 TextSyncCommandFailed = 1;
inline constexpr int32 TextSyncCommandUsage = 2;

class TypeRegistry;

class TextSyncAssetSource;

class TextSyncAssetWriter;

// 메타데이터 범위도 맞추는 호스트가 명령에 주는 context다(7.3절 "LZ5a2d2a 구현 규칙"). types는
// 호스트가 모든 리플렉션 모듈(엔진·엔진 플러그인, `--project`면 프로젝트·프로젝트 플러그인)을
// 시작하고 타입 등록기를 붙인 등록부다. 빌림이고 명령 동안 살아 있으며 다른 스레드가 바꾸지 않는다.
// assets는 에셋 문구를 모을 호스트 공급이다(7.3절 "LZ5c3d1 구현 규칙" — 빌림, null이면 에셋 범위는
// Keep). text-check도 같은 context를 받는다(7.3절 "LZ5c3e1 구현 규칙" — types는 쓰지 않는다).
// text-fix-ids도 받는다(7.3절 "LZ5c3e2a 구현 규칙" — types·assets 둘 다 있어야 한다). writer는
// text-fix-ids `--apply`가 에셋을 저장할 호스트 쓰기다(7.3절 "LZ5c3e2b2 구현 규칙" — 빌림, null이면
// `--apply`는 사용법 오류). text-sync·text-check는 writer를 쓰지 않는다.
//
// 사용 예(호스트):
//   TextSyncCommandContext metadata{&registrations.Types(), &assetSource};
//   auto ran = RunTextSyncCommand(&metadata, args, output);
struct TextSyncCommandContext {
    TypeRegistry* types = nullptr;
    TextSyncAssetSource* assets = nullptr;
    TextSyncAssetWriter* writer = nullptr;
};

// 명령 본체다. context가 nullptr이면 메타데이터 범위(`Meta` 폴더)를 손대지 않는다(RocksCommandlet —
// 에디터·프로젝트 모듈을 싣지 못한다). TextSyncCommandContext*이면 걷는 모듈의
// `<모듈>.rocksids.json` type 항목으로 그 등록부에서 메타데이터 문구를 모아(GatherMetadataTexts)
// 메타데이터 범위도 맞춘다(TextSyncMetadata::Sync). 귀속 파일 오류·모으지 못한 항목은 진단 뒤 종료
// 코드 Failed(아무 파일도 쓰지 않는다)이고, 끝줄에 메타데이터 문구 수가 붙는다. context의 assets
// 공급이 있으면 `/Engine`(엔진 루트)과 `--project`면 `/Game`(프로젝트 루트)의 에셋 문구도 모아 에셋
// 범위를 맞춘다(TextSyncAssets::Sync — 7.3절 "LZ5c3d1 구현 규칙"). 모으지 못한 에셋은 진단 뒤 종료
// 코드 Failed(아무 파일도 쓰지 않는다)다. 파일은 물리 파일 시스템에서 읽고 쓴다. Result 실패는 출력
// 실패(그 오류)와 output.write가 없음·context의 types가 null·공급 계약 위반(마운트 밖 경로·빈 경로
// 구성 요소·같은 경로 둘 — InvalidArgument) 뿐이다.
ROCKS_LOCALIZATIONTOOLS_API Result<int32>
RunTextSyncCommand(void* context, Span<const StringView> args, CommandletOutput& output) noexcept;

} // namespace rocks
