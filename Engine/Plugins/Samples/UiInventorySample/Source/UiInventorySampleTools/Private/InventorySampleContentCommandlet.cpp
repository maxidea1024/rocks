#include <UiInventorySampleTools/InventorySampleContentCommandlet.h>

#include <InputActions/InputAction.generated.h>
#include <InputActions/InputContext.generated.h>
#include <UiInventorySample/InventorySampleNames.h>
#include <UiInventorySampleTools/InventorySampleAssets.h>
#include <UiSampleContent/SampleContentWriter.h>
#include <UiWidget/Core/WidgetAsset.generated.h>

// ui-inventory-content 구현이다. 인수·잠금·휴지통·되돌리기·출력은 RunSampleContentCommand가 맡고
// 여기서는 에셋 표와 플러그인 확인만 다룬다.
namespace rocks::inventory_sample {

namespace {

using commandlet_host::SampleContentAsset;
using commandlet_host::SampleContentWriter;

constexpr StringView InventoryContentUsage =
    "usage: ui-inventory-content [--project=<dir>] [--replace] [--wait=<seconds>]\n"
    "  Take the project write lock and write the inventory sample assets of the\n"
    "  UiInventorySample plugin with their fixed AssetIds: the use and switch view input\n"
    "  actions and the screen input context under /Game/Input, the list entry\n"
    "  /Game/Ui/W_InventoryEntry and the screen /Game/Ui/W_Inventory. Prints\n"
    "  '<path> <AssetId>' per asset in writing order.\n"
    "  The project must enable the UiInventorySample plugin (NotEnabled otherwise).\n"
    "  If any of the paths has a package the command fails with DuplicatePath and\n"
    "  writes nothing; --replace moves the existing packages to\n"
    "  Saved/UiInventoryContent/Trash, writes them again with the same ids and deletes\n"
    "  the trash files. If writing fails the packages written so far are deleted and the\n"
    "  originals are restored.\n";

constexpr StringView InventoryContentTrash = "/UiInventoryContent/Trash";
// 견본 타입을 가진 플러그인 Runtime 모듈이다(플러그인 이름과 같다).
constexpr StringView InventoryTypeModule = "UiInventorySample";

// 대표 에셋을 채우는 함수를 표의 data로 넘기는 칸이다.
struct AssetBuild {
    Result<void> (*build)(ObjectRegistry& objects, ObjectHandle asset) noexcept = nullptr;
};

constexpr AssetBuild UseActionBuild{&BuildInventoryUseAction};
constexpr AssetBuild ViewActionBuild{&BuildInventoryViewAction};
constexpr AssetBuild EntryBuild{&BuildInventoryEntry};
constexpr AssetBuild ScreenBuild{&BuildInventoryScreen};

Result<int32> WriteAction(SampleContentWriter& writer, const SampleContentAsset& asset) noexcept {
    const AssetBuild& action = *static_cast<const AssetBuild*>(asset.data);
    return writer.WritePackage(
        asset, GeneratedType<input::InputAction>::Id(), "input action",
        [&](ObjectHandle object) noexcept { return action.build(writer.Objects(), object); });
}

Result<int32> WriteWidget(SampleContentWriter& writer, const SampleContentAsset& asset) noexcept {
    const AssetBuild& widget = *static_cast<const AssetBuild*>(asset.data);
    return writer.WritePackage(
        asset, GeneratedType<ui::WidgetAsset>::Id(), "widget asset",
        [&](ObjectHandle object) noexcept { return widget.build(writer.Objects(), object); });
}

// 화면 입력 context를 쓴다(이미 쓴 액션 둘을 잇는다).
Result<int32> WriteContext(SampleContentWriter& writer, const SampleContentAsset& asset) noexcept {
    return writer.WritePackage(asset, GeneratedType<input::InputContext>::Id(), "input context",
                               [&writer](ObjectHandle object) noexcept -> Result<void> {
                                   auto use = writer.OpenAsset(AssetId{InventoryUseActionId});
                                   if (!use) {
                                       return Result<void>::Failure(use.Error());
                                   }

                                   auto view = writer.OpenAsset(AssetId{InventoryViewActionId});
                                   if (!view) {
                                       return Result<void>::Failure(view.Error());
                                   }

                                   return BuildInventoryInputContext(writer.Objects(), object,
                                                                     use.Value(), view.Value());
                               });
}

// 쓰는 순서다(참조되는 것이 먼저).
constexpr SampleContentAsset InventoryAssets[] = {
    {InventoryUseActionPath, AssetId{InventoryUseActionId}, &WriteAction, &UseActionBuild},
    {InventoryViewActionPath, AssetId{InventoryViewActionId}, &WriteAction, &ViewActionBuild},
    {InventoryInputContextPath, AssetId{InventoryInputContextId}, &WriteContext, nullptr},
    {InventoryEntryAssetPath, InventoryEntryAssetId, &WriteWidget, &EntryBuild},
    {InventoryScreenAssetPath, InventoryScreenAssetId, &WriteWidget, &ScreenBuild}};

// 프로젝트가 견본 플러그인을 켰는지 본다(에셋이 그 플러그인의 타입을 가리킨다).
bool RequirePlugin(SampleContentWriter& writer, Result<int32>& failure) noexcept {
    for (const StringView module : writer.Session().plugins.Linked()) {
        if (module == InventoryTypeModule) {
            return true;
        }
    }

    failure = commandlet_host::Fail(
        writer.Output(), writer.WorkAllocator(), writer.Command(), 1,
        "NotEnabled: {}: the project does not enable the {} plugin (add it to 'plugins' in the "
        "project descriptor)",
        writer.Session().layout.Root(), InventoryTypeModule);
    return false;
}

} // namespace

Result<int32> RunInventoryContentCommand(void* context, Span<const StringView> args,
                                         CommandletOutput& output) noexcept {
    return commandlet_host::RunSampleContentCommand({InventoryContentCommandName,
                                                     InventoryContentUsage, InventoryContentTrash,
                                                     InventoryAssets, &RequirePlugin},
                                                    context, args, output);
}

} // namespace rocks::inventory_sample
