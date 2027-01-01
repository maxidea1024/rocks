#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <World/Primitives/BoxComponent.h>

namespace rocks {

// 식생 볼륨(FoliageVolume, FoliageBlockingVolume)의 상자다(Docs/Design/Foliage 13.5절). 볼륨의 선언
// root로만 쓴다. 충돌이 없고 내비게이션에 들지 않는다. 볼륨이 편집기 전용이라 쿠킹한 레벨에는 없다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(HiddenInPicker)
class ROCKS_FOLIAGE_API FoliageVolumeBox final : public BoxComponent {
    ROCKS_GENERATED_BODY()

public:
    // 새 볼륨의 반 크기(cm)다.
    static constexpr double DefaultHalfExtent = 100.0;

    explicit FoliageVolumeBox(Allocator& allocator) noexcept : BoxComponent(allocator) {
    }

    // 볼륨의 기본값을 넣는다. 볼륨의 InitSubobjectDefaults가 부른다. 오류: 할당 실패.
    Result<void> InitDefaults() noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 고르면 tileSize(cm)의 타일 경계를 보이게 한다(13.9절). 0이면 보이지 않는다. 저장하지 않는다.
    // 편집기가 볼륨의 showDebugTiles와 spawner를 보고 부른다. 상자는 에셋을 읽지 않는다.
    void ShowTiles(float tileSize) noexcept {
        shownTileSize_ = tileSize;
    }

    float ShownTileSize() const noexcept {
        return shownTileSize_;
    }

    bool HasEditorSelectionLines() const noexcept override {
        return true;
    }

    // 상자가 닿는 타일의 경계를 상자의 가운데 높이에 노란 선으로 넣는다. 타일이 MaxShownTiles를
    // 넘으면 바깥 테두리만 넣는다.
    void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept override;

    static constexpr double MaxShownTiles = 1024.0;
#endif

private:
    // 고르면 보일 타일의 크기다(cm). 편집기 데이터가 있을 때만 쓴다.
    ROCKS_NATIVE() float shownTileSize_ = 0.0f;
};

} // namespace rocks
