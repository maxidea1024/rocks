#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorCatalog.h"

#include "EditorMaterialLog.h"
#include "MaterialEditorVisuals.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphVisualRegistry.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>

namespace rocks::editor {

void MaterialEditorCatalogDeleter::operator()(MaterialCookCatalog* catalog) const noexcept {
    DestroyAt(catalog);
    if (!allocator->Deallocate(catalog)) {
        platform::Fatal("The material editor catalog storage could not be released");
    }
}

MaterialEditorCatalog::MaterialEditorCatalog(Allocator& allocator,
                                             const MaterialEditorCatalogUsers& users,
                                             material::MaterialNodeLibrary& library) noexcept
    : allocator_(&allocator), users_(users), library_(&library),
      ownerThread_(platform::CurrentThreadId()), listener_(library, this, &OnNodesChanged) {
}

MaterialEditorCatalog::~MaterialEditorCatalog() noexcept {
    Release();
}

Result<void> MaterialEditorCatalog::Ensure(NamePool* names) noexcept {
    const uint64 revision = library_->Revision();
    if (catalog_ && catalog_->Nodes().Revision() == revision) {
        return Result<void>::Success();
    }

    if (catalog_ && users_.anyWindow(users_.context)) {
        // 열린 창이 옛 등록부를 구독한다. 창을 모두 닫은 뒤의 Ensure가 바꾼다.
        if (warnedRevision_ != revision) {
            warnedRevision_ = revision;
            Log::Warning(LogEditorMaterial,
                         "The registered material nodes changed while material editor windows are "
                         "open; close all of them to see the change");
        }

        return Result<void>::Success();
    }

    // catalog가 있으면 그 pool을 계속 쓴다(names는 같은 pool이다 — 공장 계약).
    NamePool* pool = names != nullptr ? names : (catalog_ ? &catalog_->Names() : nullptr);
    if (pool == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    CatalogPtr made(nullptr, MaterialEditorCatalogDeleter{allocator_});
    SharedPtr<const GraphVisualRegistry> visuals;
    if (auto built = Build(*pool, made, visuals); !built) {
        // 원인은 Build가 남겼다.
        return catalog_ ? Result<void>::Success() : Move(built);
    }

    if (catalog_) {
        if (auto closed = users_.closeSessions(users_.context, catalog_->Registry()); !closed) {
            Log::Error(LogEditorMaterial,
                       "The material graph sessions could not be closed ({Error}); the material "
                       "editor keeps the previous material nodes",
                       ErrorCodeName(closed.Error()));
            return Result<void>::Success();
        }
    }

    visuals_ = Move(visuals);
    catalog_ = Move(made);
    return Result<void>::Success();
}

void MaterialEditorCatalog::Release() noexcept {
    if (catalog_) {
        if (auto closed = users_.closeSessions(users_.context, catalog_->Registry()); !closed) {
            Log::Error(LogEditorMaterial,
                       "The material graph sessions could not be closed ({Error}); the material "
                       "node registry is kept",
                       ErrorCodeName(closed.Error()));
            // 세션이 등록부를 가리키므로 부수지 않는다(MaterialEditor 5.5절 사용 예).
            (void)catalog_.Release();
        }

        catalog_.Reset();
    }

    visuals_.Reset();
}

Result<void>
MaterialEditorCatalog::Build(NamePool& names, CatalogPtr& outCatalog,
                             SharedPtr<const GraphVisualRegistry>& outVisuals) const noexcept {
    auto nodes = library_->Current();
    if (!nodes) {
        Log::Error(LogEditorMaterial, "The registered material nodes could not be read ({Error})",
                   ErrorCodeName(nodes.Error()));
        return Result<void>::Failure(nodes.Error());
    }

    auto storage = allocator_->Allocate(sizeof(MaterialCookCatalog), alignof(MaterialCookCatalog));
    if (!storage) {
        Log::Error(LogEditorMaterial, "The material node catalog could not be allocated ({Error})",
                   ErrorCodeName(storage.Error()));
        return Result<void>::Failure(storage.Error());
    }

    CatalogPtr made(
        InitializeAt<MaterialCookCatalog>(storage.Value(), *allocator_, names, Move(nodes.Value())),
        MaterialEditorCatalogDeleter{allocator_});
    if (auto ready = made->Initialize(); !ready) {
        Log::Error(LogEditorMaterial, "The material node catalog could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return ready;
    }

    // 그래프 색 테이블은 catalog 등록부로 만든다(MaterialEditor 5.8절 ME1c2b 세부 5).
    auto visuals = MakeMaterialEditorVisuals(*allocator_, made->Registry());
    if (!visuals) {
        Log::Error(LogEditorMaterial, "The material graph colors could not be built ({Error})",
                   ErrorCodeName(visuals.Error()));
        return Result<void>::Failure(visuals.Error());
    }

    outVisuals = Move(visuals.Value());
    outCatalog = Move(made);
    return Result<void>::Success();
}

void MaterialEditorCatalog::OnNodesChanged(void* context) noexcept {
    auto& self = *static_cast<MaterialEditorCatalog*>(context);
    // 멤버는 만든 스레드만 만진다. 그 밖의 스레드에서 바뀐 등록은 다음 Ensure가 반영한다.
    if (platform::CurrentThreadId() != self.ownerThread_ || !self.catalog_ ||
        self.users_.anyWindow(self.users_.context)) {
        return;
    }

    if (auto closed = self.users_.closeSessions(self.users_.context, self.catalog_->Registry());
        !closed) {
        Log::Error(LogEditorMaterial,
                   "The material graph sessions could not be closed ({Error}); the material editor "
                   "keeps the previous material nodes until a window opens",
                   ErrorCodeName(closed.Error()));
        return;
    }

    self.catalog_.Reset();
    self.visuals_.Reset();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
