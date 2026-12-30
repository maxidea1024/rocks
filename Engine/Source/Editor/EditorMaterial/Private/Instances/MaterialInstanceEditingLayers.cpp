#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/MaterialLayerEdits.h"
#include "MaterialInstanceEditing.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>

// 인스턴스의 레이어 스택 쓰기다(Docs/Design/MaterialEditor 15.8절 "인스턴스에 쓰기").
namespace rocks::editor {

namespace {

// UE에는 스택 전체를 되돌리는 자리가 없다. 되돌리기의 글을 따른다.
constexpr StringView ResetLayersTitle = "Reset Layers to Parent";

} // namespace

struct MaterialInstanceEditing::LayerWrite {
    explicit LayerWrite(Allocator& allocator) noexcept
        : stack(allocator), assets(allocator), scopes(allocator) {
    }

    // 부모와 다른 스택이다. dropsStack이면 쓰지 않고 덮은 것을 버린다.
    MaterialLayerStackView stack;
    Array<ObjectHandle> assets;
    bool dropsStack = false;
    // override를 지울 자리다. clearsAllScopes면 레이어의 override를 모두 지운다.
    Array<MaterialLayerScope> scopes;
    bool clearsAllScopes = false;
};

Result<bool> MaterialInstanceEditing::EditLayers(
    StringView title, const Delegate<Result<bool>(MaterialLayerStackView&)>& change) noexcept {
    if (AreLayersReadOnly()) {
        return Result<bool>::Failure(ErrorCode::PermissionDenied);
    }

    if (auto ready = CatchUp(); !ready) {
        return Result<bool>::Failure(ready.Error());
    }

    if (layers_.error != ErrorCode::None || !layers_.hasStack) {
        return Result<bool>::Failure(layers_.error != ErrorCode::None ? layers_.error
                                                                      : ErrorCode::NotFound);
    }

    LayerWrite write(allocator_);
    Result<void> made = CopyMaterialLayerStack(layers_.own, write.stack);
    if (!made) {
        return Result<bool>::Failure(made.Error());
    }

    auto changed = change.Execute(write.stack);
    if (!changed || !changed.Value()) {
        return changed;
    }

    if (EditsOnlyLayers()) {
        auto sent = SendLayers(write.stack, title);
        return sent ? Result<bool>::Success(true) : Result<bool>::Failure(sent.Error());
    }

    write.dropsStack = MatchesParentLayers(write.stack, layers_.parent);
    made = CollectChangedLayerScopes(layers_.own, write.stack, write.scopes);
    if (made && !write.dropsStack) {
        made = OpenMaterialLayerAssets(packages_, write.stack, write.assets);
    }

    if (!made) {
        Reject(title, made.Error());
        return Result<bool>::Failure(made.Error());
    }

    auto written = WriteLayers(write, title);
    return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
}

Result<void> MaterialInstanceEditing::ResetLayers() noexcept {
    if (auto ready = BeginEdit(); !ready) {
        return ready;
    }

    if (!layers_.isOverridden) {
        return Result<void>::Success();
    }

    LayerWrite write(allocator_);
    write.dropsStack = true;
    write.clearsAllScopes = true;
    return WriteLayers(write, ResetLayersTitle);
}

Result<void> MaterialInstanceEditing::SendLayers(const MaterialLayerStackView& stack,
                                                 StringView title) noexcept {
    Result<void> written = layerWriter_.Execute(title, stack);
    ++revision_;
    MarkPending(true);
    if (!written) {
        Reject(title, written.Error());
    }

    Flush();
    return written;
}

Result<void> MaterialInstanceEditing::WriteLayers(const LayerWrite& write,
                                                  StringView title) noexcept {
    writing_ = true;
    const Result<uint64> open = Begin(title);
    Result<void> written =
        open ? WriteLayersInside(write, title, open.Value()) : Result<void>::Failure(open.Error());
    if (open) {
        auto finished = Finish(open.Value(), written.IsOk());
        if (written && !finished) {
            written = Move(finished);
        }
    }

    writing_ = false;
    ++revision_;
    MarkPending(true);
    if (!written) {
        Reject(title, written.Error());
    }

    // 부른 쪽이 바로 스택을 읽으므로 지금 맞춘다.
    Flush();
    return written;
}

Result<void> MaterialInstanceEditing::WriteLayersInside(const LayerWrite& write, StringView title,
                                                        uint64 transaction) noexcept {
    const auto stack = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
        [this, &write](ObjectHandle instance, uint32) noexcept {
            return write.dropsStack ? ClearMaterialInstanceLayers(packages_, instance)
                                    : WriteMaterialInstanceLayers(packages_, instance, write.stack,
                                                                  write.assets.View());
        });
    if (auto edited = Edit(MaterialInstanceLayerFields(), title, transaction, stack); !edited) {
        return edited;
    }

    if (write.scopes.IsEmpty() && !write.clearsAllScopes) {
        return Result<void>::Success();
    }

    Array<StringView> fields(allocator_);
    if (auto listed = ListOverrideFields(fields); !listed) {
        return listed;
    }

    const auto overrides = Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
        [this, &write](ObjectHandle instance, uint32) noexcept {
            return write.clearsAllScopes
                       ? RemoveAllLayerParameterOverrides(packages_.Registry(), packages_.Access(),
                                                          instance)
                       : RemoveLayerParameterOverrides(packages_.Registry(), packages_.Access(),
                                                       instance, write.scopes.View());
        });
    return Edit(fields.View(), title, transaction, overrides);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
