#pragma once

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::tags {

class TagDictionary;

} // namespace rocks::tags

namespace rocks::editor {

// 기능 모듈이 자기 Engine을 만들 때 셸과 나누는 것이다(Docs/Design/AudioSystem 3.60.5절 —
// 사운드 미리듣기). 셸이 실행 때 걸고 Detach가 비운다. 그것을 쓰는 Engine은 프레임 확장의
// detach에서 끝낸다.
//
// - settings: 셸 설정 문맥이다(EngineConfig::settings). 없을 수 있다.
// - tags: 셸 태그 사전이다(EngineConfig::sharedTags). C++ 태그 선언은 사전 하나에만 결합하므로
//   셸이 도는 동안 다른 Engine은 이것을 빌려야 한다. 사전 빌드에 실패한 셸에서는 null이다.
struct ShellEngineContext {
    config::ConfigContext* settings = nullptr;
    const tags::TagDictionary* tags = nullptr;
};

} // namespace rocks::editor
