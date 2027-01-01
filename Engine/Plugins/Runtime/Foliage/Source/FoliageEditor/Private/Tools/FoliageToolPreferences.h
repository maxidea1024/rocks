#pragma once

#include "FoliagePaletteLook.h"
#include "FoliageToolValues.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <FoliageEditor/FoliageEditorControlType.h>
#include <Object/AssetId.h>

namespace rocks {

struct FoliageEditorUserSettings;

namespace config {

class ConfigContext;

} // namespace config

namespace platform {

class FileSystem;

} // namespace platform

// 식생 도구 값의 사용자 층 태그다(ReplaceLayerText).
inline constexpr StringView FoliageToolPreferencesTag = "foliage-tools";

// 사용자 층에 저장하는 식생 도구 값(FoliageEditorUserSettings)을 읽고 쓴다(Docs/Design/Foliage
// 11.8절). 설정 문맥이 없으면(시험) 기본값이고 저장하지 않는다. 셸 UI 스레드 전용이다.
//
// 사용 예:
//   FoliageToolPreferences preferences(services.settings, platform::PhysicalFileSystem());
//   FoliageToolValues values = preferences.Load();
//   ...
//   (void)preferences.Save(values, look, types.TurnedOff()); // 저장된 것과 같으면 쓰지 않는다
//
// 수명: config와 files를 빌린다. config는 null일 수 있다.
class FoliageToolPreferences {
public:
    FoliageToolPreferences(config::ConfigContext* config, platform::FileSystem& files) noexcept;

    // 저장된 값이다. 범위 밖 값은 자른다.
    FoliageToolValues Load() noexcept;

    // 저장된 팔레트의 보기다. 범위 밖 값은 자른다.
    FoliagePaletteLook Look() const noexcept;

    // 저장된 꺼 둔 타입을 out 뒤에 붙인다. 읽을 수 없는 글은 지나간다. 오류: 할당 실패.
    Result<void> AppendTurnedOff(Array<AssetId>& out) const noexcept;

    // values가 Load와 다르거나 look이나 turnedOff가 저장된 것과 다르면 사용자 층에 쓰고 저장한다.
    // 사용자 층 폴더가 없으면(프로젝트 없음) 메모리에만 두고 Info를 한 번 남긴다. 오류(Error 로그):
    // 층 입력 거부, 저장 실패, 할당 실패.
    Result<void> Save(const FoliageToolValues& values, const FoliagePaletteLook& look,
                      Span<const AssetId> turnedOff) noexcept;

    // 아래는 설정 화면에서 바꾸면 바로 따른다.

    FoliageEditorControlType ControlType() const noexcept;
    // 0–1이다.
    float BrushOpacity() const noexcept;

    // 새 칸의 크기(cm)다(프로젝트 설정 FoliageSettings::gridSize).
    int32 GridSize() const noexcept;

private:
    const FoliageEditorUserSettings* UserSettings() const noexcept;

    config::ConfigContext* config_;
    platform::FileSystem& files_;
    FoliageToolValues loaded_;
    bool isUnsavedNoted_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
