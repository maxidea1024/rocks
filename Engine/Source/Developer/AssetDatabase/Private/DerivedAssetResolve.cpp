#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/DerivedAsset.h>
#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

// 색인의 파생 에셋 풀기다(Docs/Design/AssetSystem 23.4절).
namespace rocks {

namespace {

constexpr LogCategory LogDerivedAssets{"DerivedAssets"};
// 가상 항목의 내용 해시 도메인이다(형식을 바꾸면 판을 올린다).
constexpr StringView DerivedContentDomain = "Rocks.DerivedAssetContent.v1";
constexpr usize DerivedPathInlineBytes = 128;
constexpr usize DerivedU32Bytes = 4;

void HashDerivedU32(ContentHasher& hasher, uint32 value) noexcept {
    const uint8 bytes[DerivedU32Bytes] = {static_cast<uint8>(value), static_cast<uint8>(value >> 8),
                                          static_cast<uint8>(value >> 16),
                                          static_cast<uint8>(value >> 24)};
    hasher.Update(bytes);
}

void HashDerivedText(ContentHasher& hasher, StringView text) noexcept {
    HashDerivedU32(hasher, static_cast<uint32>(text.ByteCount()));
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

// 파일이 없는 항목의 내용 해시다. 쿠킹 키가 이것으로 생성기 판과 레시피를 담는다.
ContentHash DerivedContentHash(const DerivedAssetRecipeView& recipe, uint32 version) noexcept {
    ContentHasher hasher;
    HashDerivedText(hasher, DerivedContentDomain);
    HashDerivedText(hasher, recipe.generator);
    HashDerivedU32(hasher, version);
    hasher.Update(GuidBytes(recipe.source.value).View());
    HashDerivedText(hasher, recipe.value);
    return hasher.Finish();
}

// 디스크 항목(같은 id 둘 포함)이 id를 쓰는가다.
bool IsDiskAssetId(const AssetIndex& index, AssetId id) noexcept {
    auto found = index.FindById(id);
    return found ? !found.Value()->derived : found.Error() == ErrorCode::AlreadyExists;
}

bool DerivedDependencyLess(const PackageDependencyEntry& left,
                           const PackageDependencyEntry& right) noexcept {
    return left.asset == right.asset
               ? static_cast<uint32>(left.kind) < static_cast<uint32>(right.kind)
               : GuidLess(left.asset.value, right.asset.value);
}

bool DerivedTagLess(const PackageTag& left, const PackageTag& right) noexcept {
    const int keys = StringView::CompareBytes(left.key.View(), right.key.View());
    return keys != 0 ? keys < 0
                     : StringView::CompareBytes(left.value.View(), right.value.View()) < 0;
}

// 색인 항목의 규칙대로 의존과 태그를 정렬하고 중복을 없앤다. export 타입은 대표 타입을 더한다.
Result<void> NormalizeDescription(DerivedAssetDescription& description,
                                  AssetIndexEntry& entry) noexcept {
    entry.type = description.type;
    if (auto pushed = description.exportTypes.TryPushBack(description.type); !pushed) {
        return pushed;
    }

    algo::Sort(description.exportTypes.View(),
               [](TypeId left, TypeId right) noexcept { return GuidLess(left, right); });
    for (TypeId type : description.exportTypes) {
        if (const usize count = entry.exportTypes.Size();
            count > 0 && entry.exportTypes[count - 1] == type) {
            continue;
        }

        if (auto pushed = entry.exportTypes.TryPushBack(type); !pushed) {
            return pushed;
        }
    }

    algo::Sort(description.dependencies.View(), DerivedDependencyLess);
    for (const PackageDependencyEntry& dependency : description.dependencies) {
        if (const usize count = entry.dependencies.Size();
            count > 0 && entry.dependencies[count - 1].asset == dependency.asset &&
            entry.dependencies[count - 1].kind == dependency.kind) {
            continue;
        }

        if (auto pushed = entry.dependencies.TryPushBack(dependency); !pushed) {
            return pushed;
        }
    }

    algo::Sort(description.tags.View(), DerivedTagLess);
    for (PackageTag& tag : description.tags) {
        if (const usize count = entry.tags.Size();
            count > 0 && entry.tags[count - 1].key.View() == tag.key.View() &&
            entry.tags[count - 1].value.View() == tag.value.View()) {
            continue;
        }

        if (auto pushed = entry.tags.TryPushBack(Move(tag)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 레시피를 풀어 problem을 정하고, 풀리면 entry(비어 있다)를 채운다. 레시피는 규칙을 지킨 것이다.
Result<DerivedAssetProblem> DescribeRecipe(Allocator& allocator, const AssetIndex& index,
                                           const DerivedAssetGeneratorTable& generators,
                                           const DerivedAssetRecipeView& recipe, AssetId id,
                                           AssetIndexEntry& entry) noexcept {
    using Out = DerivedAssetProblem;
    const DerivedAssetGenerator* generator = generators.Find(recipe.generator);
    if (generator == nullptr) {
        return Result<Out>::Success(Out::UnknownGenerator);
    }

    DerivedAssetDescription description(allocator);
    if (auto described = generator->Describe(recipe, description); !described) {
        return described.Error() == ErrorCode::OutOfMemory
                   ? Result<Out>::Failure(described.Error())
                   : Result<Out>::Success(Out::RejectedValue);
    }

    if (IsDiskAssetId(index, id)) {
        return Result<Out>::Success(Out::IdCollision);
    }

    entry.id = id;
    entry.derived = true;
    entry.contentHash = DerivedContentHash(recipe, generator->Version());
    entry.hasContentHash = true;
    StringBuilder<DerivedPathInlineBytes> path(allocator);
    if (auto written = path.TryAppendFormat("/Derived/{}/{}", recipe.generator, id); !written) {
        return Result<Out>::Failure(written.Error());
    }

    if (auto assigned = entry.path.TryAssign(path.View()); !assigned) {
        return Result<Out>::Failure(assigned.Error());
    }

    // 비교 키는 앞의 '/'를 뺀 소문자다(LogicalPath와 같은 꼴 — 생성기 이름은 ASCII다).
    if (auto assigned = entry.key.TryAssign(path.View().SliceBytes(1, path.View().ByteCount() - 1));
        !assigned) {
        return Result<Out>::Failure(assigned.Error());
    }

    entry.key.ToLowerAscii();
    if (auto normalized = NormalizeDescription(description, entry); !normalized) {
        return Result<Out>::Failure(normalized.Error());
    }

    return Result<Out>::Success(Out::None);
}

// 풀기 한 번의 상태다.
class DerivedAssetResolver {
public:
    DerivedAssetResolver(Allocator& allocator, AssetIndex& index,
                         const DerivedAssetGeneratorTable& generators) noexcept
        : allocator_(allocator), index_(index), generators_(generators), resolved_(allocator),
          edges_(allocator) {
    }

    Result<void> AddDeclarations(const AssetIndexEntry& entry) noexcept {
        for (const PackageTag& tag : entry.tags) {
            if (!IsDerivedAssetTagKey(tag.key.View())) {
                continue;
            }

            if (auto added = AddDeclaration(entry, tag); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddUnsaved(const DerivedAssetRecipeView& recipe) noexcept {
        auto id = DerivedAssetId(recipe);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        auto problem = Add(recipe, id.Value());
        if (!problem) {
            return Result<void>::Failure(problem.Error());
        }

        if (problem.Value() != DerivedAssetProblem::None) {
            Log::Error(LogDerivedAssets,
                       "The unsaved derived asset {Id} of generator {Generator} and source "
                       "{Source} can no longer be resolved",
                       id.Value(), recipe.generator, recipe.source);
        }

        return Result<void>::Success();
    }

    Result<void> Publish() noexcept {
        Array<AssetIndexEntry> entries(allocator_);
        Array<DerivedAssetRecipe> recipes(allocator_);
        if (auto reserved = entries.TryReserve(resolved_.Size()); !reserved) {
            return reserved;
        }

        if (auto reserved = recipes.TryReserve(resolved_.Size()); !reserved) {
            return reserved;
        }

        for (Resolved& item : resolved_) {
            if (item.problem == DerivedAssetProblem::None) {
                (void)entries.TryPushBack(Move(item.entry));
                (void)recipes.TryPushBack(Move(item.recipe));
            }
        }

        algo::Sort(edges_.View(),
                   [](const DerivedAssetEdge& left, const DerivedAssetEdge& right) noexcept {
                       if (!(left.declarer == right.declarer)) {
                           return GuidLess(left.declarer.value, right.declarer.value);
                       }

                       return left.derived == right.derived
                                  ? StringView::CompareBytes(left.tag.View(), right.tag.View()) < 0
                                  : GuidLess(left.derived.value, right.derived.value);
                   });
        index_.SetDerivedAssets(Move(entries), Move(recipes), Move(edges_));
        return Result<void>::Success();
    }

private:
    // 레시피마다 하나다(id 순). 문제가 있는 것도 두어 같은 레시피를 다시 풀지 않는다.
    struct Resolved {
        explicit Resolved(Allocator& allocator) noexcept : entry(allocator), recipe(allocator) {
        }

        AssetId id{};
        DerivedAssetProblem problem = DerivedAssetProblem::None;
        AssetIndexEntry entry;
        DerivedAssetRecipe recipe;
    };

    Result<void> AddDeclaration(const AssetIndexEntry& entry, const PackageTag& tag) noexcept {
        DerivedAssetEdge edge(allocator_);
        edge.declarer = entry.id;
        DerivedAssetRecipe recipe(allocator_);
        auto read = ReadDerivedAssetTag(tag.key.View(), tag.value.View(), recipe);
        if (!read && read.Error() != ErrorCode::CorruptData) {
            return Result<void>::Failure(read.Error());
        }

        if (!read) {
            edge.problem = DerivedAssetProblem::InvalidTag;
        } else {
            auto id = DerivedAssetId(recipe.View());
            if (!id) {
                return Result<void>::Failure(id.Error());
            }

            auto problem = Add(recipe.View(), id.Value());
            if (!problem) {
                return Result<void>::Failure(problem.Error());
            }

            edge.derived = id.Value();
            edge.problem = problem.Value();
        }

        if (edge.problem != DerivedAssetProblem::None) {
            StringBuilder<DerivedPathInlineBytes> text(allocator_);
            if (auto written = text.TryAppendFormat("{}={}", tag.key.View(), tag.value.View());
                !written) {
                return written;
            }

            if (auto assigned = edge.tag.TryAssign(text.View()); !assigned) {
                return assigned;
            }
        }

        return edges_.TryPushBack(Move(edge));
    }

    Result<DerivedAssetProblem> Add(const DerivedAssetRecipeView& recipe, AssetId id) noexcept {
        const usize at =
            algo::LowerBound(resolved_.View(), id, [](const Resolved& item, AssetId key) noexcept {
                return GuidLess(item.id.value, key.value);
            });
        if (at < resolved_.Size() && resolved_[at].id == id) {
            return Result<DerivedAssetProblem>::Success(resolved_[at].problem);
        }

        Resolved item(allocator_);
        item.id = id;
        if (auto assigned = item.recipe.TryAssign(recipe); !assigned) {
            return Result<DerivedAssetProblem>::Failure(assigned.Error());
        }

        auto problem = DescribeRecipe(allocator_, index_, generators_, recipe, id, item.entry);
        if (!problem) {
            return problem;
        }

        item.problem = problem.Value();
        if (auto inserted = resolved_.TryInsert(Move(item), at); !inserted) {
            return Result<DerivedAssetProblem>::Failure(inserted.Error());
        }

        return problem;
    }

    Allocator& allocator_;
    AssetIndex& index_;
    const DerivedAssetGeneratorTable& generators_;
    Array<Resolved> resolved_;
    Array<DerivedAssetEdge> edges_;
};

} // namespace

Result<void> ResolveDerivedAssets(Allocator& allocator, AssetIndex& index,
                                  const DerivedAssetGeneratorTable& generators,
                                  Span<const DerivedAssetRecipeView> extra) noexcept {
    DerivedAssetResolver resolver(allocator, index, generators);
    for (usize at = 0; at < index.Count(); ++at) {
        // 같은 id 둘은 어느 쪽도 쿠킹 대상이 아니다(DuplicateAssetId).
        if (index.At(at).duplicateId) {
            continue;
        }

        if (auto added = resolver.AddDeclarations(index.At(at)); !added) {
            return added;
        }
    }

    for (const DerivedAssetRecipeView& recipe : extra) {
        if (auto added = resolver.AddUnsaved(recipe); !added) {
            return added;
        }
    }

    return resolver.Publish();
}

Result<void> CheckDerivedAsset(Allocator& allocator, const AssetIndex& index,
                               const DerivedAssetGeneratorTable& generators,
                               const DerivedAssetRecipeView& recipe) noexcept {
    auto id = DerivedAssetId(recipe);
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    AssetIndexEntry entry(allocator);
    auto problem = DescribeRecipe(allocator, index, generators, recipe, id.Value(), entry);
    if (!problem) {
        return Result<void>::Failure(problem.Error());
    }

    switch (problem.Value()) {
    case DerivedAssetProblem::None:
        return Result<void>::Success();
    case DerivedAssetProblem::UnknownGenerator:
        return Result<void>::Failure(ErrorCode::NotFound);
    case DerivedAssetProblem::IdCollision:
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    case DerivedAssetProblem::InvalidTag:
    case DerivedAssetProblem::RejectedValue:
        break;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
