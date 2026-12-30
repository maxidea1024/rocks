#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/InputCurveAssets.h"
#include "../Private/InputMappingClipboard.h"
#include "InputCellScene.h"

#include <Core/Text/StringBuilder.h>
#include <InputActions/InputValue.generated.h>
#include <InputActions/InputValue.h>
#include <TestSupport/Test.h>

// 매핑 목록의 복사와 붙여넣기 시험이다(Docs/Design/InputActions 9.4절): 모든 값의 왕복, 커브
// 목록이 다른 컨텍스트로 옮기기, 액션 맞추기, 거절, 머리 행의 메뉴.
using namespace rocks;
using namespace rocks::input_cell_test;

namespace input_mapping_clipboard_tests_file {

namespace {

constexpr StringView List = "Mappings";
constexpr double Scale = 2.5;
constexpr float HoldTime = 0.75f;

// 클립보드를 흉내 낸 것이다. 시험마다 비운다.
char clipboard[1 << 16];
usize clipboardBytes = 0;

Result<void> ReadClipboard(String& out) noexcept {
    return out.TryAssign(StringView(clipboard, clipboardBytes));
}

Result<void> WriteClipboard(StringView text) noexcept {
    if (text.ByteCount() > sizeof(clipboard)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    clipboardBytes = text.ByteCount();
    for (usize index = 0; index < clipboardBytes; ++index) {
        clipboard[index] = text.Data()[index];
    }

    return Result<void>::Success();
}

struct ClipboardScene : CellScene {
    explicit ClipboardScene(AssetEnv& testEnv) noexcept : CellScene(testEnv) {
        platform = {.readClipboardText = &ReadClipboard, .writeClipboardText = &WriteClipboard};
        clipboardBytes = 0;
        first = Create<FloatCurveAsset>("/Game/First");
        second = Create<FloatCurveAsset>("/Game/Second");
        ready = ready && !first.IsNull() && !second.IsNull();
    }

    // 다른 컨텍스트를 만들어 고칠 대상으로 돌려준다.
    editor::InputContextEditTarget Other(StringView path) noexcept {
        const AssetId id = Create<input::InputContext>(path);
        // 문서는 연 패키지의 것이다.
        const ObjectHandle object = ObjectOf(id);
        auto document = editing.OpenDocument(id);
        return {&Packages(), document ? document.Value() : nullptr, &edits, object};
    }

    template <class Change>
    bool EditData(const editor::InputContextEditTarget& owner, const Change& change) noexcept {
        return EditObject<input::InputContext>(*owner.document, owner.context, "data", change);
    }

    // 붙잡을 수 있는 값을 모두 담은 매핑으로 Jump의 매핑을 채운다. 둘째 커브만 쓴다.
    bool FillJump() noexcept {
        const ObjectHandle curves[] = {ObjectOf(first), ObjectOf(second)};
        ObjectRegistry& registry = Packages().Registry();
        const ObjectAccessContext access = Packages().Access();
        return EditObject<input::InputContext>(
                   *target.document, target.context, "curveAssets",
                   [&](input::InputContext& value) noexcept {
                       auto added = registry.AddReference(access, target.context, value.curveAssets,
                                                          curves[0]);
                       return added ? registry.AddReference(access, target.context,
                                                            value.curveAssets, curves[1])
                                    : Move(added);
                   }) &&
               EditData(target, [&](input::InputContext& value) noexcept {
                   return Fill(value.data.bindings[0], 1);
               });
    }

    Result<void> Fill(input::InputBinding& binding, uint32 slot) noexcept {
        input::InputTrigger trigger;
        trigger.type = input::InputTriggerType::Hold;
        trigger.holdTime = HoldTime;
        input::InputModifier modifier(env.allocator);
        modifier.kind = input::InputModifierKind::ResponseCurveUser;
        modifier.scalar = Vec3d(Scale, 1.0, 1.0);
        modifier.responseYAsset = slot;
        input::PlayerMappingSettings mapping(env.allocator);
        binding.settingBehavior = input::MappingSettingBehavior::Override;
        if (!modifier.responseX.TryAddKey(0.0f, 1.0f) ||
            !modifier.responseX.TryAddKey(1.0f, 3.0f) || !mapping.name.TryAssign("Leap") ||
            !mapping.metadata.Emplace<input::InputValue>(env.types, env.allocator) ||
            !binding.key.TryAssign("SpaceBar") || !binding.triggers.TryPushBack(trigger) ||
            !binding.modifiers.TryPushBack(Move(modifier))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        *mapping.metadata.Get<input::InputValue>() =
            input::InputValue(input::InputValueType::Axis1D, Vec3d(Scale, 0.0, 0.0));
        binding.mappingSettings = Move(mapping);
        return Result<void>::Success();
    }

    bool IsFilled(const input::InputBinding& binding, uint32 slot) noexcept {
        if (binding.key.View() != "SpaceBar" || binding.triggers.Size() != 1 ||
            binding.modifiers.Size() != 1 || !binding.mappingSettings) {
            return false;
        }

        const input::InputModifier& modifier = binding.modifiers[0];
        const auto* metadata = binding.mappingSettings->metadata.Get<input::InputValue>();
        return binding.triggers[0].type == input::InputTriggerType::Hold &&
               binding.triggers[0].holdTime == HoldTime &&
               binding.settingBehavior == input::MappingSettingBehavior::Override &&
               modifier.scalar.x == Scale && modifier.responseX.Keys().Size() == 2 &&
               modifier.responseX.Evaluate(1.0f) == 3.0f && modifier.responseYAsset == slot &&
               modifier.responseXAsset == NoCurveAssetSlot &&
               binding.mappingSettings->name.View() == "Leap" && metadata != nullptr &&
               metadata->Magnitude() == Scale;
    }

    AssetId first;
    AssetId second;
};

} // namespace

// 다른 컨텍스트로 옮기면 모든 값과 액션이 따라가고, 쓰는 커브만 그쪽 목록의 번호로 옮는다.
TEST(InputMappingClipboard_CarriesEverything) {
    AssetEnv env;
    ClipboardScene scene(env);
    REQUIRE(scene.ready && scene.FillJump());
    StringBuilder<> text(env.allocator);
    REQUIRE(editor::CopyInputMappings(scene.target, BaseInputMappings, text));
    CHECK(editor::IsInputMappingsText(text.View()));

    const editor::InputContextEditTarget other = scene.Other("/Game/Other");
    REQUIRE(editor::AddInputMapping(other, BaseInputMappings, scene.aim));
    REQUIRE(editor::PasteInputMappings(other, BaseInputMappings, text.View()));
    const auto* pasted = scene.Read<input::InputContext>(other.context);
    REQUIRE(pasted->data.bindings.Size() == 2);
    CHECK(scene.IsFilled(pasted->data.bindings[0], 0));
    CHECK(pasted->data.bindings[0].action == scene.jump);
    CHECK(pasted->data.bindings[1].action == scene.fire);
    REQUIRE(pasted->curveAssets.Size() == 1);
    CHECK(pasted->curveAssets[0] == scene.ObjectOf(scene.second));
    // 앞의 매핑(Aim)은 사라지고 액션 목록도 새 매핑을 따른다.
    REQUIRE(pasted->actions.Size() == 2);
    CHECK(pasted->actions[0] == scene.ObjectOf(AssetId{scene.jump}));
    CHECK(pasted->actions[1] == scene.ObjectOf(AssetId{scene.fire}));

    editor::CommandHeader header;
    header.document = other.document->Id();
    REQUIRE(scene.edits.Undo(header).IsSuccess());
    pasted = scene.Read<input::InputContext>(other.context);
    CHECK(pasted->data.bindings.Size() == 1 && pasted->curveAssets.IsEmpty());
    REQUIRE(scene.edits.Redo(header).IsSuccess());
    CHECK(scene.IsFilled(scene.Read<input::InputContext>(other.context)->data.bindings[0], 0));

    // 이미 든 커브는 그 번호를 되쓴다.
    REQUIRE(editor::PasteInputMappings(scene.target, BaseInputMappings, text.View()));
    CHECK(scene.IsFilled(scene.Bindings()[0], 1) && scene.Context()->curveAssets.Size() == 2);
}

// 없는 커브는 비우고, 없는 액션은 그대로 적는다. 프로필의 목록도 된다.
TEST(InputMappingClipboard_KeepsWhatItCan) {
    AssetEnv env;
    ClipboardScene scene(env);
    REQUIRE(scene.ready && scene.FillJump());
    REQUIRE(editor::AddInputMappingProfile(scene.target));
    const StringView text =
        R"({"inputMappings":[{"action":"00000000-0000-0007-0000-000000000007","key":"F",)"
        R"("modifiers":[{"responseXAsset":0,"responseYAsset":1,"responseZAsset":9}]}],)"
        R"("curveAssets":["00000000-0000-0009-0000-000000000009",)"
        R"("00000000-0000-0000-0000-000000000000"]})";
    REQUIRE(editor::PasteInputMappings(scene.target, 0, text));
    const auto& bindings = scene.Context()->data.profileOverrides[0].bindings;
    REQUIRE(bindings.Size() == 1 && bindings[0].modifiers.Size() == 1);
    CHECK(bindings[0].key.View() == "F" && bindings[0].action != Guid{});
    const input::InputModifier& modifier = bindings[0].modifiers[0];
    CHECK(modifier.responseXAsset == NoCurveAssetSlot);
    CHECK(modifier.responseYAsset == NoCurveAssetSlot);
    CHECK(modifier.responseZAsset == NoCurveAssetSlot);
    CHECK(scene.BindingsAre({scene.jump, scene.fire}));
}

// 남의 글과 값이 틀린 글은 아무것도 바꾸지 않는다.
TEST(InputMappingClipboard_RefusesOtherText) {
    AssetEnv env;
    ClipboardScene scene(env);
    REQUIRE(scene.ready);
    const StringView foreign[] = {"",
                                  "hello",
                                  "[]",
                                  R"({"inputMappings":3,"curveAssets":[]})",
                                  R"({"inputMappings":[]})",
                                  R"({"inputMappings":[)"};
    for (const StringView text : foreign) {
        CHECK(!editor::IsInputMappingsText(text));
        CHECK(editor::PasteInputMappings(scene.target, BaseInputMappings, text).Error() ==
              ErrorCode::InvalidArgument);
    }

    const StringView wrong[] = {R"({"inputMappings":[{"key":5}],"curveAssets":[]})",
                                R"({"inputMappings":[{"nope":1}],"curveAssets":[]})",
                                R"({"inputMappings":[7],"curveAssets":[]})",
                                R"({"inputMappings":[],"curveAssets":["x"]})"};
    for (const StringView text : wrong) {
        CHECK(editor::PasteInputMappings(scene.target, BaseInputMappings, text).Error() ==
              ErrorCode::InvalidArgument);
    }

    StringBuilder<> text(env.allocator);
    CHECK(editor::CopyInputMappings(scene.target, 0, text).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.BindingsAre({scene.jump, scene.fire}));
    CHECK(!scene.Undo());
}

// 목록 머리의 메뉴다. 빈 목록은 복사하지 않고, 매핑의 글이 아니면 붙여 넣지 않는다. 쓰지 않게 된
// 커브는 같은 편집에서 빠진다.
TEST(InputMappingClipboard_HeaderMenu) {
    AssetEnv env;
    ClipboardScene scene(env);
    REQUIRE(scene.ready && scene.FillJump());
    REQUIRE(scene.ShowContext());
    // 앞의 것은 범주다.
    const auto header = [&scene]() noexcept { return scene.Find(List, 1); };
    REQUIRE(header() != 0);
    CHECK(scene.Source().CanCopy(header()) && !scene.Source().CanPaste(header()));
    scene.Source().OnCopy(header());
    CHECK(clipboardBytes > 0 && scene.Source().CanPaste(header()));

    REQUIRE(editor::ClearInputMappings(scene.target, BaseInputMappings));
    CHECK(scene.Context()->curveAssets.IsEmpty());
    CHECK(!scene.Source().CanCopy(header()) && scene.Source().CanPaste(header()));
    const usize before = scene.shown->History().UndoCount();
    scene.Source().OnPaste(header());
    CHECK(scene.BindingsAre({scene.jump, scene.fire}) && scene.IsFilled(scene.Bindings()[0], 0));
    CHECK(scene.Context()->curveAssets.Size() == 1);
    CHECK(scene.shown->History().UndoCount() == before + 1);

    REQUIRE(scene.ShowContext(true));
    CHECK(scene.Source().CanCopy(header()) && !scene.Source().CanPaste(header()));
}

} // namespace input_mapping_clipboard_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
