#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class FoliageEditorWorldService;
struct FoliageVolumeLink;

namespace editor {

class InspectorClassLayouts;
class InspectorLayoutBuilder;

} // namespace editor

// 식생 볼륨(FoliageVolume)의 세부 정보다(Docs/Design/Foliage 13.9절). 맨 위의 Procedural Foliage
// 범주에 Resimulate와 Clear 단추를 둔다. 여럿을 골랐으면 되는 볼륨만 하고, 하나도 안 되면 단추를
// 끄고 까닭을 툴팁에 적는다.
//
// 사용 예(모듈 Startup과 Shutdown):
//   ROCKS_RETURN_IF_ERROR(volumeLayout_.Register(inspector->ClassLayouts(), service_));
//   ...
//   volumeLayout_.Release();
//
// 수명: 준 것보다 먼저 Release하거나 부순다. 이미 지은 줄은 그 뒤 꺼진다. UI 스레드 전용이다.
class FoliageVolumeLayout {
public:
    static constexpr StringView Owner = "FoliageEditor.Volumes";
    static constexpr StringView Category = "Procedural Foliage";
    static constexpr StringView RowTag = "FoliageSimulation";

    FoliageVolumeLayout() noexcept = default;
    ~FoliageVolumeLayout() noexcept;

    FoliageVolumeLayout(const FoliageVolumeLayout&) = delete;
    FoliageVolumeLayout& operator=(const FoliageVolumeLayout&) = delete;

    // 오류: 두 번 AlreadyExists, 할당 실패, InspectorClassLayouts::Register의 오류. 실패하면
    // 아무것도 남지 않는다.
    Result<void> Register(editor::InspectorClassLayouts& layouts,
                          FoliageEditorWorldService& service) noexcept;
    // 두 번 불러도 된다.
    void Release() noexcept;

private:
    Result<void> Layout(editor::InspectorLayoutBuilder& layout) noexcept;

    // 등록한 동안만 있다.
    editor::InspectorClassLayouts* layouts_ = nullptr;
    // 지은 줄이 나눠 쥔다.
    SharedPtr<FoliageVolumeLink> link_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
