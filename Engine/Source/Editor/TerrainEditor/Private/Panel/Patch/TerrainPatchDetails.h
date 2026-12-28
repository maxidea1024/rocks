#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/ObjectHandle.h>

#include "TerrainPatchAction.h"

namespace rocks {

class Allocator;
class ObjectRegistry;
class TerrainEditorWorldService;

namespace editor {

class EditorNotifications;
class InspectorClassLayouts;

} // namespace editor

// 지형 패치의 Inspector 배치다(Docs/Design/Terrain 15.11절). 모든 패치의 "Edit Layer"를 그 지형의
// 패치 layer 목록으로 바꾸고, 텍스처 패치에는 단추 셋을 더한다(UE의 CallInEditor 함수):
// Reinitialize Height, Reinitialize Weights, Snap To Terrain. 단추는 고른 패치 모두에 undo 하나로
// 하고, 하지 못한 까닭을 알림으로 보인다. 편집 World 밖의 패치(prefab 원형 등)와 읽기 전용
// 레벨에서는 꺼진다.
//
// 사용 예(모듈의 Startup과 Shutdown):
//   details_ = SharedPtr<TerrainPatchDetails>::TryMake(allocator, allocator, service,
//                                                      shell->Notifications()).Value();
//   (void)details_->Register(inspector->ClassLayouts());
//   ...
//   details_->Unregister();
//
// 수명: service, notifications, 등록부는 Unregister까지 산다. 줄은 이 객체를 약하게 잡으므로 보기가
// 더 오래 살아도 된다. UI 스레드 전용이다.
class TerrainPatchDetails final : public EnableSharedFromThis<TerrainPatchDetails> {
public:
    TerrainPatchDetails(Allocator& allocator, TerrainEditorWorldService& service,
                        editor::EditorNotifications& notifications) noexcept
        : allocator_(allocator), service_(service), notifications_(notifications) {
    }

    ~TerrainPatchDetails() {
        Unregister();
    }

    TerrainPatchDetails(const TerrainPatchDetails&) = delete;
    TerrainPatchDetails& operator=(const TerrainPatchDetails&) = delete;

    // 패치 클래스들의 배치를 layouts에 등록한다. 오류: InspectorClassLayouts::Register의 것.
    // 실패하면 아무것도 등록하지 않은 상태다.
    Result<void> Register(editor::InspectorClassLayouts& layouts) noexcept;
    // 등록하지 않았으면 아무 일도 없다.
    void Unregister() noexcept;

private:
    using Patches = SharedPtr<Array<ObjectHandle>>;

    Result<void> AddLayerChoices(editor::InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddButtons(editor::InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddButton(editor::InspectorLayoutBuilder& layout, const Patches& patches,
                           StringView category, StringView tag, TerrainPatchAction action) noexcept;
    // registry가 열린 편집 World의 것인지다.
    bool IsOpen(const ObjectRegistry& registry) const noexcept;
    void Press(const ObjectRegistry& registry, TerrainPatchAction action,
               Span<const ObjectHandle> patches) noexcept;

    Allocator& allocator_;
    TerrainEditorWorldService& service_;
    editor::EditorNotifications& notifications_;
    editor::InspectorClassLayouts* layouts_ = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
