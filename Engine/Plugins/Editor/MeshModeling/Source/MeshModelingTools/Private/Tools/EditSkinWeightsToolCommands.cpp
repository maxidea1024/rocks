#include "../MeshModelingToolsLog.h"
#include "EditSkinWeightsTool.h"
#include "SkinWeightClipboard.h"

#include <Animation/BoneHierarchy.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <MeshModelingTools/MeshToolContext.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <MeshOperations/MeshWeightEdits.h>
#include <MeshOperations/MeshWeightMirror.h>
#include <Object/ObjectRegistry.h>

// 고른 정점의 가중치를 고친다(Docs/Design/MeshModeling 7.4절–7.7절).
namespace rocks::editor {

namespace edit_skin_weights_commands_file {

constexpr uint32 RelaxRounds = 5;
// 평균이 이보다 1에 가까우면 더 올릴 것이 없다.
constexpr float SmallestRoom = 1.0e-6f;

constexpr StringView DirectTitle = "Edit skin weights directly.";
constexpr StringView FloodTitle = "Flood weights on vertices.";
constexpr StringView ScaleTitle = "Scale weights on vertices.";
constexpr StringView PruneTitle = "Prune skin weights.";

constexpr TextLiteral NormalizedText = Loc("MeshTool.EditSkinWeights.AlreadyNormalized",
                                           "The selected vertices are already normalized.");
constexpr TextLiteral NoMirrorText =
    Loc("MeshTool.EditSkinWeights.NoMirror",
        "{Count, plural, one {# vertex has} other {# vertices have}} no mirrored vertex and "
        "{Count, plural, one {was} other {were}} not changed.");
constexpr TextLiteral CopiedText =
    Loc("MeshTool.EditSkinWeights.Copied", "Copied weights to clipboard.");
constexpr TextLiteral NotCopiedText =
    Loc("MeshTool.EditSkinWeights.NotCopied", "The weights could not be copied to the clipboard.");
constexpr TextLiteral PastedText = Loc("MeshTool.EditSkinWeights.Pasted", "Pasted weights.");
constexpr TextLiteral PastedSomeText =
    Loc("MeshTool.EditSkinWeights.PastedSome",
        "Pasted weights. {Count, plural, one {# bone is} other {# bones are}} not in this "
        "skeleton.");
constexpr TextLiteral NoHeaderText =
    Loc("MeshTool.EditSkinWeights.PasteNoHeader",
        "Failed to paste vertex weights from clipboard. Expected header not found.");
constexpr TextLiteral BadFormatText =
    Loc("MeshTool.EditSkinWeights.PasteBadFormat",
        "Found improperly formatted data while pasting weights from clipboard. Expected array of "
        "(BoneName,Weight) pairs.");
constexpr TextLiteral NothingUsableText =
    Loc("MeshTool.EditSkinWeights.PasteNothing",
        "No weights were loaded from the clipboard. Paste aborted.");

void LogEditFailure(ErrorCode error) noexcept {
    Log::Warning(LogMeshModeling, "The skin weights could not be edited: {Error}",
                 ErrorCodeName(error));
}

// 0으로 기억만 하는 본을 뺀다.
EditedBoneWeights WithoutMemory(const EditedBoneWeights& weights) noexcept {
    EditedBoneWeight items[EditedBoneWeights::MaxCount];
    usize count = 0;
    for (const EditedBoneWeight& item : weights.Items()) {
        if (item.weight > 0.0f) {
            items[count++] = item;
        }
    }

    return count == weights.Items().Size()
               ? weights
               : EditedBoneWeights::FromItems(Span<const EditedBoneWeight>(items, count));
}

// 기준 자세에서 메시 공간의 본의 자리와 이름이다. names는 bones보다 오래 살아야 한다.
Result<void> CollectMirrorBones(const BoneHierarchy& hierarchy, NamePool& pool,
                                Array<String>& names, Array<MeshMirrorBone>& bones) noexcept {
    const usize count = hierarchy.bones.Size();
    Allocator& allocator = bones.GetAllocator();
    Array<Transform3d> places(allocator);
    auto done = places.TryReserve(count);
    if (done) {
        done = names.TryReserve(count);
    }

    if (done) {
        done = bones.TryReserve(count);
    }

    for (usize bone = 0; done && bone < count; ++bone) {
        const auto lease = pool.Acquire(hierarchy.bones[bone].name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        String name(allocator);
        if (done = name.TryAssign(lease.Value().View()); !done) {
            break;
        }

        // 부모의 번호가 늘 작다(ValidateBoneHierarchy).
        const int32 parent = hierarchy.bones[bone].parentIndex;
        const Transform3d local = hierarchy.referencePose[bone].ToTransform3d();
        const Transform3d place =
            parent < 0
                ? local
                : Transform3d::MultiplyDiscardShear(local, places[static_cast<usize>(parent)]);
        // 자리를 미리 잡아 실패하지 않는다.
        (void)places.TryPushBack(place);
        (void)names.TryPushBack(Move(name));
        (void)bones.TryPushBack({.name = names[bone].View(), .position = place.translation});
    }

    return done;
}

Result<void> CollectPositions(const DynamicMesh& mesh, Array<Vec3d>& positions) noexcept {
    if (auto sized = positions.TryResize(mesh.VertexIdLimit()); !sized) {
        return sized;
    }

    for (const uint32 vertex : mesh.Vertices()) {
        positions[vertex] = mesh.Position(vertex);
    }

    return Result<void>::Success();
}

} // namespace edit_skin_weights_commands_file

using namespace edit_skin_weights_commands_file;

uint64 EditSkinWeightsTool::Revision() const noexcept {
    return revision_;
}

bool EditSkinWeightsTool::HasSelection() const noexcept {
    return !selector_.Vertices().IsEmpty();
}

Optional<uint32> EditSkinWeightsTool::CurrentBone() const noexcept {
    return context_->CurrentBone();
}

void EditSkinWeightsTool::SelectBone(uint32 bone) noexcept {
    context_->SelectBone(bone);
}

void EditSkinWeightsTool::Run(EditSkinWeightsCommand command) noexcept {
    switch (command) {
    case EditSkinWeightsCommand::GrowSelection:
    case EditSkinWeightsCommand::ShrinkSelection:
    case EditSkinWeightsCommand::FloodSelection:
    case EditSkinWeightsCommand::SelectBorder:
    case EditSkinWeightsCommand::SelectByInfluenceCount:
        RunSelection(command);
        return;
    default:
        break;
    }

    if (HasSelection()) {
        RunWeights(command);
    }
}

// --- 고치기

Result<void> EditSkinWeightsTool::ApplyMade(Span<const uint32> vertices) noexcept {
    if (auto changed = painter_.Change(vertices, made_.View(), changed_); !changed) {
        return changed;
    }

    ShowChanged(changed_.View());
    context_->RequestUpdate();
    return Result<void>::Success();
}

template <class Make>
void EditSkinWeightsTool::ChangeWeights(StringView title, Make&& make) noexcept {
    if (!HasSelection() || !BeginCommand(title)) {
        return;
    }

    const Span<const uint32> vertices = selector_.Vertices();
    auto done = made_.TryResize(vertices.Size());
    if (done) {
        for (usize index = 0; index < vertices.Size(); ++index) {
            made_[index] = make(vertices[index], painter_.Weights()[vertices[index]]);
        }

        done = ApplyMade(vertices);
    }

    if (!done) {
        LogEditFailure(done.Error());
    }

    painter_.DropRounding();
    FinishStroke(title);
}

void EditSkinWeightsTool::RunWeights(EditSkinWeightsCommand command) noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    if (settings == nullptr) {
        return;
    }

