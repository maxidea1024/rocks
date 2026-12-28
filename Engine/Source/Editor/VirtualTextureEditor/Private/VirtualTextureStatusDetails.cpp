// 상태 행의 Inspector 배치(Docs/Design/VirtualTexture 9.1.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ComponentMeasure.h"
#include "VirtualTextureEditorAllocator.h"
#include "VirtualTextureStatusDetails.h"
#include "VirtualTextureStatusRow.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.generated.h>

namespace rocks::editor {

namespace {

constexpr StringView StatusDetailsOwner("VirtualTextureEditorStatus");

} // namespace

VirtualTextureStatusDetails::VirtualTextureStatusDetails(
    EditorWorldServices& services, VirtualTextureStatusQueries&& queries) noexcept
    : services_(services), queries_(Move(queries)), rows_(VirtualTextureEditorAllocator()) {
}

VirtualTextureStatusDetails::~VirtualTextureStatusDetails() {
    Unregister();
}

Result<void> VirtualTextureStatusDetails::Register(InspectorClassLayouts& layouts) noexcept {
    Unregister();
    layouts_ = &layouts;
    auto added = Result<void>::Success();
    for (const TypeId type :
         {GeneratedType<VirtualTextureVolumeComponent>::Id(),
          GeneratedType<PrimitiveComponent>::Id(), GeneratedType<TerrainProxy>::Id()}) {
        if (added) {
            added = layouts.Register(
                type, StatusDetailsOwner,
                InspectorClassLayoutCall::CreateRaw(this, &VirtualTextureStatusDetails::Layout));
        }
    }

    if (!added) {
        Unregister();
    }

    return added;
}

void VirtualTextureStatusDetails::Unregister() noexcept {
    if (layouts_ != nullptr) {
        (void)layouts_->UnregisterOwner(StatusDetailsOwner);
        layouts_ = nullptr;
    }

    rows_.Clear();
    isSearching_ = false;
}

bool VirtualTextureStatusDetails::IsOpen(const ObjectRegistry& registry) const noexcept {
    World* const world = services_.OpenWorld();
    return world != nullptr && &world->Objects() == &registry;
}

Result<void> VirtualTextureStatusDetails::Layout(InspectorLayoutBuilder& layout) noexcept {
    if (layout.Targets().IsEmpty() || !IsOpen(layout.Registry())) {
        return Result<void>::Success();
    }

    auto row = SharedPtr<VirtualTextureStatusRow>::TryMake(VirtualTextureEditorAllocator(), layout,
                                                           WeakFromThis());
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    for (usize index = rows_.Size(); index-- > 0;) {
        if (!rows_[index].Lock()) {
            (void)rows_.TryRemoveAtSwap(index);
        }
    }

    auto added = row.Value()->Add(layout);
    return added ? rows_.TryPushBack(WeakPtr<VirtualTextureStatusRow>(row.Value())) : Move(added);
}

void VirtualTextureStatusDetails::Tick() noexcept {
    ++ticks_;
    const bool isDue = ticks_ >= TicksPerRefresh;
    if (!isDue && !isSearching_) {
        return;
    }

    ticks_ = isDue ? 0 : ticks_;
    // 행이 보기를 다시 짓게 하면 그 안에서 새 행이 생긴다. 번호로 돌고, 새 행은 다음에 본다.
    isSearching_ = false;
    const usize count = rows_.Size();
    for (usize index = 0; index < count && index < rows_.Size(); ++index) {
        const SharedPtr<VirtualTextureStatusRow> row = rows_[index].Lock();
        if (row && (isDue || row->IsSearching())) {
            row->Refresh();
        }
    }
}

Result<bool> VirtualTextureStatusDetails::Collect(const ObjectRegistry& registry,
                                                  Span<const ObjectHandle> targets,
                                                  Array<VirtualTextureStatusIssue>& out) noexcept {
    if (layouts_ == nullptr) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    EditorPackageSet* const packages = services_.AssetPackages();
    if (packages == nullptr || !IsOpen(registry)) {
        return Result<bool>::Success(true);
    }

    VirtualTextureStatus status(*services_.OpenWorld(), *packages, painters_, queries_);
    if (auto begun = status.Begin(); !begun) {
        return Result<bool>::Failure(begun.Error());
    }

    Array<VirtualTextureStatusIssue> found(VirtualTextureEditorAllocator());
    for (const ObjectHandle target : targets) {
        found.Clear();
        if (auto checked = status.Check(target, found); !checked) {
            // 창이 곧 그 객체를 놓는다.
            if (IsGoneObject(checked.Error())) {
                continue;
            }

            return Result<bool>::Failure(checked.Error());
        }

        for (const VirtualTextureStatusIssue& issue : found) {
            if (out.Contains(issue)) {
                continue;
            }

            if (auto pushed = out.TryPushBack(issue); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }
    }

    isSearching_ = isSearching_ || status.IsSearching();
    return Result<bool>::Success(!status.IsSearching());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
