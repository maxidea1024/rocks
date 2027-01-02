#include <Base/Compiler.h>
#include <Plume/PlumeRefreshFromMaterialCollection.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeMaterialCandidates.h"

#include <Core/Error.h>
#include <Core/Math/Vector4.h>
#include <Core/Text/String.h>
#include <Material/ParameterCollectionFlatten.h>
#include <Platform/Memory.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeStoredParameterCheck.h>
#include <Plume/PlumeTypeId.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

// 펼친 목록 번호 index의 기본값이다(scalar는 칸의 성분, vector는 칸 전체).
void RefreshDefault(const FlattenedParameterCollection& material, int32 index,
                    float (&out)[4]) noexcept {
    const material::MaterialCollectionEntry& entry = material.entries[static_cast<usize>(index)];
    const Vec4 value = material.vectors[entry.vector];
    const float components[4] = {value.x, value.y, value.z, value.w};
    if (entry.component == material::MaterialCollectionWholeVector) {
        for (usize component = 0; component < 4; ++component) {
            out[component] = components[component];
        }

        return;
    }

    out[0] = components[entry.component];
}

// stored의 값 byte를 type·값으로 맞춘다.
Result<void> RefreshWrite(PlumeStoredParameter& stored, PlumeTypeId type,
                          const float (&value)[4]) noexcept {
    const usize bytes = PlumeStoredValueBytes(type);
    if (auto sized = stored.value.TryResize(bytes); !sized) {
        return sized;
    }

    platform::MemoryCopy(stored.value.Data(), value, bytes);
    return Result<void>::Success();
}

} // namespace

Result<void> PlumeRefreshFromMaterialCollection(PlumeParameterCollection& collection,
                                                const FlattenedParameterCollection& material,
                                                NamePool& names,
                                                Array<PlumeMaterialLinkIssue>& issues) noexcept {
    issues.Clear();
    if (collection.collectionNamespace.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto space = names.Acquire(collection.collectionNamespace);
    if (!space) {
        return Result<void>::Failure(space.Error());
    }

    Array<PlumeMaterialCandidate> candidates(issues.GetAllocator());
    if (auto gathered = PlumeGatherMaterialCandidates(material, candidates); !gathered) {
        return gathered;
    }

    String full(issues.GetAllocator());
    for (const PlumeMaterialCandidate& candidate : candidates) {
        const bool vector = candidate.scalar < 0;
        const int32 source = vector ? candidate.vector : candidate.scalar;
        const PlumeTypeId type = vector ? PlumeTypes::Color : PlumeTypes::Float;
        auto text = names.Acquire(candidate.name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        full.Clear();
        if (auto appended = full.TryAppend("NPC."); !appended) {
            return appended;
        }

        if (auto appended = full.TryAppend(space.Value().View()); !appended) {
            return appended;
        }

        if (auto appended = full.TryAppend("."); !appended) {
            return appended;
        }

        if (auto appended = full.TryAppend(text.Value().View()); !appended) {
            return appended;
        }

        auto fullName = names.TryIntern(full.View());
        if (!fullName) {
            return Result<void>::Failure(fullName.Error());
        }

        float value[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        RefreshDefault(material, source, value);
        PlumeStoredParameter* found = nullptr;
        int32 foundIndex = -1;
        for (usize index = 0; index < collection.parameters.Size(); ++index) {
            if (collection.parameters[index].name == fullName.Value()) {
                found = &collection.parameters[index];
                foundIndex = static_cast<int32>(index);
                break;
            }
        }

        if (found != nullptr) {
            auto typeText = names.Acquire(found->type);
            if (!typeText) {
                return Result<void>::Failure(typeText.Error());
            }

            auto foundType = PlumeTypeRegistry::Find(typeText.Value().View());
            if (!foundType || foundType.Value() != type || found->isStatic) {
                if (auto noted = issues.TryPushBack(
                        PlumeMaterialLinkIssue{PlumeMaterialLinkIssueKind::TypeMismatch,
                                               candidate.name, vector, foundIndex});
                    !noted) {
                    return noted;
                }

                continue;
            }

            if (auto written = RefreshWrite(*found, type, value); !written) {
                return written;
            }
        } else {
            auto typeName = names.TryIntern(PlumeTypeRegistry::Name(type));
            if (!typeName) {
                return Result<void>::Failure(typeName.Error());
            }

            auto added = collection.parameters.TryEmplaceBack(collection.parameters.GetAllocator());
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            PlumeStoredParameter& stored = *added.Value();
            stored.name = fullName.Value();
            stored.type = typeName.Value();
            if (auto written = RefreshWrite(stored, type, value); !written) {
                return written;
            }
        }

        if (candidate.scalar >= 0 && candidate.vector >= 0) {
            if (auto noted = issues.TryPushBack(PlumeMaterialLinkIssue{
                    PlumeMaterialLinkIssueKind::BothKinds, candidate.name, false, foundIndex});
                !noted) {
                return noted;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif
