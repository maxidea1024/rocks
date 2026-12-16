#pragma once

namespace rocks {
class AssetTypeHookTable;
class TypeRegistry;
} // namespace rocks

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

namespace rocks::tags {
class TagDictionary;
} // namespace rocks::tags

namespace rocks::editor {

// 레벨 사본(LP7 복제·새 레벨·Tryout 인코딩)의 임시 Registry에 Sparks 클래스를 묶는 binder 재료다
// (Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 c-D2). ShellSparksEditScripts가 binder를
// 만들어 hooks에 LevelAsset 확장으로 건다.
//
// - hooks: binder를 거는 hook 표(셸은 ShellAssets::Hooks()). null이면 binder를 만들지 않는다.
// - types: 임시 Registry가 쓰는 TypeRegistry(셸은 ShellAssets::Types()). null이면 binder 없음.
// - tags·settings: 태그·CVar 리터럴 링크 문맥(셸 태그 사전·셸 설정 문맥, 없으면 null — 그 리터럴을
//   쓰는 모듈의 링크가 거부된다).
//
// 수명: 가리키는 것은 받는 ShellSparksEditScripts보다 오래 산다.
struct ShellSparksLevelContext {
    AssetTypeHookTable* hooks = nullptr;
    TypeRegistry* types = nullptr;
    const tags::TagDictionary* tags = nullptr;
    config::ConfigContext* settings = nullptr;
};

} // namespace rocks::editor
