#include <MeshTools/MorphTargetEditing.h>

#include "SkeletalMeshLodChoice.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSourceData.h>
#include <MeshSource/MeshSourceTypes.h>
#include <Object/NameField.h>

namespace rocks {

namespace morph_target_editing_file {

namespace {

static_assert(SkeletalMeshMaxLods <= 32, "MorphTargetEntry::lods holds one bit per LOD");

// 속성 record가 morph target의 것이면 그 이름이고, 아니면 빈 글이다. text는 record의 이름이다.
StringView MorphNameOf(const MeshAttributeRecord& record, StringView text) noexcept {
    StringView prefix;
    if (record.element == MeshElement::Vertex &&
        MatchesMeshAttributePrefix(text, MeshAttributeName::MorphPrefix)) {
        prefix = MeshAttributeName::MorphPrefix;
    } else if (record.element == MeshElement::Corner &&
               MatchesMeshAttributePrefix(text, MeshAttributeName::MorphNormalPrefix)) {
        prefix = MeshAttributeName::MorphNormalPrefix;
    }

    return prefix.IsEmpty()
               ? StringView()
               : text.SliceBytes(prefix.ByteCount(), text.ByteCount() - prefix.ByteCount());
}

Result<void> CollectFrom(const MeshSourceData& source, uint32 lod, NamePool& names,
                         Array<MorphTargetEntry>& out, usize first) noexcept {
    for (const MeshAttributeRecord& record : source.attributes) {
        const auto text = names.Acquire(record.name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        const StringView morph = MorphNameOf(record, text.Value().View());
        if (morph.IsEmpty()) {
            continue;
        }

        const auto name = names.TryIntern(morph);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        usize index = first;
        while (index < out.Size() && out[index].name != name.Value()) {
            ++index;
        }

        if (index == out.Size()) {
            if (auto added = out.TryPushBack({.name = name.Value()}); !added) {
                return added;
            }
        }

        out[index].lods |= 1u << lod;
    }

    return Result<void>::Success();
}

// record가 target의 속성인지다. 읽은 이름을 pool에 더하지 않는다:
// 찾는 morph는 이미 pool에 있으므로, 없는 이름은 다른 morph다.
Result<bool> IsMorphRecord(const MeshAttributeRecord& record, NamePool& names,
                           Name target) noexcept {
    const auto text = names.Acquire(record.name);
    if (!text) {
        return Result<bool>::Failure(text.Error());
    }

    const StringView morph = MorphNameOf(record, text.Value().View());
    if (morph.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    const auto found = names.TryFind(morph);
    if (!found && found.Error() != ErrorCode::NotFound) {
        return Result<bool>::Failure(found.Error());
    }

    return Result<bool>::Success(found && found.Value() == target);
}

// 모든 원본과 baked에 fn(원본)을 부른다.
template <class Mesh, class Fn>
Result<void> ForEachMorphSource(Mesh& mesh, Fn&& fn) noexcept {
    for (auto& lod : mesh.sourceLods) {
        if (auto done = fn(lod.source); !done) {
            return done;
        }

        if (auto done = fn(lod.bakedSource); !done) {
            return done;
        }
    }

    return Result<void>::Success();
}

// 왼쪽이 저장 차례(요소, 이름의 UTF-8 byte)에서 뒤인지다.
Result<bool> IsAfter(const MeshAttributeRecord& left, const MeshAttributeRecord& right,
                     NamePool& names) noexcept {
    if (left.element != right.element) {
        return Result<bool>::Success(static_cast<uint8>(left.element) >
                                     static_cast<uint8>(right.element));
    }

    const auto leftText = names.Acquire(left.name);
    const auto rightText = names.Acquire(right.name);
    if (!leftText || !rightText) {
        return Result<bool>::Failure(!leftText ? leftText.Error() : rightText.Error());
    }

    return Result<bool>::Success(
        StringView::CompareBytes(leftText.Value().View(), rightText.Value().View()) > 0);
}

// 나머지가 차례대로인 records에서 index번 record를 제자리로 옮긴다.
Result<void> SettleRecord(Array<MeshAttributeRecord>& records, usize index,
                          NamePool& names) noexcept {
    const auto step = [&](usize first) noexcept -> Result<bool> {
        auto after = IsAfter(records[first], records[first + 1], names);
        if (after && after.Value()) {
            MeshAttributeRecord later = Move(records[first]);
            records[first] = Move(records[first + 1]);
            records[first + 1] = Move(later);
        }

        return after;
    };
    while (index > 0) {
        const auto moved = step(index - 1);
        if (!moved) {
            return Result<void>::Failure(moved.Error());
        }

        if (!moved.Value()) {
            break;
        }

        --index;
    }

    while (index + 1 < records.Size()) {
        const auto moved = step(index);
        if (!moved) {
            return Result<void>::Failure(moved.Error());
        }

        if (!moved.Value()) {
            break;
        }

        ++index;
    }

    return Result<void>::Success();
}

// prefix + name인 속성 이름이다.
Result<Name> AttributeNameOf(Allocator& allocator, StringView prefix, StringView name,
                             NamePool& names) noexcept {
    String text(allocator);
    auto built = text.TryAssign(prefix);
    if (built) {
        built = text.TryAppend(name);
    }

    return built ? names.TryIntern(text.View()) : Result<Name>::Failure(built.Error());
}

} // namespace

} // namespace morph_target_editing_file

using namespace morph_target_editing_file;

Result<void> CollectMorphTargets(const SkeletalMesh& mesh, NamePool& names,
                                 Array<MorphTargetEntry>& out) noexcept {
    const usize first = out.Size();
    for (uint32 lod = 0; lod < mesh.sourceLods.Size() && lod < SkeletalMeshMaxLods; ++lod) {
        const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
        if (!choice.hasInput) {
            continue;
        }

        if (auto collected = CollectFrom(*choice.data, lod, names, out, first); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<bool> HasMorphTarget(const SkeletalMesh& mesh, NamePool& names, Name target) noexcept {
    bool found = false;
    const auto searched =
        ForEachMorphSource(mesh, [&](const MeshSourceData& source) noexcept -> Result<void> {
            for (usize index = 0; !found && index < source.attributes.Size(); ++index) {
                const auto same = IsMorphRecord(source.attributes[index], names, target);
                if (!same) {
                    return Result<void>::Failure(same.Error());
                }

                found = same.Value();
            }

            return Result<void>::Success();
        });
    return searched ? Result<bool>::Success(found) : Result<bool>::Failure(searched.Error());
}

Result<void> ValidateMorphTargetName(const SkeletalMesh& mesh, StringView name) noexcept {
    if (NameTextEquals(name, "")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 두 접두사 가운데 긴 쪽이 되면 짧은 쪽도 된다.
    Allocator& allocator = mesh.sourceLods.GetAllocator();
    String text(allocator);
    auto valid = text.TryAssign(MeshAttributeName::MorphNormalPrefix);
    if (valid) {
        valid = text.TryAppend(name);
    }

    if (valid) {
        valid = ValidateNameFieldText(text.View(), allocator);
    }

    return valid;
}

Result<void> RenameMorphTarget(SkeletalMesh& mesh, NamePool& names, Name target,
                               StringView to) noexcept {
    if (auto valid = ValidateMorphTargetName(mesh, to); !valid) {
        return valid;
    }

    const auto renamed = names.TryIntern(to);
    if (!renamed || renamed.Value().IsNone() || target.IsNone()) {
        return Result<void>::Failure(!renamed ? renamed.Error() : ErrorCode::InvalidArgument);
    }

    const auto exists = HasMorphTarget(mesh, names, target);
    const auto used = renamed.Value() == target ? Result<bool>::Success(false)
                                                : HasMorphTarget(mesh, names, renamed.Value());
    if (!exists || !used) {
        return Result<void>::Failure(!exists ? exists.Error() : used.Error());
    }

    if (!exists.Value() || used.Value()) {
        return Result<void>::Failure(used.Value() ? ErrorCode::AlreadyExists : ErrorCode::NotFound);
    }

    Allocator& allocator = mesh.sourceLods.GetAllocator();
    const auto vertex = AttributeNameOf(allocator, MeshAttributeName::MorphPrefix, to, names);
    const auto corner = AttributeNameOf(allocator, MeshAttributeName::MorphNormalPrefix, to, names);
    if (!vertex || !corner) {
        return Result<void>::Failure(!vertex ? vertex.Error() : corner.Error());
    }

    for (SkeletalMeshSourceLod& lod : mesh.sourceLods) {
        for (SkeletalMeshMorphFile& entry : lod.morphFiles) {
            if (entry.morph == target) {
                entry.morph = renamed.Value();
            }
        }
    }

    return ForEachMorphSource(mesh, [&](MeshSourceData& source) noexcept -> Result<void> {
        // 요소마다 하나뿐이다. 옮긴 record는 같은 요소 안에 남는다.
        for (const MeshElement element : {MeshElement::Vertex, MeshElement::Corner}) {
            for (usize index = 0; index < source.attributes.Size(); ++index) {
                MeshAttributeRecord& record = source.attributes[index];
                if (record.element != element) {
                    continue;
                }

                const auto same = IsMorphRecord(record, names, target);
                if (!same) {
                    return Result<void>::Failure(same.Error());
                }

                if (same.Value()) {
                    record.name = element == MeshElement::Vertex ? vertex.Value() : corner.Value();
                    if (auto settled = SettleRecord(source.attributes, index, names); !settled) {
                        return settled;
                    }

                    break;
                }
            }
        }

        return Result<void>::Success();
    });
}

Result<void> RemoveMorphTargets(SkeletalMesh& mesh, NamePool& names,
                                Span<const Name> targets) noexcept {
    for (SkeletalMeshSourceLod& lod : mesh.sourceLods) {
        for (usize index = lod.morphFiles.Size(); index > 0; --index) {
            for (const Name& target : targets) {
                if (lod.morphFiles[index - 1].morph == target) {
                    (void)lod.morphFiles.TryRemoveAt(index - 1);
                    break;
                }
            }
        }
    }

    return ForEachMorphSource(mesh, [&](MeshSourceData& source) noexcept -> Result<void> {
        for (usize index = source.attributes.Size(); index > 0; --index) {
            bool removed = false;
            for (usize target = 0; !removed && target < targets.Size(); ++target) {
                const auto same =
                    IsMorphRecord(source.attributes[index - 1], names, targets[target]);
                if (!same) {
                    return Result<void>::Failure(same.Error());
                }

                removed = same.Value();
            }

            if (removed) {
                if (auto erased = source.attributes.TryRemoveAt(index - 1); !erased) {
                    return erased;
                }
            }
        }

        return Result<void>::Success();
    });
}

} // namespace rocks
