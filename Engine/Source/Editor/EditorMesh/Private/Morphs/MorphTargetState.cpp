#include "MorphTargetState.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/NameText.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshTools/Import/MorphTargetImport.h>
#include <Object/ObjectRegistry.h>
#include <SkeletonView/PoolNames.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

namespace morph_target_state_file {

namespace {

Result<void> CollectFiles(const SkeletalMesh& mesh, Array<MorphTargetFile>& out) noexcept {
    for (uint32 lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        for (const SkeletalMeshMorphFile& known : mesh.sourceLods[lod].morphFiles) {
            MorphTargetFile file(out.GetAllocator());
            file.target = known.morph;
            file.lod = lod;
            if (auto copied = file.path.TryAssign(known.file.path.View()); !copied) {
                return copied;
            }

            if (auto added = out.TryPushBack(Move(file)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

bool SameFiles(const Array<MorphTargetFile>& left, const Array<MorphTargetFile>& right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index].target == right[index].target && left[index].lod == right[index].lod &&
               left[index].path.View() == right[index].path.View();
    }

    return same;
}

} // namespace

} // namespace morph_target_state_file

using namespace morph_target_state_file;

MorphTargetState::MorphTargetState(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), files_(allocator), drawn_(allocator),
      targets_(allocator), weights_(allocator), targetsChanged_(allocator),
      weightsChanged_(allocator) {
}

MorphTargetState::~MorphTargetState() noexcept {
    Release();
}

Result<void> MorphTargetState::Start(const StartArgs& args) noexcept {
    if (args.document == nullptr || args.mesh.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (document_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto listening = args.document->AddListener(*this); !listening) {
        return listening;
    }

    document_ = args.document;
    names_ = args.document->History().Registry().Names();
    mesh_ = args.mesh;
    Refresh();
    return Result<void>::Success();
}

void MorphTargetState::Release() noexcept {
    if (document_ == nullptr) {
        return;
    }

    document_->RemoveListener(*this);
    document_ = nullptr;
    names_ = nullptr;
    mesh_ = {};
}

// ---- 목록 ----

const MorphTargetInfo* MorphTargetState::Find(Name target) const noexcept {
    for (const MorphTargetInfo& info : targets_) {
        if (info.entry.name == target) {
            return &info;
        }
    }

    return nullptr;
}

const MorphTargetFile* MorphTargetState::FindFile(Name target, uint32 lod) const noexcept {
    for (const MorphTargetFile& file : files_) {
        if (file.target == target && file.lod == lod) {
            return &file;
        }
    }

    return nullptr;
}

Result<void> MorphTargetState::AppendName(Name target, String& out) const noexcept {
    if (names_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto text = names_->Acquire(target);
    return text ? out.TryAppend(text.Value().View()) : Result<void>::Failure(text.Error());
}

void MorphTargetState::OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept {
    (void)document;
    (void)revision;
    Refresh();
}

Result<void> MorphTargetState::ReadMesh(Read& out) noexcept {
    if (names_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto mesh =
        document_->History().Registry().Resolve<SkeletalMesh>(document_->History().Access(), mesh_);
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    const auto value = mesh.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const SkeletalMesh& from = *value.Value();
    for (uint32 lod = 0; lod < math::Min<usize>(from.sourceLods.Size(), SkeletalMeshMaxLods);
         ++lod) {
        out.sourceLods |= FindMorphTargetBase(from, lod).source != nullptr ? 1u << lod : 0u;
    }

    if (auto read = CollectMorphTargets(from, *names_, out.entries); !read) {
        return read;
    }

    return CollectFiles(from, out.files);
}

void MorphTargetState::Refresh() noexcept {
    Read next(allocator_);
    const auto read = ReadMesh(next);
    if (!read && !readFailed_) {
        Log::Warning(LogEditorMesh, "The morph targets of the mesh could not be read: {Error}",
                     ErrorCodeName(read.Error()));
    }

    readFailed_ = !read;
    if (!read) {
        next = Read(allocator_);
    }

    const bool changed = next.sourceLods != sourceLods_ || !SameFiles(next.files, files_);
    entries_ = Move(next.entries);
    files_ = Move(next.files);
    sourceLods_ = next.sourceLods;
    Rebuild(changed);
    DropLostWeights();
}

Result<void> MorphTargetState::ReadDrawn(const SkinnedMeshShared& mesh,
                                         Array<Drawn>& out) const noexcept {
    if (names_ == nullptr || mesh.names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (usize lod = 0; lod < mesh.lods.Size(); ++lod) {
        for (const SkinnedMorphTarget& morph : mesh.lods[lod].morphTargets) {
            const auto name = FindNameIn(*mesh.names, morph.name, *names_);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            bool known = name.Value().IsNone();
            for (usize index = 0; !known && index < out.Size(); ++index) {
                known = out[index].target == name.Value();
            }

            if (known) {
                continue;
            }

            const Optional<uint32> vertices =
                lod == 0 ? Optional<uint32>(morph.deltaCount) : Optional<uint32>();
            if (auto added = out.TryPushBack({.target = name.Value(), .vertices = vertices});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void MorphTargetState::ShowMesh(const SkinnedMeshShared& mesh) noexcept {
    Array<Drawn> next(allocator_);
    if (auto read = ReadDrawn(mesh, next); !read) {
        Log::Warning(LogEditorMesh, "The morph targets of the preview could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        next.Clear();
    }

    drawn_ = Move(next);
    Rebuild(false);
}

void MorphTargetState::Rebuild(bool changed) noexcept {
    Array<MorphTargetInfo> next(allocator_);
    if (auto reserved = next.TryReserve(entries_.Size()); !reserved) {
        Log::Warning(LogEditorMesh, "The morph targets could not be listed: {Error}",
                     ErrorCodeName(reserved.Error()));
        return;
    }

    for (const MorphTargetEntry& entry : entries_) {
        MorphTargetInfo info{.entry = entry};
        for (const Drawn& drawn : drawn_) {
            if (drawn.target == entry.name) {
                info.drawn = true;
                info.vertices = drawn.vertices;
                break;
            }
        }

        (void)next.TryPushBack(info);
    }

    bool same = next.Size() == targets_.Size();
    for (usize index = 0; same && index < next.Size(); ++index) {
        // 대소문자만 바뀐 이름은 같은 이름이지만 보이는 글이 다르다.
        same = next[index] == targets_[index] &&
               IsSameNameText(next[index].entry.name, targets_[index].entry.name);
    }

    if (!same || changed) {
        targets_ = Move(next);
        targetsChanged_.Broadcast();
    }
}

// ---- 가중치 ----

float MorphTargetState::MaxWeight() noexcept {
    return SkeletalMeshComponent::MaxMorphBlendWeight();
}

void MorphTargetState::NotifyWeights() noexcept {
    ++weightsRevision_;
    weightsChanged_.Broadcast();
}

void MorphTargetState::DropLostWeights() noexcept {
    bool dropped = false;
    for (usize index = weights_.View().Size(); index > 0; --index) {
        const Name target = weights_.View()[index - 1].target;
        if (Find(target) == nullptr) {
            dropped = weights_.Remove(Span<const Name>(&target, 1)) || dropped;
        }
    }

    if (dropped) {
        NotifyWeights();
    }
}

void MorphTargetState::SetWeight(Span<const Name> targets, float weight) noexcept {
    Array<Name> known(allocator_);
    auto ready = known.TryReserve(targets.Size());
    for (usize index = 0; ready && index < targets.Size(); ++index) {
        if (Find(targets[index]) != nullptr) {
            (void)known.TryPushBack(targets[index]);
        }
    }

    const float limit = MaxWeight();
    const Array<Name>& writes = known;
    const auto set = ready ? weights_.Set(writes.View(), math::Clamp(weight, -limit, limit))
                           : Result<bool>::Failure(ready.Error());
    if (!set) {
        Log::Warning(LogEditorMesh, "The morph target weights could not be set: {Error}",
                     ErrorCodeName(set.Error()));
    } else if (set.Value()) {
        NotifyWeights();
    }
}

void MorphTargetState::SetAutomatic(Span<const Name> targets, bool automatic) noexcept {
    if (automatic) {
        if (weights_.Remove(targets)) {
            NotifyWeights();
        }

        return;
    }

    Array<Name> plain(allocator_);
    if (auto reserved = plain.TryReserve(targets.Size()); !reserved) {
        Log::Warning(LogEditorMesh, "The morph target weights could not be set: {Error}",
                     ErrorCodeName(reserved.Error()));
        return;
    }

    for (const Name target : targets) {
        if (!weights_.Find(target).HasValue()) {
            (void)plain.TryPushBack(target);
        }
    }

    // Auto인 morph는 0으로 보인다.
    const Array<Name>& writes = plain;
    SetWeight(writes.View(), 0.0f);
}

void MorphTargetState::ClearWeights() noexcept {
    if (!weights_.View().IsEmpty()) {
        weights_ = MorphTargetWeights(allocator_);
        NotifyWeights();
    }
}

Result<void> MorphTargetState::WriteTo(SkeletalMeshComponent& component) noexcept {
    const SkinnedMeshShared* const mesh = component.LoadedSkinnedMesh();
    if (mesh == nullptr || mesh->names == nullptr || names_ == nullptr ||
        (mesh->generation == writtenGeneration_ && weightsRevision_ == writtenRevision_)) {
        return Result<void>::Success();
    }

    component.ClearMorphTargets();
    for (const MorphTargetWeight& value : weights_.View()) {
        const auto name = FindNameIn(*names_, value.target, *mesh->names);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (name.Value().IsNone()) {
            continue;
        }

        // 0도 덮어쓴 값이다. 재생하는 커브를 누른다.
        if (auto set = component.SetMorphTarget(name.Value(), value.weight, false); !set) {
            return set;
        }
    }

    writtenGeneration_ = mesh->generation;
    writtenRevision_ = weightsRevision_;
    return Result<void>::Success();
}

} // namespace rocks::editor
