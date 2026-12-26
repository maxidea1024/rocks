#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks {

class Allocator;
class TerrainEditorWorldService;
class TerrainProxySelection;

namespace editor {

class InspectorClassLayouts;

} // namespace editor

// 지형 Actor(Terrain과 TerrainRegion)의 Inspector 배치다(Docs/Design/Terrain 9.8.5절 — UE
// FLandscapeProxyUIDetails). region의 상속 속성에 안내를, 덮어쓰기 가능 속성에 체크 상자를 달고,
// 고른 것이 모두 한 지형의 것이면 "Information" 줄을 보인다. "Polyte" 범주에는 메시 묶음의 상태를
// 보인다(16.7절). 스트리밍이 꺼진 레벨에서는 "New
// Regions Spatially Loaded"를 숨긴다. 편집 World 밖의 객체(prefab 원형 등)는 보통 속성 그대로다.
//
// 사용 예(모듈의 Startup과 Shutdown):
//   details_ = SharedPtr<TerrainProxyDetails>::TryMake(allocator, allocator, service).Value();
//   (void)details_->Register(inspector->ClassLayouts());
//   ...
//   details_->Unregister();
//
// 수명: service와 등록부는 Unregister까지 산다. 줄은 이 객체를 약하게 잡으므로 보기가 더 오래
// 살아도 된다. UI 스레드 전용이다.
class TerrainProxyDetails final : public EnableSharedFromThis<TerrainProxyDetails> {
public:
    TerrainProxyDetails(Allocator& allocator, TerrainEditorWorldService& service) noexcept
        : allocator_(allocator), service_(service) {
    }

    ~TerrainProxyDetails() {
        Unregister();
    }

    TerrainProxyDetails(const TerrainProxyDetails&) = delete;
    TerrainProxyDetails& operator=(const TerrainProxyDetails&) = delete;

    // TerrainProxy와 그 파생의 배치를 layouts에 등록한다. 오류: InspectorClassLayouts::Register의
    // 것. 실패하면 등록하지 않은 상태다.
    Result<void> Register(editor::InspectorClassLayouts& layouts) noexcept;
    // 등록하지 않았으면 아무 일도 없다.
    void Unregister() noexcept;

    TerrainEditorWorldService& Service() const noexcept {
        return service_;
    }

private:
    using Selection = SharedPtr<TerrainProxySelection>;

    Result<void> Customize(editor::InspectorLayoutBuilder& layout) noexcept;
    static Result<void> AddOverrides(editor::InspectorLayoutBuilder& layout,
                                     const Selection& selection) noexcept;
    static Result<void> AddInformation(editor::InspectorLayoutBuilder& layout,
                                       const Selection& selection) noexcept;
    static Result<void> AddPolyteStatus(editor::InspectorLayoutBuilder& layout,
                                        const Selection& selection) noexcept;

    Allocator& allocator_;
    TerrainEditorWorldService& service_;
    editor::InspectorClassLayouts* layouts_ = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