    switch (command) {
    case EditSkinWeightsCommand::Add:
    case EditSkinWeightsCommand::Replace:
        EditCurrentBone(command == EditSkinWeightsCommand::Add);
        break;
    case EditSkinWeightsCommand::Average: {
        EditedBoneWeights average;
        if (auto made = AverageWeights(context_->GetAllocator(), selector_.Vertices(),
                                       painter_.Weights(), average);
            !made) {
            LogEditFailure(made.Error());
            return;
        }

        const float strength = settings->averageStrength;
        ChangeWeights("Average skin weights.",
                      [&](uint32, const EditedBoneWeights& before) noexcept {
                          return BlendWeights(before, average, strength);
                      });
        break;
    }
    case EditSkinWeightsCommand::Relax:
        RelaxSelected();
        break;
    case EditSkinWeightsCommand::Mirror:
        MirrorSelected();
        break;
    case EditSkinWeightsCommand::Normalize: {
        const uint64 before = revision_;
        ChangeWeights("Normalize skin weights.",
                      [](uint32, const EditedBoneWeights& weights) noexcept {
                          return NormalizedWeights(weights);
                      });
        if (revision_ == before) {
            ShowResult(Text(NormalizedText));
        }

        break;
    }
    case EditSkinWeightsCommand::Hammer:
        HammerSelected();
        break;
    case EditSkinWeightsCommand::Prune: {
        const float threshold = settings->pruneThreshold;
        ChangeWeights(PruneTitle, [=](uint32, const EditedBoneWeights& before) noexcept {
            return PrunedWeights(before, threshold);
        });
        break;
    }
    case EditSkinWeightsCommand::Clamp: {
        const uint32 count = static_cast<uint32>(math::Max(settings->clampCount, 1));
        ChangeWeights("Clamped influences.", [=](uint32, const EditedBoneWeights& before) noexcept {
            return ClampedWeights(before, count);
        });
        break;
    }
    case EditSkinWeightsCommand::Copy:
        CopyAverage();
        break;
    case EditSkinWeightsCommand::Paste:
        Paste();
        break;
    default:
        break;
    }
}

void EditSkinWeightsTool::EditCurrentBone(bool adds) noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    const Optional<uint32> bone = context_->CurrentBone();
    if (settings == nullptr || !bone) {
        ShowNotice(NoticeKind::NoBoneToEdit);
        return;
    }

