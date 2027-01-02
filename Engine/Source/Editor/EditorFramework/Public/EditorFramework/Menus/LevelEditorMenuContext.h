#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class EditorAssetSession;
class EditorLevelSession;
class EditorNotifications;
class ShellAssetBrowsing;
class ShellTryoutState;
class SourceCodeAccess;
class SparksProject;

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
    // 연 프로젝트의 Sparks 원문과 저장 컴파일이다(레벨 스크립트 열기 — Docs/Design/LevelScript
    // 11.10절).
    SparksProject* sparks = nullptr;
    // 셸 원천 열기 서비스다(레벨 스크립트 열기).
    SourceCodeAccess* sourceCode = nullptr;
    // 셸 알림 서비스다(레벨 스크립트를 기다리는 알림).
    EditorNotifications* notifications = nullptr;
    // 대화상자를 띄울 창의 요소다(셸 주 창의 내용).
    const ui::Element* window = nullptr;
    // 대화상자의 글자를 만드는 셰이퍼다.
    SharedPtr<ui::TextShaper> shaper{};
    // 배치 메뉴가 Actor를 놓을 월드 자리(cm)다. viewport 메뉴는 누른 자리다. 비면 지금 viewport의
    // 카메라 앞이다.
    Optional<Vec3d> location{};
};

} // namespace rocks::editor
