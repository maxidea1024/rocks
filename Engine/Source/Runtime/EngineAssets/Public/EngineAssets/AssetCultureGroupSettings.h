#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

// 에셋 그룹별 언어의 설정이다(Docs/Design/Localization 6.5절 "LZ11 구현 규칙" — UE
// [Internationalization.AssetGroupClasses]·[Internationalization.AssetGroupCultures]). 자막은
// 한국어로, 음성은 영어로 두는 게임이 음성 에셋 타입을 한 그룹으로 묶는다. EngineAssets 모듈의
// RegisterSettings가 등록하고 EngineAssetsSubsystem이 읽는다.
//
// 사용 예(프로젝트의 Config/Engine.json5):
//   { "AssetCultureGroups": { "groups": [ { "name": "Voice", "types": ["SoundWave"] } ] } }
// 플레이어가 고른 값(사용자 층):
//   { "AssetCultureGroups": { "cultures": { "Voice": "en" } } }
namespace rocks {

// 함께 언어를 고르는 에셋 타입의 묶음이다.
ROCKS_STRUCT()
struct AssetCultureGroup {
    ROCKS_GENERATED_BODY()

    explicit AssetCultureGroup(Allocator& allocator) noexcept : name(allocator), types(allocator) {
    }

    // 그룹 이름이다(ASCII 대소문자를 가리지 않는다). 비어 있거나 다른 그룹과 같으면 엔진 시작이
    // 실패한다.
    ROCKS_PROPERTY(Edit, Category = "Asset Group", DisplayName = "Name",
                   Help = "Name of the group, such as Voice. Upper and lower case are the same.")
    String name;
    // 에셋 클래스의 타입 도구 이름이나 TypeId 텍스트다. 정확히 그 클래스의 에셋만 맞고 파생
    // 클래스는 따로 적는다. 풀 수 없거나 두 그룹에 있으면 엔진 시작이 실패한다.
    ROCKS_PROPERTY(Edit, Category = "Asset Group", DisplayName = "Asset Types",
                   Help = "Asset classes of the group. Derived classes are not included; list them "
                          "too.")
    Array<String> types;
};

// 에셋 그룹과 그룹마다 고른 언어다.
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "AssetCultureGroups"),
             DisplayName = "Asset Culture Groups",
             Help = "Groups of asset types that can use a different culture from the text, such as "
                    "English voices with Korean subtitles.")
struct AssetCultureGroupSettings {
    ROCKS_GENERATED_BODY()

    explicit AssetCultureGroupSettings(Allocator& allocator) noexcept
        : groups(allocator), cultures(allocator) {
    }

    // 프로젝트가 정하는 그룹이다. 엔진을 시작할 때 한 번 읽는다.
    ROCKS_PROPERTY(Edit, RestartRequired, Category = "Localization", DisplayName = "Asset Groups",
                   Help = "Asset types that change culture together.")
    Array<AssetCultureGroup> groups;
    // 그룹 이름 → 언어 태그다. 없거나 비면 화면 언어를 따른다. 실행 중에 바꾸면 다음 프레임부터
    // 쓴다. 모르는 그룹과 쓸 수 없는 언어는 Warning을 남기고 그 줄만 뺀다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Localization", DisplayName = "Group Cultures",
                   Help = "Culture of each group by group name. A group that is not listed follows "
                          "the text culture.")
    OrderedMap<String, String> cultures;
};

} // namespace rocks
