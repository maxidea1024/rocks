#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../MaterialDependencies.h"
#include "../NodePreviews/MaterialNodeDrawing.h"
#include "../NodePreviews/MaterialNodeTextures.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorMaterial/MaterialBakery.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class MaterialCookCatalog;
struct MaterialCookGatherContext;

} // namespace rocks

namespace rocks::ui {

class MaterialBrush;
class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

class AppliedAssetReader;
class MaterialNodePreviewBundles;

// 노드 그림과 같은 길로 머티리얼을 굽는다: 결과 노드의 핀에 이은 값을 UI 머티리얼로 번역하고, 개발
// 묶음 표로 셰이더를 컴파일하고, UiRenderer::RequestMaterialValues로 선형 색을 읽는다.
//
// 수명: Args가 가리키는 것은 Stop까지 산다. 스레드: UI 스레드 전용이다.
class MaterialNodeBakery final : public MaterialBakery {
public:
    struct Args {
        EditorPackageSet& packages;
        const MaterialCookCatalog& catalog;
        material::MaterialTranslationTarget target{};
        // 셰이더를 만들 형식이다(부르는 동안만 빌린다).
        StringView formatId;
        ui::UiRenderer& renderer;
        MaterialNodePreviewBundles& bundles;
        SharedPtr<MaterialNodeTextureAccess> textures;
        // 다른 창이 적용하지 않은 에셋을 적용한 판으로 읽는다(없으면 열린 판).
        AppliedAssetReader* applied = nullptr;
    };

    MaterialNodeBakery(Allocator& allocator, Args&& args) noexcept;
    ~MaterialNodeBakery() noexcept override;

    MaterialNodeBakery(const MaterialNodeBakery&) = delete;
    MaterialNodeBakery& operator=(const MaterialNodeBakery&) = delete;

    // 부르기 전에는 Bake가 NotFound다. 오류: 할당 실패.
    Result<void> Initialize() noexcept;

    Result<void> Bake(const MaterialBakeRequest& request,
                      Array<LinearColor>& out) noexcept override;

    StringView Problem() const noexcept override {
        return problem_.View();
    }

    void Update() noexcept override;
    bool NeedsFrames() const noexcept override;

    uint64 Revision() const noexcept override {
        return revision_;
    }

    void Stop() noexcept override;

    // 쥐고 있는 그림의 수다(시험).
    usize EntryCount() const noexcept {
        return entries_.Size();
    }

private:
    enum class Stage : uint8 {
        // 번역해야 한다.
        New,
        // 셰이더나 텍스처를 기다린다.
        Preparing,
        // GPU가 그리는 중이다.
        Reading,
        Done,
        Failed
    };

    struct Entry {
        explicit Entry(Allocator& allocator, const AppliedAssetReader* applied) noexcept
            : attribute(allocator), colors(allocator), problem(allocator),
              dependencies(allocator, applied) {
        }

        bool Is(const MaterialBakeRequest& request) const noexcept;

        AssetId asset{};
        String attribute;
        uint32 output = 0;
        uint32 width = 0;
        uint32 height = 0;
        Stage stage = Stage::New;
        UniquePtr<MaterialNodeDrawing> drawing;
        SharedPtr<ui::MaterialBrush> brush;
        uint64 request = 0;
        // 렌더러가 새 셰이더로 바꾸기를 기다리며 다시 부탁한 횟수다.
        uint32 attempts = 0;
        Array<LinearColor> colors;
        // 구울 수 없는 까닭이다. 비었으면 error가 까닭이다.
        String problem;
        ErrorCode error = ErrorCode::None;
        MaterialDependencies dependencies;
        // 마지막으로 물은 Update의 번호다.
        uint64 used = 0;
    };

    Entry* Find(const MaterialBakeRequest& request) noexcept;
    Result<Entry*> Add(const MaterialBakeRequest& request) noexcept;
    // 오래 묻지 않은 것을 놓는다.
    void DropUnused() noexcept;
    // 번역하고 셰이더를 맡긴다. 구울 수 없는 까닭은 problem이다.
    Result<void> Translate(Entry& entry) noexcept;
    // read의 에셋을 연 패키지는 부르는 쪽이 닫는다.
    Result<void> TranslateOpened(Entry& entry, Array<AssetId>& read) noexcept;
    Result<void> TranslateObject(Entry& entry, const MaterialCookGatherContext& gather,
                                 ObjectHandle object, Guid function, Array<AssetId>& read) noexcept;
    // 한 단계 나아간다. 끝났으면 참이다.
    bool Advance(Entry& entry) noexcept;
    bool Collect(Entry& entry) noexcept;
    void Fail(Entry& entry, ErrorCode error) noexcept;
    void FailWith(Entry& entry, StringView problem) noexcept;
    void ReleaseWork(Entry& entry) noexcept;

    Allocator& allocator_;
    Args args_;
    String formatId_;
    MaterialNodeTextures textures_;
    // 돌려준 자리가 바뀌지 않게 따로 할당한다.
    Array<UniquePtr<Entry>> entries_;
    String problem_;
    uint64 revision_ = 1;
    uint64 updates_ = 0;
    bool started_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