    const float value = adds ? settings->addValue : settings->replaceValue;
    const uint32 remainder = RemainderBoneOf(*bone);
    ChangeWeights(DirectTitle, [&](uint32, const EditedBoneWeights& before) noexcept {
        EditedBoneWeights next = before;
        next.SetWeight(*bone, adds ? before.WeightOf(*bone) + value : value, remainder);
        return next;
    });
}

void EditSkinWeightsTool::RelaxSelected() noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    if (settings == nullptr || !BeginCommand(DirectTitle)) {
        return;
    }

    const Span<const uint32> vertices = selector_.Vertices();
    for (uint32 round = 0; round < RelaxRounds; ++round) {
        auto done = painter_.RelaxTogether(vertices, settings->relaxStrength, made_);
        if (done) {
            done = ApplyMade(vertices);
        }

        if (!done) {
            LogEditFailure(done.Error());
            break;
        }
    }

    painter_.DropRounding();
    FinishStroke(DirectTitle);
}

void EditSkinWeightsTool::HammerSelected() noexcept {
    Allocator& allocator = context_->GetAllocator();
    Array<Vec3d> positions(allocator);
    Array<uint32> nearest(allocator);
    auto done = CollectPositions(painter_.Mesh(), positions);
    if (done) {
        done = FindNearestOutside(painter_.Mesh(), positions.View(), selector_.Vertices(), nearest);
    }

    if (!done) {
        LogEditFailure(done.Error());
        return;
    }

    usize at = 0;
    ChangeWeights("Hammer skin weights.", [&](uint32, const EditedBoneWeights& before) noexcept {
        // 바깥 이웃은 고른 정점이 아니라 이 명령이 바꾸지 않는다.
        const uint32 source = nearest[at++];
        return source == InvalidMeshId ? before : WithoutMemory(painter_.Weights()[source]);
    });
}

void EditSkinWeightsTool::MirrorSelected() noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    NamePool* const pool = context_->Objects().Names();
    if (settings == nullptr || pool == nullptr) {
        return;
    }

    constexpr StringView Title = "Mirror skin weights.";
    const MeshMirrorPlane plane{.axis = static_cast<uint32>(settings->mirrorAxis),
                                .towardNegative =
                                    settings->mirrorDirection ==
                                    EditSkinWeightsMirrorDirection::PositiveToNegative};
    Allocator& allocator = context_->GetAllocator();
    Array<Vec3d> positions(allocator);
    Array<String> names(allocator);
    Array<MeshMirrorBone> bones(allocator);
    Array<uint32> targets(allocator);
    MeshWeightMirror mirror(allocator);
    auto done = CollectPositions(painter_.Mesh(), positions);
    if (done) {
        done = CollectMirrorBones(*context_->Bones(), *pool, names, bones);
    }

    if (done) {
        done = mirror.Build(painter_.Mesh(), positions.View(), bones.View(), plane);
    }

    if (done) {
        done = mirror.Mirror(selector_.Vertices(), painter_.Weights(), targets, made_);
    }

    if (!done) {
        LogEditFailure(done.Error());
        return;
    }

    if (!BeginCommand(Title)) {
        return;
    }

    if (auto applied = ApplyMade(targets.View()); !applied) {
        LogEditFailure(applied.Error());
    }

    painter_.DropRounding();
    FinishStroke(Title);
    if (mirror.MissingCount() > 0 && notice_ != NoticeKind::NotRecorded) {
        ShowResult(
            Text::Format(NoMirrorText, {{"Count", static_cast<int64>(mirror.MissingCount())}}));
    }
}

