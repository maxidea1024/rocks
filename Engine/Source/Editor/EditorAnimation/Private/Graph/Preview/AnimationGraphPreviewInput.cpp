#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreview.h"

#include "../../EditorAnimationLog.h"
#include "../AnimationGraphApplying.h"
#include "../AnimationGraphChecker.h"

#include <AnimationGraph/AnimationPathTarget.h>
#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// 미리 보기에 넣는 것이다(Docs/Design/AnimationGraph 23.7절): 파라미터의 값과 전이 요청.
namespace rocks::editor {

namespace animation_graph_preview_input {

constexpr double MillisecondsPerSecond = 1000.0;

constexpr TextLiteral GiveFailedText =
    Loc("AnimationGraphEditor.Preview.GiveValueFailed", "The preview value could not be changed");
constexpr TextLiteral RequestFailedText =
    Loc("AnimationGraphEditor.Preview.RequestFailed", "The transition could not be requested");

// 컴포넌트의 값을 저장하는 꼴로 바꾼다. Name은 글을 되찾을 수 없어 읽지 않는다.
Optional<AnimationGraphValue> ReadValue(const SkeletalMeshComponent& mesh, Name name,
                                        AnimationValueType type) noexcept {
    AnimationGraphValue value;
    switch (type) {
    case AnimationValueType::Bool:
        if (const Optional<bool> read = mesh.AnimationParameterBool(name)) {
            value.boolValue = *read;
            return value;
        }

        break;
    case AnimationValueType::Int:
        if (const Optional<int32> read = mesh.AnimationParameterInt(name)) {
            value.intValue = *read;
            return value;
        }

        break;
    case AnimationValueType::Float:
        if (const Optional<float> read = mesh.AnimationParameterFloat(name)) {
            value.x = *read;
            return value;
        }

        break;
    case AnimationValueType::Vec2:
        if (const Optional<Vec2> read = mesh.AnimationParameterVec2(name)) {
            value.x = read->x;
            value.y = read->y;
            return value;
        }

        break;
    case AnimationValueType::Vec3:
        if (const Optional<Vec3> read = mesh.AnimationParameterVec3(name)) {
            value.x = read->x;
            value.y = read->y;
            value.z = read->z;
            return value;
        }

        break;
    case AnimationValueType::Name:
        break;
    }

    return {};
}

} // namespace animation_graph_preview_input

// --- 문서의 파라미터 ---

bool AnimationGraphPreview::NeedsTree() const noexcept {
    return !checker_->IsClosed() &&
           (seenCheck_ != checker_->CheckCount() || tree_.NeedsRead(checker_->CheckCount() != 0));
}

void AnimationGraphPreview::ReadTree() noexcept {
    if (!NeedsTree()) {
        return;
    }

    // 첫 검사가 부르는 그래프의 패키지를 연다.
    const bool isChecked = checker_->CheckCount() != 0;
    if (tree_.NeedsRead(isChecked)) {
        // 고른 그래프는 이 그래프가 의존하지 않으므로 검사가 열지 않는다.
        layers_.OpenChosen(assets_->Packages());
        tree_.Read(isChecked);
    }

    seenCheck_ = checker_->CheckCount();
    const AnimationGraphCheckState state = checker_->State();
    if (checker_->IsCurrent() &&
        (state == AnimationGraphCheckState::Valid || state == AnimationGraphCheckState::Warnings)) {
        values_.NoteProgram(checker_->Map().program);
    }
}

// --- 값 ---

void AnimationGraphPreview::GiveValue(uint32 scope, Name name, AnimationValueType type,
                                      const AnimationGraphValue& value,
                                      AnimationGraphPreviewPart part) noexcept {
    AnimationGraphPreviewValues* const values = PartValues(part);
    if (values == nullptr) {
        return;
    }

    if (auto given = values->Set(name, type, value, scope); !given) {
        Log::Warning(LogEditorAnimation,
                     "A preview parameter of the animation graph {Asset} could not be changed "
                     "({Error})",
                     args_.asset, ErrorCodeName(given.Error()));
        Notify(Text(animation_graph_preview_input::GiveFailedText), given.Error());
        return;
    }

    RequestRedraw();
}

void AnimationGraphPreview::GiveNameValue(uint32 scope, Name name, StringView text,
                                          AnimationGraphPreviewPart part) noexcept {
    NamePool* const names = assets_ != nullptr ? assets_->Packages().Registry().Names() : nullptr;
    const auto typed =
        names != nullptr ? names->TryIntern(text) : Result<Name>::Failure(ErrorCode::NotReady);
    if (!typed) {
        Log::Warning(LogEditorAnimation,
                     "The name {Text} could not be given to the preview of the animation graph "
                     "{Asset} ({Error})",
                     text, args_.asset, ErrorCodeName(typed.Error()));
        Notify(Text(animation_graph_preview_input::GiveFailedText), typed.Error());
        return;
    }

    AnimationGraphValue value;
    value.name = typed.Value();
    GiveValue(scope, name, AnimationValueType::Name, value, part);
}

void AnimationGraphPreview::ResetValue(uint32 scope, Name name, AnimationValueType type,
                                       AnimationGraphPreviewPart part) noexcept {
    if (AnimationGraphPreviewValues* const values = PartValues(part)) {
        values->Reset(name, type, scope);
        RequestRedraw();
    }
}

void AnimationGraphPreview::VisitPlayed(Name path, Name name, AnimationGraphPreviewPart part,
                                        const PlayedVisitor& visitor) const noexcept {
    NamePool* const documentNames =
        assets_ != nullptr ? assets_->Packages().Registry().Names() : nullptr;
    if (documentNames == nullptr) {
        return;
    }

    // place는 캐릭터의 그래프들 가운데 part의 자리다. names는 그 캐릭터의 pool이다.
    const auto visit = [&](const SkeletalMeshComponent& mesh, NamePool& names,
                           const Result<Name>& place) noexcept {
        if (!place) {
            return;
        }

        const auto full = AnimationGraphPreviewValues::NameIn(
            {.from = *documentNames, .to = names, .outer = place.Value()}, path, name, allocator_);
        if (full) {
            visitor.Execute(mesh, names, full.Value());
        }
    };
    const bool isOwn = part == AnimationGraphPreviewPart::Own;

    // 닿지 못하면 값이 없다. 프레임마다 불리므로 알리지 않는다.
    if (IsFollowing()) {
        // 그 캐릭터의 바깥 그래프는 다른 것일 수 있다.
        if (isOwn && args_.visitFollowed.IsBound()) {
            (void)args_.visitFollowed.Execute(AnimationGraphFollowedVisitor::CreateLambda(
                [this, &visit](const SkeletalMeshComponent& mesh, StringView outer) noexcept {
                    if (NamePool* const names = panel_->NamesOf(mesh)) {
                        visit(mesh, *names, names->TryIntern(outer));
                    }
                }));
        }
    } else if (CanPlay() && (isOwn ? played_.isPlaying : played_.isRunning && UsesOuter())) {
        (void)Preview()->Scene()->GetWorld().With<SkeletalMeshComponent>(
            Preview()->Character(), [&](SkeletalMeshComponent& mesh) noexcept {
                if (NamePool* const names = panel_->NamesOf(mesh)) {
                    visit(mesh, *names, isOwn ? PlaceIn(*names) : Result<Name>::Success(Name{}));
                }
            });
    }
}

Optional<AnimationGraphValue>
AnimationGraphPreview::PlayedValue(Name path, Name name, AnimationValueType type,
                                   AnimationGraphPreviewPart part) const noexcept {
    Optional<AnimationGraphValue> value;
    VisitPlayed(path, name, part,
                PlayedVisitor::CreateLambda([&value, type](const SkeletalMeshComponent& mesh,
                                                           NamePool&, Name full) noexcept {
                    value = animation_graph_preview_input::ReadValue(mesh, full, type);
                }));
    return value;
}

Result<void> AnimationGraphPreview::PlayedNameText(Name path, Name name, String& out,
                                                   AnimationGraphPreviewPart part) const noexcept {
    out.Clear();
    Result<void> written = Result<void>::Success();
    VisitPlayed(path, name, part,
                PlayedVisitor::CreateLambda([&written, &out](const SkeletalMeshComponent& mesh,
                                                             NamePool& names, Name full) noexcept {
                    const Optional<Name> value = mesh.AnimationParameterName(full);
                    if (!value) {
                        return;
                    }

                    const auto text = names.Acquire(*value);
                    written = text ? out.TryAssign(text.Value().View())
                                   : Result<void>::Failure(text.Error());
                }));
    return written;
}

// --- 전이 요청 ---

bool AnimationGraphPreview::CanRequestTransition() const noexcept {
    return CanPlay() && played_.isRunning;
}

void AnimationGraphPreview::RequestTransition(StringView name, double milliseconds) noexcept {
    using namespace animation_graph_preview_input;
    if (!CanRequestTransition()) {
        return;
    }

    AnimationTransitionRequestOptions options;
    options.lifetime = static_cast<float>(milliseconds / MillisecondsPerSecond);
    const Result<void> requested = Preview()->Scene()->GetWorld().With<SkeletalMeshComponent>(
        Preview()->Character(), [&](SkeletalMeshComponent& mesh) noexcept {
            NamePool* const names = panel_->NamesOf(mesh);
            if (names == nullptr) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            const auto typed = names->TryIntern(name);
            if (!typed) {
                return Result<void>::Failure(typed.Error());
            }

            // 주 그래프에 부탁하면 그것이 부르는 그래프와 레이어에도 간다.
            const auto place = isPostProcess_ ? PlaceIn(*names) : Result<Name>::Success(Name{});
            const auto full =
                place ? JoinAnimationPath(*names, allocator_, place.Value(), typed.Value())
                      : Result<Name>::Failure(place.Error());
            return full ? mesh.RequestAnimationTransition(full.Value(), options)
                        : Result<void>::Failure(full.Error());
        });
    if (!requested) {
        Log::Warning(LogEditorAnimation,
                     "The transition {Name} of the animation graph {Asset} could not be requested "
                     "({Error})",
                     name, args_.asset, ErrorCodeName(requested.Error()));
        Notify(Text(RequestFailedText), requested.Error());
        return;
    }

    RequestRedraw();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
