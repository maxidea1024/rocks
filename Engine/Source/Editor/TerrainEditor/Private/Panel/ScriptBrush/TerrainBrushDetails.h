#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
class TerrainEditorWorldService;

namespace editor {

class InspectorClassLayouts;

} // namespace editor

// 스크립트 brush의 Inspector 배치다(Docs/Design/Terrain 18.10.3절). "Edit Layer"를 그 지형에서
// brush를 받는 layer의 목록으로 바꾸고, 고른 brush의 layer를 다시 그리는 Update 단추를 더한다.
// 단추는 편집 World 밖의 brush(prefab 원형 등)와 읽기 전용 레벨에서 꺼진다.
//
// 사용 예(모듈의 Startup과 Shutdown):
//   details_ = SharedPtr<TerrainBrushDetails>::TryMake(allocator, allocator, service).Value();
//   (void)details_->Register(inspector->ClassLayouts());
//   ...
//   details_->Unregister();
//
// 수명: service와 등록부는 Unregister까지 산다. 줄은 이 객체를 약하게 잡으므로 보기가 더 오래
// 살아도 된다. UI 스레드 전용이다.
class TerrainBrushDetails final : public EnableSharedFromThis<TerrainBrushDetails> {
public:
    TerrainBrushDetails(Allocator& allocator, TerrainEditorWorldService& service) noexcept
        : allocator_(allocator), service_(service) {
    }

    ~TerrainBrushDetails() {
        Unregister();
    }

    TerrainBrushDetails(const TerrainBrushDetails&) = delete;
    TerrainBrushDetails& operator=(const TerrainBrushDetails&) = delete;

    // 오류: InspectorClassLayouts::Register의 것. 실패하면 등록하지 않은 상태다.
    Result<void> Register(editor::InspectorClassLayouts& layouts) noexcept;
    // 등록하지 않았으면 아무 일도 없다.
    void Unregister() noexcept;

private:
    Result<void> Customize(editor::InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddUpdate(editor::InspectorLayoutBuilder& layout) noexcept;
    // brush가 있는 단을 다시 그리게 한다. 지형에 붙지 않은 brush면 아무 일도 없다.
    void Update(const ObjectRegistry& registry, ObjectHandle brush) noexcept;

    Allocator& allocator_;
    TerrainEditorWorldService& service_;
    editor::InspectorClassLayouts* layouts_ = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
