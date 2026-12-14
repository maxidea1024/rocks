#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

class AssetKindRegistry;
class EditorAssetSession;
class EditorLevelSession;
class ShellAssetBrowsing;
class ShellTryoutState;

// 레벨 편집 메뉴 문맥 객체다(Docs/Design/RocksStrata 36장 36.3절 16 — UE ULevelEditorMenuContext).
// 셸 주 툴바가 채우기 문맥(MenuFillContext::Add)에 넣고, 기능 모듈의 동적 묶음(배치 — PA3b)이
// Find<LevelEditorMenuContext>()로 찾는다. 칸은 모두 없을 수 있다(셸 밖 시험). 가리키는 것은 셸
// 수명 동안 산다.
//
// 사용 예(동적 묶음):
//   const auto* level = context.Find<LevelEditorMenuContext>();
//   if (level == nullptr || level->types == nullptr) { /* Warning 뒤 비움 */ }
struct LevelEditorMenuContext {
    static constexpr StringView MenuContextName = "LevelEditorMenuContext";

    // 셸 편집 레벨 세션이다(열린 레벨·배치 대상).
    EditorLevelSession* levels = nullptr;
    // 셸 타입 세션의 형식 등록부다(배치 목록).
    TypeRegistry* types = nullptr;
    // 호스트 설정 문맥이다(최근 배치 — 사용자 층).
    config::ConfigContext* settings = nullptr;
    // 셸 Tryout 상태다(Tryout 중 배치 꺼짐).
    const ShellTryoutState* tryout = nullptr;
    // 셸 에셋 세션이다(Outliner Asset Options의 색인 — 36장 36.3절 20).
    EditorAssetSession* assets = nullptr;
    // 셸 에셋 브라우저 연결이다(Browse to Asset(s)).
    ShellAssetBrowsing* browsing = nullptr;
    // 에셋 종류 등록부다(Edit — 종류 아이콘·열기).
    AssetKindRegistry* kinds = nullptr;
};

} // namespace rocks::editor
