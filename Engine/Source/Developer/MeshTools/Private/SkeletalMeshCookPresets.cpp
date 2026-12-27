#include "SkeletalMeshCookPresets.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.generated.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/MeshSectionEditing.h>
#include <MeshTools/SkeletalMeshLodPreset.h>
#include <Object/ObjectRegistry.h>
#include <Object/ValueCopy.h>

#include "MeshCookCommon.h"

// 쿠킹하는 동안 메시에 두는 LOD 설정 에셋의 값이다(Docs/Design/MeshAnimationAssets 6.9.3절 4).
namespace rocks::skeletal_mesh_cook {

namespace {

constexpr LogCategory LogSkeletalMeshPresets{"SkeletalMeshCook"};
// LOD 하나의 원본 자리 수다(source, bakedSource).
constexpr usize SourcesPerLod = 2;

// 원본마다의 묶음 이름이다. 메시를 빌리지 않은 채 원본을 열어 읽는다.
class GroupNames {
public:
    explicit GroupNames(Allocator& allocator) noexcept
        : allocator_(allocator), sources_(allocator), names_(allocator), views_(allocator),
          lods_(allocator) {
    }

    Result<void> Collect(const SkeletalMesh& mesh) noexcept {
        for (const SkeletalMeshSourceLod& lod : mesh.sourceLods) {
            if (!sources_.TryPushBack(lod.hasSource ? &lod.source : nullptr) ||
                !sources_.TryPushBack(lod.hasBakedSource ? &lod.bakedSource : nullptr)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    // 읽지 못한 원본은 이름을 비워 둔다. 그 원본의 섹션은 번호로 짝짓고, 쓰는 원본이면 뒤의 쿠킹
    // 단계가 같은 오류로 실패한다.
    Result<void> Read(PackageBulkSource& bulk, NamePool& names) noexcept {
        for (usize index = 0; index < sources_.Size(); ++index) {
            Array<String> texts(allocator_);
            if (sources_[index] != nullptr) {
                if (auto read = ReadOne(*sources_[index], bulk, names, texts); !read) {
                    if (read.Error() == ErrorCode::OutOfMemory) {
                        return read;
                    }

                    Log::Warning(LogSkeletalMeshPresets,
                                 "The sections of LOD {Lod} are matched by number because its "
                                 "source could not be read: {Error}",
                                 index / SourcesPerLod, ErrorCodeName(read.Error()));
                    texts.Clear();
                }
            }

            if (auto pushed = names_.TryPushBack(Move(texts)); !pushed) {
                return pushed;
            }
        }

        return View();
    }

    Span<const SkeletalLodGroupNames> Lods() const noexcept {
        return lods_.View();
    }

private:
    Result<void> ReadOne(const MeshSourceData& data, PackageBulkSource& bulk, NamePool& names,
                         Array<String>& out) noexcept {
        MeshSource source(allocator_);
        if (auto loaded = source.Load(data, bulk, names, nullptr); !loaded) {
            return loaded;
        }

        Array<StringView> texts(allocator_);
        if (auto read = ReadGroupSlotNames(source, texts); !read) {
            return read;
        }

        for (const StringView text : texts) {
            String copy(allocator_);
            if (!copy.TryAssign(text) || !out.TryPushBack(Move(copy))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    // 이름이 자리를 잡은 뒤에 그 글을 가리킨다.
    Result<void> View() noexcept {
        for (const Array<String>& texts : names_) {
            Array<StringView> views(allocator_);
            for (const String& text : texts) {
                if (auto pushed = views.TryPushBack(text.View()); !pushed) {
                    return pushed;
                }
            }

            if (auto pushed = views_.TryPushBack(Move(views)); !pushed) {
                return pushed;
            }
        }

        for (usize index = 0; index < views_.Size(); index += SourcesPerLod) {
            if (auto pushed = lods_.TryPushBack(
                    {.source = views_[index].View(), .bakedSource = views_[index + 1].View()});
                !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Allocator& allocator_;
    // LOD마다 source, bakedSource 차례다. 메시가 바뀌기 전까지만 쓴다.
    Array<const MeshSourceData*> sources_;
    Array<Array<String>> names_;
    Array<Array<StringView>> views_;
    Array<SkeletalLodGroupNames> lods_;
};

} // namespace

CookPresets::CookPresets(CookContext& context, ObjectHandle mesh) noexcept
    : context_(context), mesh_(mesh), values_(*context.allocator) {
}

Result<void> CookPresets::Copy(const SkeletalMesh& mesh) noexcept {
    Allocator& allocator = *context_.allocator;
    if (auto copied = detail::TryCopyValue(values_.sourceLods, mesh.sourceLods, allocator);
        !copied) {
        return copied;
    }

    if (auto copied = detail::TryCopyValue(values_.sectionInfo, mesh.sectionInfo, allocator);
        !copied) {
        return copied;
    }

    if (auto copied = detail::TryCopyValue(values_.minLod, mesh.minLod, allocator); !copied) {
        return copied;
    }

    for (usize index = 0; index < mesh.clothing.Size(); ++index) {
        ClothValues cloth(allocator);
        cloth.referenceBoneIndex = mesh.clothing[index].referenceBoneIndex;
        if (!cloth.lodMap.TryAppend(mesh.clothing[index].lodMap.View()) ||
            !values_.cloths.TryPushBack(Move(cloth))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

void CookPresets::Swap(SkeletalMesh& mesh) noexcept {
    detail::SwapValues(mesh.sourceLods, values_.sourceLods);
    detail::SwapValues(mesh.sectionInfo, values_.sectionInfo);
    detail::SwapValues(mesh.minLod, values_.minLod);
    for (usize index = 0; index < values_.cloths.Size(); ++index) {
        ClothingData& cloth = mesh.clothing[index];
        detail::SwapValues(cloth.lodMap, values_.cloths[index].lodMap);
        detail::SwapValues(cloth.referenceBoneIndex, values_.cloths[index].referenceBoneIndex);
    }

    swapped_ = !swapped_;
}

Result<void> CookPresets::Apply() noexcept {
    ObjectHandle settings;
    {
        auto borrowed = context_.registry->Resolve<SkeletalMesh>(context_.access, mesh_);
        if (!borrowed) {
            return mesh_cook::CookFail(context_, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return mesh_cook::CookFail(context_, AssetDiagnosticCode::None, value.Error());
        }

        settings = value.Value()->lodSettings.Handle();
    }

    if (settings.IsNull()) {
        return Result<void>::Success();
    }

    auto applied = ApplyValues(settings);
    if (applied) {
        return applied;
    }

    // 되돌리지 못한 까닭은 Restore가 로그에 남긴다. 먼저 난 오류를 돌려준다.
    (void)Restore();
    return mesh_cook::CookFail(context_, AssetDiagnosticCode::None, applied.Error());
}

Result<void> CookPresets::ApplyValues(ObjectHandle settings) noexcept {
    ObjectRegistry& registry = *context_.registry;
    NamePool* names = registry.Names();
    if (names == nullptr || context_.bulkSource == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowedSettings = registry.Resolve<SkeletalMeshLodSettings>(context_.access, settings);
    if (!borrowedSettings) {
        return Result<void>::Failure(borrowedSettings.Error());
    }

    auto presets = borrowedSettings.Value().Get();
    if (!presets) {
        return Result<void>::Failure(presets.Error());
    }

    // 섹션 번호로 적은 값은 축소 설정이 바뀔 때만 옮긴다. 메시의 값이 새것이면 원본을 열지 않는다.
    GroupNames groups(*context_.allocator);
    bool regroups = false;
    {
        auto borrowed = registry.Resolve<SkeletalMesh>(context_.access, mesh_);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const SkeletalMesh& mesh = *value.Value();
        if (auto copied = Copy(mesh); !copied) {
            return copied;
        }

        regroups = SkeletalMeshLodPresetsChangeReduction(mesh, *presets.Value());
        if (regroups) {
            if (auto collected = groups.Collect(mesh); !collected) {
                return collected;
            }
        }
    }

    if (regroups) {
        if (auto read = groups.Read(*context_.bulkSource, *names); !read) {
            return read;
        }
    }

    auto borrowed = registry.ResolveForWrite<SkeletalMesh>(context_.access, mesh_);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    // 사본을 메시에 두고 고친다. 원래 값은 values_가 갖는다.
    SkeletalMesh& mesh = *value.Value();
    Swap(mesh);
    Array<LostClothBinding> lost(*context_.allocator);
    auto applied = ApplySkeletalMeshLodPresets(mesh, *presets.Value(), groups.Lods(), lost);
    if (!applied) {
        return Result<void>::Failure(applied.Error());
    }

    for (const LostClothBinding& binding : lost) {
        const auto name = names->Acquire(mesh.clothing[binding.cloth].name);
        Log::Warning(LogSkeletalMeshPresets,
                     "The LOD settings asset changes the source of LOD {Lod}, and the section of "
                     "cloth {Cloth} is not in the new source; the cloth is not cooked on that LOD",
                     binding.lod, name ? name.Value().View() : StringView("<unknown>"));
    }

    return Result<void>::Success();
}

Result<void> CookPresets::Restore() noexcept {
    if (!swapped_) {
        return Result<void>::Success();
    }

    auto borrowed = context_.registry->ResolveForWrite<SkeletalMesh>(context_.access, mesh_);
    auto value =
        borrowed ? borrowed.Value().Get() : Result<SkeletalMesh*>::Failure(borrowed.Error());
    if (!value) {
        Log::Error(LogSkeletalMeshPresets,
                   "The LOD values of the editor skeletal mesh could not be restored after the "
                   "cook ({Error}); the object keeps the values of its LOD settings asset",
                   ErrorCodeName(value.Error()));
        return Result<void>::Failure(value.Error());
    }

    Swap(*value.Value());
    return Result<void>::Success();
}

} // namespace rocks::skeletal_mesh_cook