void EditSkinWeightsTool::SetBoneWeight(uint32 bone, float weight) noexcept {
    if (bone >= context_->Bones()->bones.Size()) {
        return;
    }

    const uint32 remainder = RemainderBoneOf(bone);
    ChangeWeights(DirectTitle, [=](uint32, const EditedBoneWeights& before) noexcept {
        EditedBoneWeights next = before;
        next.SetWeight(bone, weight, remainder);
        return next;
    });
}

void EditSkinWeightsTool::PruneBone(uint32 bone) noexcept {
    ChangeWeights(PruneTitle, [=](uint32, const EditedBoneWeights& before) noexcept {
        return WeightsWithoutBone(before, bone);
    });
}

// --- 클립보드

void EditSkinWeightsTool::CopyAverage() noexcept {
    NamePool* const pool = context_->Objects().Names();
    if (pool == nullptr || press_ != Press::None || sliding_) {
        return;
    }

    Allocator& allocator = context_->GetAllocator();
    EditedBoneWeights average;
    String text(allocator);
    auto done = AverageWeights(allocator, selector_.Vertices(), painter_.Weights(), average);
    if (done) {
        done = WriteSkinWeights(allocator, average, *context_->Bones(), *pool, text);
    }

    if (done) {
        done = context_->WriteClipboardText(text.View());
    }

    if (!done) {
        LogEditFailure(done.Error());
    }

    ShowResult(Text(done ? CopiedText : NotCopiedText));
}

void EditSkinWeightsTool::Paste() noexcept {
    const NamePool* const pool = context_->Objects().Names();
    if (pool == nullptr) {
        return;
    }

    Allocator& allocator = context_->GetAllocator();
    String text(allocator);
    if (auto read = context_->ReadClipboardText(text); !read) {
        // 글이 없는 클립보드도 여기로 온다.
        LogEditFailure(read.Error());
        ShowResult(Text(NoHeaderText));
        return;
    }

    auto read = ReadSkinWeights(allocator, text.View(), *context_->Bones(), *pool);
    if (!read) {
        LogEditFailure(read.Error());
        return;
    }

    const SkinWeightPaste& paste = read.Value();
    if (paste.state != SkinWeightPasteState::Ready) {
        ShowResult(Text(paste.state == SkinWeightPasteState::NoHeader    ? NoHeaderText
                        : paste.state == SkinWeightPasteState::BadFormat ? BadFormatText
                                                                         : NothingUsableText));
        return;
    }

    ChangeWeights("Paste skin weights.",
                  [&](uint32, const EditedBoneWeights&) noexcept { return paste.weights; });
    if (notice_ == NoticeKind::NotRecorded) {
        return;
    }

    ShowResult(
        paste.missingBones == 0
            ? Text(PastedText)
            : Text::Format(PastedSomeText, {{"Count", static_cast<int64>(paste.missingBones)}}));
}

// --- 끌기

