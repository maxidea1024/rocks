#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class FoliageEditorWorldService;

namespace editor {

class EditorNotifications;
class InspectorClassLayouts;
class InspectorLayoutBuilder;

} // namespace editor

// 식생 타입의 묶음을 UE의 차례로 놓고, 패널이 상자로 대신하는 Reapply 묶음을 숨긴다. 패널과 에셋
// 창이 함께 쓴다.
Result<void> SortFoliageTypeCategories(editor::InspectorLayoutBuilder& layout) noexcept;

// 식생 타입 클래스의 세부 정보 배치다(Docs/Design/Foliage 11.12절 FL3a7b). 에셋 창에서는 다시
// 적용하는 값을 숨긴다. 패널의 FoliageType 배치는 FoliageTypeDetailsLayout이 대신한다. 액터 타입의
// `Foliage Meshes` 줄은 패널에도 있다.
//
// 사용 예(모듈 Startup과 Shutdown):
//   ROCKS_RETURN_IF_ERROR(layouts_.Register(inspector->ClassLayouts(), service_, notifications));
//   ...
//   layouts_.Release();
//
// 수명: 준 것보다 먼저 Release하거나 부순다. UI 스레드 전용이다.
class FoliageTypeLayouts {
public:
    static constexpr StringView Owner = "FoliageEditor";
    static constexpr StringView PiecesCategory = "Actor";
    static constexpr StringView PiecesRowTag = "FoliageMeshes";

    FoliageTypeLayouts() noexcept = default;
    ~FoliageTypeLayouts() noexcept;

    FoliageTypeLayouts(const FoliageTypeLayouts&) = delete;
    FoliageTypeLayouts& operator=(const FoliageTypeLayouts&) = delete;

    // 오류: 두 번 AlreadyExists, InspectorClassLayouts::Register의 오류. 실패하면 아무것도 남지
    // 않는다.
    Result<void> Register(editor::InspectorClassLayouts& layouts,
                          FoliageEditorWorldService& service,
                          editor::EditorNotifications& notifications) noexcept;
    // 두 번 불러도 된다.
    void Release() noexcept;

private:
    Result<void> LayoutActorType(editor::InspectorLayoutBuilder& layout) noexcept;

    // 등록한 동안만 있다.
    editor::InspectorClassLayouts* layouts_ = nullptr;
    FoliageEditorWorldService* service_ = nullptr;
    editor::EditorNotifications* notifications_ = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
