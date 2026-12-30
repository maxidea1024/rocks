#include <UiConversationSampleTools/ConversationSampleContentCommandlet.h>

#include <InputActions/InputAction.generated.h>
#include <InputActions/InputContext.generated.h>
#include <UiConversationSample/ConversationSampleNames.h>
#include <UiConversationSample/ConversationScript.generated.h>
#include <UiConversationSampleTools/ConversationSampleAssets.h>
#include <UiSampleContent/SampleContentWriter.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Text/RichTextStyleSheet.generated.h>

// ui-conversation-content 구현이다. 인수·잠금·휴지통·되돌리기·출력은 RunSampleContentCommand가 맡고
// 여기서는 에셋 표와 플러그인 확인만 다룬다.
namespace rocks::conversation_sample {

namespace {

using commandlet_host::SampleContentAsset;
using commandlet_host::SampleContentWriter;

constexpr StringView ConversationContentUsage =
    "usage: ui-conversation-content [--project=<dir>] [--replace] [--wait=<seconds>]\n"
    "  Take the project write lock and write the conversation sample assets of the\n"
    "  UiConversationSample plugin with their fixed AssetIds: the continue input action\n"
    "  and its input context under /Game/Input, the text styles\n"
    "  /Game/Ui/RS_Conversation, the script /Game/Ui/CS_ConversationSample, the list\n"
    "  entries /Game/Ui/W_ConversationChoice and /Game/Ui/W_ChatLine and the screens\n"
    "  /Game/Ui/W_Conversation and /Game/Ui/W_Chat. Prints '<path> <AssetId>' per asset\n"
    "  in writing order.\n"
    "  The project must enable the UiConversationSample plugin (NotEnabled otherwise).\n"
    "  If any of the paths has a package the command fails with DuplicatePath and\n"
    "  writes nothing; --replace moves the existing packages to\n"
    "  Saved/UiConversationContent/Trash, writes them again with the same ids and\n"
    "  deletes the trash files. If writing fails the packages written so far are deleted\n"
    "  and the originals are restored.\n";

constexpr StringView ConversationContentTrash = "/UiConversationContent/Trash";
// 견본 타입을 가진 플러그인 Runtime 모듈이다(플러그인 이름과 같다).
constexpr StringView ConversationTypeModule = "UiConversationSample";

// 대표 에셋을 채우는 함수와 그 형식·진단 이름이다(표의 data로 넘긴다).
struct AssetBuild {
    Result<void> (*build)(ObjectRegistry& objects, ObjectHandle asset) noexcept = nullptr;
    TypeId type{};
    StringView what;
};

constexpr AssetBuild ActionBuild{&BuildConversationContinueAction,
                                 GeneratedType<input::InputAction>::Id(), "input action"};
constexpr AssetBuild StylesBuild{
    &BuildConversationStyles, GeneratedType<ui::RichTextStyleSheet>::Id(), "rich text style sheet"};
constexpr AssetBuild ScriptBuild{&BuildConversationScript, GeneratedType<ConversationScript>::Id(),
                                 "conversation script"};
constexpr AssetBuild ChoiceBuild{&BuildConversationChoice, GeneratedType<ui::WidgetAsset>::Id(),
                                 "widget asset"};
constexpr AssetBuild ScreenBuild{&BuildConversationScreen, GeneratedType<ui::WidgetAsset>::Id(),
                                 "widget asset"};
constexpr AssetBuild ChatLineBuild{&BuildChatLine, GeneratedType<ui::WidgetAsset>::Id(),
                                   "widget asset"};
constexpr AssetBuild ChatBuild{&BuildChatScreen, GeneratedType<ui::WidgetAsset>::Id(),
                               "widget asset"};

Result<int32> WriteAsset(SampleContentWriter& writer, const SampleContentAsset& asset) noexcept {
    const AssetBuild& kind = *static_cast<const AssetBuild*>(asset.data);
    return writer.WritePackage(asset, kind.type, kind.what, [&](ObjectHandle object) noexcept {
        return kind.build(writer.Objects(), object);
    });
}

// 입력 context를 쓴다(이미 쓴 액션을 잇는다).
Result<int32> WriteContext(SampleContentWriter& writer, const SampleContentAsset& asset) noexcept {
    return writer.WritePackage(
        asset, GeneratedType<input::InputContext>::Id(), "input context",
        [&writer](ObjectHandle object) noexcept -> Result<void> {
            auto action = writer.OpenAsset(AssetId{ConversationContinueActionId});
            return action ? BuildConversationInputContext(writer.Objects(), object, action.Value())
                          : Result<void>::Failure(action.Error());
        });
}

// 쓰는 순서다(참조되는 것이 먼저).
constexpr SampleContentAsset ConversationAssets[] = {
    {ConversationContinueActionPath, AssetId{ConversationContinueActionId}, &WriteAsset,
     &ActionBuild},
    {ConversationInputContextPath, AssetId{ConversationInputContextId}, &WriteContext, nullptr},
    {ConversationStylesPath, ConversationStylesId, &WriteAsset, &StylesBuild},
    {ConversationScriptPath, ConversationScriptId, &WriteAsset, &ScriptBuild},
    {ConversationChoicePath, ConversationChoiceId, &WriteAsset, &ChoiceBuild},
    {ConversationScreenPath, ConversationScreenId, &WriteAsset, &ScreenBuild},
    {ChatLinePath, ChatLineId, &WriteAsset, &ChatLineBuild},
    {ChatScreenPath, ChatScreenId, &WriteAsset, &ChatBuild}};

// 프로젝트가 견본 플러그인을 켰는지 본다(에셋이 그 플러그인의 타입을 가리킨다).
bool RequirePlugin(SampleContentWriter& writer, Result<int32>& failure) noexcept {
    for (const StringView module : writer.Session().plugins.Linked()) {
        if (module == ConversationTypeModule) {
            return true;
        }
    }

    failure = commandlet_host::Fail(
        writer.Output(), writer.WorkAllocator(), writer.Command(), 1,
        "NotEnabled: {}: the project does not enable the {} plugin (add it to 'plugins' in the "
        "project descriptor)",
        writer.Session().layout.Root(), ConversationTypeModule);
    return false;
}

} // namespace

Result<int32> RunConversationContentCommand(void* context, Span<const StringView> args,
                                            CommandletOutput& output) noexcept {
    return commandlet_host::RunSampleContentCommand(
        {ConversationContentCommandName, ConversationContentUsage, ConversationContentTrash,
         ConversationAssets, &RequirePlugin},
        context, args, output);
}

} // namespace rocks::conversation_sample
