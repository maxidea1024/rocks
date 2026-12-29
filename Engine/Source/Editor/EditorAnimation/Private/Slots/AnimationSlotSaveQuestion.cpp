#include "AnimationSlotSaveQuestion.h"

#include "../AssetName.h"
#include "../AssetObject.h"
#include "../EditorAnimationLog.h"
#include "AnimationAssetSlots.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationTools/AnimationSlotTag.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_slot_save_question {

constexpr TextLiteral TitleText = Loc("AnimationSlots.SaveFirst.Title", "Save Skeleton");
constexpr TextLiteral QuestionText =
    Loc("AnimationSlots.SaveFirst.Question",
        "This asset uses slots that are not in the saved file of the skeleton {Skeleton}. Save the "
        "skeleton first?");

// 저장된 스켈레톤의 슬롯이다.
struct SavedSlots {
    explicit SavedSlots(Allocator& allocator) noexcept : slots(allocator) {
    }

    Array<Name> slots;
    // 태그를 쓰기 전에 저장했거나 저장한 적이 없으면 거짓이다. slots는 비어 있다.
    bool isKnown = false;
};

Result<void> ReadSaved(const AssetIndex& index, const NamePool& names, AssetId skeleton,
                       SavedSlots& out) noexcept {
    const auto entry = index.FindById(skeleton);
    if (!entry) {
        return entry.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Result<void>::Success();
    }

    for (const PackageTag& tag : entry.Value()->tags) {
        if (tag.key.View() != AnimationSlotTagKey) {
            continue;
        }

        out.isKnown = true;
        if (auto added = AddAnimationSlotName(names, tag.value.View(), out.slots); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace animation_slot_save_question

Result<AssetId> FindUnsavedSlotSkeleton(Allocator& allocator, EditorPackageSet& packages,
                                        ObjectHandle object, TypeId type) noexcept {
    using namespace animation_slot_save_question;
    using Found = Result<AssetId>;
    AnimationAssetSlots used(allocator);
    if (auto read = ReadAnimationAssetSlots(packages, object, type, used); !read) {
        return Found::Failure(read.Error());
    }

    if (used.skeleton.IsNull()) {
        return Found::Success({});
    }

    const auto skeleton = AssetOfObject(packages, used.skeleton);
    if (!skeleton) {
        return Found::Failure(skeleton.Error());
    }

    // 바뀌지 않은 스켈레톤은 저장된 것과 같다.
    const EditorPackageInfo* const info = packages.Find(skeleton.Value());
    if (info == nullptr || !info->dirty) {
        return Found::Success({});
    }

    const AssetIndex* const index = packages.Index();
    if (index == nullptr) {
        return Found::Failure(ErrorCode::NotReady);
    }

    const NamePool& names = *packages.Registry().Names();
    SavedSlots saved(allocator);
    if (auto read = ReadSaved(*index, names, skeleton.Value(), saved); !read) {
        return Found::Failure(read.Error());
    }

    bool isMissing = false;
    const auto compared = ReadObject<rocks::Skeleton>(
        packages.Registry(), packages.Access(), used.skeleton,
        [&](const rocks::Skeleton& value) noexcept {
            for (const AnimationSlotGroup& group : value.slotGroups) {
                for (const Name slot : group.slots) {
                    // DefaultSlot은 어느 스켈레톤에나 있다.
                    const bool isDefault =
                        ReadNameText(packages, slot).SourcePattern() == DefaultAnimationSlotName;
                    isMissing = isMissing || (!isDefault && used.slots.Contains(slot) &&
                                              !saved.slots.Contains(slot));
                }
            }

            return Result<void>::Success();
        });
    if (!compared) {
        return Found::Failure(compared.Error());
    }

    return Found::Success(isMissing ? skeleton.Value() : AssetId{});
}

AnimationSlotSaveQuestion::AnimationSlotSaveQuestion(Allocator& allocator) noexcept
    : allocator_(allocator), question_(allocator) {
}

void AnimationSlotSaveQuestion::SetQuestionHook(QuestionHook&& hook) noexcept {
    hook_ = Move(hook);
}

Result<void> AnimationSlotSaveQuestion::Ask(const ui::Element& from,
                                            const SharedPtr<ui::TextShaper>& shaper,
                                            const Args& args, Reply&& reply) noexcept {
    using namespace animation_slot_save_question;
    if (reply_.IsBound()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const auto skeleton =
        FindUnsavedSlotSkeleton(allocator_, *args.packages, args.object, args.type);
    if (!skeleton) {
        Log::Warning(LogEditorAnimation,
                     "The slots of an animation asset could not be checked before saving: {Error}",
                     ErrorCodeName(skeleton.Error()));
    }

    if (!skeleton || skeleton.Value().IsNull() || args.window == nullptr ||
        !args.window->CanSaveAsset(skeleton.Value())) {
        reply.ExecuteIfBound(true);
        return Result<void>::Success();
    }

    // 이름을 읽지 못하면 빈 이름으로 묻는다.
    String name(allocator_);
    (void)ReadAssetName(*args.packages, skeleton.Value(), name, allocator_);
    Text question = Text::Format(QuestionText, {{"Skeleton", Text::FromValue(name.View())}});
    reply_ = Move(reply);
    window_ = args.window;
    skeleton_ = skeleton.Value();
    // 물음은 Cancel이 먼저 닫으므로 답이 이 객체보다 오래 살지 않는다.
    auto answer = EditorQuestion::Answer::CreateRaw(this, &AnimationSlotSaveQuestion::OnAnswer);
    if (hook_.IsBound()) {
        hook_.Execute(question, Move(answer));
        return Result<void>::Success();
    }

    auto opened = question_.Open(from, shaper,
                                 {.type = ui::AppMessageType::YesNoCancel,
                                  .title = Text(TitleText),
                                  .message = Move(question)},
                                 Move(answer));
    if (!opened) {
        reply_ = {};
        window_ = nullptr;
    }

    return opened;
}

void AnimationSlotSaveQuestion::Cancel() noexcept {
    question_.Cancel();
    reply_ = {};
    window_ = nullptr;
}

void AnimationSlotSaveQuestion::OnAnswer(ui::AppReturnType answer) noexcept {
    // 답이 다음 저장을 부를 수 있다. 먼저 비운다.
    const Reply reply = Move(reply_);
    reply_ = {};
    AssetEditorWindow* const window = window_;
    window_ = nullptr;
    if (!reply.IsBound() || window == nullptr) {
        return;
    }

    // 스켈레톤을 저장하지 못한 까닭은 창이 알린다.
    const bool goesOn = answer == ui::AppReturnType::No ||
                        (answer == ui::AppReturnType::Yes && window->SaveAsset(skeleton_));
    reply.ExecuteIfBound(goesOn);
}

} // namespace rocks::editor
