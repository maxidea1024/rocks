#include "SandboxInventory.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <InputActions/InputContext.generated.h>
#include <Object/ObjectRegistry.h>
#include <UiInventorySample/InventorySampleNames.h>
#include <UiInventorySample/InventoryViewModel.generated.h>
#include <UiScreens/ScreenStackWidget.generated.h>
#include <UiWidget/Core/AssetManagerWidgetAssetSource.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>
#include <UiWidget/Core/WidgetTemplate.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>

namespace sandbox {

namespace {

inline constexpr LogCategory LogSandboxInventory{"Sandbox.Inventory"};

// 입력 context 동기 로드 위치 이름이다(AssetManager::LoadBlocking site).
constexpr const char SandboxInventoryContextLoadSite[] = "Sandbox inventory input context";
// 화면 객체 이름이다(HUD 화면 스택 아래).
constexpr StringView SandboxInventoryScreenName = "Inventory";

} // namespace

SandboxInventory::SandboxInventory(Allocator& allocator) noexcept : allocator_(allocator) {
}

SandboxInventory::~SandboxInventory() noexcept = default;

Result<bool> SandboxInventory::Prepare(AssetManager& manager, bool required) noexcept {
    auto screen = manager.FindByPath(SandboxInventoryScreenPath);
    auto open = manager.FindByPath(SandboxInventoryOpenActionPath);
    if (!screen || !open) {
        const StringView missing =
            !screen ? SandboxInventoryScreenPath : SandboxInventoryOpenActionPath;
        if (!required) {
            Log::Info(LogSandboxInventory,
                      "The sample inventory is not offered: the cook has no {Path}", missing);
            return Result<bool>::Success(false);
        }

        Log::Error(LogSandboxInventory,
                   "--inventory needs {Path} in the cook (write it with ui-sample-content and "
                   "ui-inventory-content and cook again)",
                   missing);
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    // 엔트리 에셋까지 풀어야 하므로 WidgetAsset::Compile이 아니라 라이브러리로 만든다. template이
    // 그래프 byte를 쥐므로 라이브러리와 소스는 여기서 끝난다.
    ui::AssetManagerWidgetAssetSource source(manager);
    ui::WidgetTemplateLibrary library(source, allocator_);
    ui::WidgetCompileDiagnostic why(allocator_);
    auto compiled = library.FindOrCompile(screen.Value(), &why);
    if (!compiled) {
        Log::Error(LogSandboxInventory,
                   "The inventory {Path} could not be compiled: {Error} ({Why})",
                   SandboxInventoryScreenPath, ErrorCodeName(compiled.Error()),
                   ui::WidgetCompileDiagnosticName(why.code));
        return Result<bool>::Failure(compiled.Error());
    }

    AssetRequest request;
    request.id = AssetId{inventory_sample::InventoryInputContextId};
    request.expectedType = GeneratedType<input::InputContext>::Id();
    auto lease = manager.LoadBlocking(request, SandboxInventoryContextLoadSite);
    if (!lease) {
        Log::Error(LogSandboxInventory, "The inventory input context could not be loaded: {Error}",
                   ErrorCodeName(lease.Error()));
        return Result<bool>::Failure(lease.Error());
    }

    template_ = Move(compiled.Value());
    openAction_ = open.Value();
    contextLease_ = Move(lease.Value());
    return Result<bool>::Success(true);
}

Result<void> SandboxInventory::Create(ObjectRegistry& objects, ObjectHandle stack) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    auto model = objects.NewObject<inventory_sample::InventoryViewModel>(
        access, GeneratedType<inventory_sample::InventoryViewModel>::Id());
    if (!model) {
        return Result<void>::Failure(model.Error());
    }

    if (auto filled = inventory_sample::InventoryViewModel::Populate(
            objects, access, model.Value().Handle(), SandboxInventoryItemCount);
        !filled) {
        return filled;
    }

    auto made = template_->Instantiate(objects, stack, SandboxInventoryScreenName);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    {
        auto widget = objects.ResolveForWrite<ui::UserWidget>(access, made.Value().Handle());
        auto set =
            widget ? widget.Value().Get().Value()->SetViewModel(
                         objects, inventory_sample::InventoryViewModelName, model.Value().Handle())
                   : Result<void>::Failure(widget.Error());
        if (!set) {
            return set;
        }
    }

    screen_ = Move(made.Value());
    model_ = Move(model.Value());
    return Result<void>::Success();
}

Result<void> SandboxInventory::Open(ObjectRegistry& objects, ObjectHandle stack) noexcept {
    if (!template_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    ObjectAccessScope scope(objects.OwnerAccess());
    if (screen_.Handle().IsNull()) {
        if (auto created = Create(objects, stack); !created) {
            return created;
        }
    }

    auto screens = objects.ResolveForWrite<ui::ScreenStackWidget>(objects.OwnerAccess(), stack);
    return screens ? screens.Value().Get().Value()->PushScreen(screen_.Handle())
                   : Result<void>::Failure(screens.Error());
}

void SandboxInventory::Release(ObjectRegistry& objects) noexcept {
    if (!screen_.Handle().IsNull()) {
        ObjectAccessScope scope(objects.OwnerAccess());
        auto widget =
            objects.ResolveForWrite<ui::UserWidget>(objects.OwnerAccess(), screen_.Handle());
        if (widget) {
            widget.Value().Get().Value()->ReleaseElements();
        }
    }

    screen_.Reset();
    model_.Reset();
    template_ = {};
    openAction_ = {};
    contextLease_ = AssetLease{};
}

} // namespace sandbox
