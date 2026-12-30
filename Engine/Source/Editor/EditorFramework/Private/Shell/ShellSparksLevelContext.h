#pragma once

namespace rocks {
class TypeRegistry;
} // namespace rocks

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

namespace rocks::tags {
class TagDictionary;
} // namespace rocks::tags

namespace rocks::editor {

// 레벨·prefab 사본(복제·새 레벨·Tryout 인코딩·prefab 펼치기)의 임시 Registry에 Sparks 클래스를 묶는
// binder 재료다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절). ShellSparksEditScripts가 binder를
// 만들어 types에 건다.
//
// - types: 임시 Registry가 쓰는 TypeRegistry(셸은 ShellAssets::Types()). null이면 binder를 만들지
//   않는다.
// - tags·settings: 태그·CVar 리터럴 링크 문맥(셸 태그 사전·셸 설정 문맥, 없으면 null — 그 리터럴을
//   쓰는 모듈의 링크가 거부된다).
//
// 수명: 가리키는 것은 받는 ShellSparksEditScripts보다 오래 산다.
struct ShellSparksLevelContext {
    TypeRegistry* types = nullptr;
    const tags::TagDictionary* tags = nullptr;
    config::ConfigContext* settings = nullptr;
};

} // namespace rocks::editor
