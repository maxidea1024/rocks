#pragma once

#include <AssetDatabase/AssetMount.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 플러그인 콘텐츠 마운트 하나를 `ProjectLayout::SetPlugins`에 알리는 값이다
// (Docs/Design/AssetSystem 4.8절 1). 문자열은 부르는 동안만 빌린다. 디스크에서 모으는 일은
// `ProjectPluginMounts`가 한다.
struct PluginMountDesc {
    // 플러그인 이름("Fishing" — 앞 '/' 없음)이다. 마운트는 "/Fishing"이다.
    StringView name;
    // 플러그인 폴더의 절대 경로다(구분자 '/', 끝 구분자 없음). 콘텐츠는 그 아래 `Content`다.
    StringView directory;
    AssetMountOwner owner = AssetMountOwner::Project;
    // 게임 기능 플러그인인지다(기술자의 `gameFeature`). `/Game`은 게임 기능을 참조하지 않는다.
    bool gameFeature = false;
    // 기술자의 `plugins`에 직접 적은 플러그인 이름이다(참조 방향 — 4.8절 5).
    Span<const StringView> dependencies{};
};

} // namespace rocks
