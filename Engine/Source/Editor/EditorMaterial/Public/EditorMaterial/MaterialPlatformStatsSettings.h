#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Platform Stats가 머티리얼의 파생 인스턴스를 다루는 방법이다(UE EMaterialStatsDerivedMIOption).
ROCKS_ENUM()
enum class MaterialDerivedInstanceStats : uint8 {
    Ignore = 0,
    // 번역하고 셰이더를 컴파일해 오류만 알린다.
    Compile = 1,
    // 인스턴스마다 열을 더한다.
    Show = 2
};

// Platform Stats 탭에서 고른 셰이더 형식과 품질이다(Docs/Design/MaterialEditor 14.6절 MED99 — UE
// UMaterialStatsOptions). 사용자 층에 저장하고 설정 화면에는 나오지 않는다(Edit 아님). 탭의
// Settings 메뉴에서 바꾸고 MaterialPlatformChoice가 읽고 쓴다. EditorMaterial 모듈이 등록한다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "MaterialPlatformStats"),
             DisplayName = "Material Platform Stats",
             Help = "The platforms and qualities of the Platform Stats tab.")
struct MaterialPlatformStatsSettings {
    ROCKS_GENERATED_BODY()

    explicit MaterialPlatformStatsSettings(Allocator& allocator) noexcept
        : shownFormats(allocator), hiddenFormats(allocator) {
    }

    // 처음에는 숨는데 켠 형식의 id다("VULKAN_SM5"). 처음에 보이는 형식은 렌더러에 따라 다르므로
    // 다르게 고른 것만 적는다. 이 컴퓨터에서 만들 수 없는 형식의 이름도 남는다.
    ROCKS_PROPERTY(UserConfig) Array<String> shownFormats;
    // 처음에 보이는데 끈 형식의 id다.
    ROCKS_PROPERTY(UserConfig) Array<String> hiddenFormats;
    ROCKS_PROPERTY(UserConfig) bool lowQuality = false;
    ROCKS_PROPERTY(UserConfig) bool mediumQuality = false;
    ROCKS_PROPERTY(UserConfig) bool highQuality = true;
    ROCKS_PROPERTY(UserConfig) bool epicQuality = false;
    ROCKS_PROPERTY(UserConfig)
    MaterialDerivedInstanceStats derivedInstances = MaterialDerivedInstanceStats::Ignore;
};

} // namespace rocks::editor
