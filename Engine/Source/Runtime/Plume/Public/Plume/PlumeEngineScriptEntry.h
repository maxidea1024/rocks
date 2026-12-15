#pragma once

#include <Core/Guid.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

// 엔진 Plume 스크립트 한
// 줄이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md "자리와 고정 id").
// 표 PlumeEngineScripts(PlumeEngineScriptIds.h)가 모든 엔진 스크립트를 담고 편집기 기본
// 스택·템플릿·엔진 자산 시험이 훑는다.
//
// 사용 예(엔진 자산 시험 — 표 줄마다 원본을 읽어 가져온다):
//   for (const PlumeEngineScriptEntry& entry : PlumeEngineScripts) {
//       ReadEngineFile(entry.sourcePath, ...);
//   }
namespace rocks {

struct PlumeEngineScriptEntry {
    // 에셋 id다(`asset-import ... --asset-id=<이 id>`로 패키지를 만든다).
    AssetId id;
    // 원본 `version.id`이자 노출 버전 id다(호출 노드 scriptVersion이 가리킨다).
    Guid versionId;
    // 논리 패키지 경로다(`/Engine/Plume/...`).
    StringView packagePath;
    // 저장소 Engine 폴더 기준 원본 경로다(`SourceArt/Plume/....rplumescript`).
    StringView sourcePath;
};

} // namespace rocks
