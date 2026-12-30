#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 붙이려는 프로젝트 manifest의 플러그인 목록이다(Docs/Design/RocksStrata 30.4절 5 ST7b2d —
// ModuleLoader::TryAttachManifest가 ProjectManifestPluginCheck에 넘긴다). 모두 manifest 순서이고,
// 로더가 소유하며 Check 호출 동안만 유효하다.
struct ProjectManifestPlugins {
    // manifest plugins 항목 이름이다(엔진·프로젝트 항목 — 그 빌드에서 모듈이 있던 켠 플러그인).
    Span<const StringView> plugins;
    // manifest targetPlugins의 이름과 활성 값이다(빌드할 때 조건을 평가한 타깃 참조 — 같은 길이).
    Span<const StringView> targetPluginNames;
    Span<const bool> targetPluginEnabled;
};

} // namespace rocks