bool EditSkinWeightsTool::BeginSlide(EditSkinWeightsSlide slide, uint32 bone) noexcept {
    Sliding next{.kind = slide, .bone = bone};
    if (!HasSelection()) {
        return false;
    }

    if (slide == EditSkinWeightsSlide::Scale) {
        Array<EditSkinWeightsBoneAverage> averages(context_->GetAllocator());
        if (auto read = ReadBoneAverages(averages); !read) {
            LogEditFailure(read.Error());
            return false;
        }

        bool isHeld = false;
        for (const EditSkinWeightsBoneAverage& average : averages) {
            if (average.bone == bone) {
                next.start = average.weight;
                isHeld = true;
            }
        }

        if (!isHeld) {
            return false;
        }
    } else {
        const Optional<uint32> current = context_->CurrentBone();
        if (!current) {
            ShowNotice(NoticeKind::NoBoneToEdit);
            return false;
        }

        next.bone = *current;
    }

    if (!BeginCommand(slide == EditSkinWeightsSlide::Scale ? ScaleTitle : FloodTitle)) {
        return false;
    }

    sliding_ = next;
    return true;
}

void EditSkinWeightsTool::Slide(float value) noexcept {
    if (sliding_) {
        sliding_->pending = value;
        context_->RequestUpdate();
    }
}

void EditSkinWeightsTool::EndSlide() noexcept {
    if (!sliding_) {
        return;
    }

    const Sliding ended = *sliding_;
    if (ended.pending) {
        ApplySlide(*ended.pending);
    }

    sliding_ = {};
    painter_.DropRounding();
    FinishStroke(ended.kind == EditSkinWeightsSlide::Scale ? ScaleTitle : FloodTitle);
}

void EditSkinWeightsTool::OnGestureLost() noexcept {
    gestureKey_ = {};
    EndSlide();
}

void EditSkinWeightsTool::ApplySlide(float value) noexcept {
    const Span<const uint32> vertices = selector_.Vertices();
    if (auto sized = made_.TryResize(vertices.Size()); !sized) {
        LogEditFailure(sized.Error());
        return;
    }

    const uint32 bone = sliding_->bone;
    const uint32 remainder = RemainderBoneOf(bone);
    const float from = sliding_->start;
    const float to = math::Clamp(value, 0.0f, 1.0f);
    for (usize index = 0; index < vertices.Size(); ++index) {
        // 끌기를 시작할 때의 값에서 센다.
        EditedBoneWeights next = painter_.StartWeights()[vertices[index]];
        const float before = next.WeightOf(bone);
        float after = before;
        switch (sliding_->kind) {
        case EditSkinWeightsSlide::Add:
            after = before + value;
            break;
        case EditSkinWeightsSlide::Multiply:
            after = before * value;
            break;
        case EditSkinWeightsSlide::Scale:
            if (to < from) {
                after = before * (to / from);
            } else if (1.0f - from > SmallestRoom) {
                after = before + (1.0f - before) * ((to - from) / (1.0f - from));
            }

            break;
        }

        if (after != before) {
            next.SetWeight(bone, after, remainder);
        }

        made_[index] = next;
    }

    if (auto applied = ApplyMade(vertices); !applied) {
        LogEditFailure(applied.Error());
    }
}

// --- 읽기

Result<void>
EditSkinWeightsTool::ReadBoneAverages(Array<EditSkinWeightsBoneAverage>& averages) const noexcept {
    struct Sum {
        double weight = 0.0;
        uint32 count = 0;
    };

    averages.Clear();
    Array<Sum> sums(context_->GetAllocator());
    if (auto sized = sums.TryResize(context_->Bones()->bones.Size()); !sized) {
        return sized;
    }

    for (const uint32 vertex : selector_.Vertices()) {
        for (const EditedBoneWeight& item : painter_.Weights()[vertex].Items()) {
            if (item.bone < sums.Size()) {
                sums[item.bone].weight += item.weight;
                ++sums[item.bone].count;
            }
        }
    }

    for (usize bone = 0; bone < sums.Size(); ++bone) {
        const Sum& sum = sums[bone];
        if (sum.count == 0) {
            continue;
        }

        if (auto added = averages.TryPushBack(
                {.bone = static_cast<uint32>(bone),
                 .weight = static_cast<float>(sum.weight / static_cast<double>(sum.count))});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> EditSkinWeightsTool::ReadBoneName(uint32 bone, String& name) const noexcept {
    const BoneHierarchy& hierarchy = *context_->Bones();
    NamePool* const pool = context_->Objects().Names();
    if (pool == nullptr || bone >= hierarchy.bones.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const auto lease = pool->Acquire(hierarchy.bones[bone].name);
    return lease ? name.TryAssign(lease.Value().View()) : Result<void>::Failure(lease.Error());
}

} // namespace rocks::editor
