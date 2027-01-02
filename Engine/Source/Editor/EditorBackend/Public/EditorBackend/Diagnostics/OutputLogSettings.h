#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Output Log 줄 앞에 붙이는 시각이다(UE ELogTimes).
ROCKS_ENUM()
enum class OutputLogTimestampMode : uint8 {
    None,
    Utc,
    // 에디터를 시작한 때부터 지난 초다.
    SinceStart,
    Local
};

// Output Log가 수준마다 보이는 것이다(UE ELogLevelFilter).
ROCKS_ENUM()
enum class OutputLogFilterMode : uint8 {
    // 켠 분류만 보인다.
    Filtered,
    All,
    None
};

// Output Log 창의 사용자 설정이다(Docs/Design/RocksStrata 21.8절 — UE UOutputLogSettings). Editor
// branch의 설정 struct이고 사용자 층에 저장된다. 설정 화면에는 나오지 않고 창의 Settings 메뉴와
// Filters 메뉴가 바꾼다. EditorFramework 모듈이 등록한다.
//
// 사용 예:
//   const auto* log = static_cast<const OutputLogSettings*>(
//       config.FindSettings(GeneratedType<OutputLogSettings>::Id()));
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "OutputLog"), DisplayName = "Output Log",
             Help = "What the Output Log shows.")
struct OutputLogSettings {
    ROCKS_GENERATED_BODY()

    explicit OutputLogSettings(Allocator& allocator) noexcept : hiddenCategories(allocator) {
    }

    ROCKS_PROPERTY(UserConfig) OutputLogTimestampMode timestamps = OutputLogTimestampMode::None;
    // Tryout을 시작할 때 Output Log를 비운다.
    ROCKS_PROPERTY(UserConfig) bool clearOnTryout = false;
    ROCKS_PROPERTY(UserConfig) OutputLogFilterMode messages = OutputLogFilterMode::Filtered;
    ROCKS_PROPERTY(UserConfig) OutputLogFilterMode warnings = OutputLogFilterMode::Filtered;
    ROCKS_PROPERTY(UserConfig) OutputLogFilterMode errors = OutputLogFilterMode::Filtered;
    // 꺼 둔 분류의 이름이다. 아직 로그를 남기지 않은 분류도 남는다.
    ROCKS_PROPERTY(UserConfig) Array<String> hiddenCategories;
};

} // namespace rocks::editor
