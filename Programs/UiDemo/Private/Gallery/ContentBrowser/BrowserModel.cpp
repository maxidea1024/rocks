#include "BrowserModel.h"

#include "../SampleNames.h"

#include <Core/Algorithms.h>

namespace rocks::ui::gallery {

namespace {

// UE AssetViewUtils 이름 검사 문구다(1190·1519·1560행). 자산 빈 이름·구분자 문구는 Rocks다.
constexpr StringView FolderBlankError = "Please provide a name for this folder.";
constexpr StringView AssetBlankError = "Please provide a name for this asset.";
constexpr StringView SeparatorError = "Names cannot contain / or \\.";
constexpr StringView BrowserFolderExistsError =
    "A folder already exists at this location with this name.";
constexpr StringView RootLabel = "All";
constexpr StringView ContentLabel = "Content";
// Content 폴더의 마운트 경로다(UE /Game).
constexpr StringView ContentMount = "/Game";
constexpr uint32 FirstNameSuffix = 1;

} // namespace

BrowserModel::BrowserModel(Allocator& allocator) noexcept
    : allocator_(allocator), items_(allocator) {
}

Result<uint32> BrowserModel::Add(uint32 parent, bool folder, const BrowserAssetType& type,
                                 StringView name, bool dirty) noexcept {
    BrowserItem item(allocator_);
    if (!item.name.TryAssign(name)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    item.id = nextId_;
    item.parent = parent;
    item.order = nextOrder_;
    item.folder = folder;
    item.type = &type;
    item.dirty = dirty;
    if (auto pushed = items_.TryPushBack(Move(item)); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    ++nextId_;
    ++nextOrder_;
    return Result<uint32>::Success(nextId_ - 1);
}

Result<void> BrowserModel::Seed() noexcept {
    if (!items_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    namespace types = browser_types;
    auto root = Add(BrowserNoItem, true, types::Folder, RootLabel, false);
    auto content = root ? Add(root.Value(), true, types::Folder, ContentLabel, false)
                        : Result<uint32>::Failure(root.Error());
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    struct SeedFolder {
        StringView name;
        int32 parent;
    };

    // 26.12절 견본 폴더다(parent는 이 표의 번호, -1이면 Content).
    constexpr SeedFolder folders[] = {{"StarterContent", -1}, {"Materials", 0}, {"Textures", 0},
                                      {"Meshes", 0},          {"Maps", 0},      {"Characters", -1},
                                      {"Audio", -1},          {"Curves", -1},   {"Showcase", -1}};
    constexpr usize FolderCountSeed = sizeof(folders) / sizeof(folders[0]);
    uint32 ids[FolderCountSeed] = {};
    for (usize i = 0; i < FolderCountSeed; ++i) {
        const uint32 parent =
            folders[i].parent < 0 ? content.Value() : ids[static_cast<usize>(folders[i].parent)];
        auto added = Add(parent, true, types::Folder, folders[i].name, false);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        ids[i] = added.Value();
    }

    struct SeedAsset {
        usize folder;
        const BrowserAssetType& type;
        StringView name;
    };

    const SeedAsset assets[] = {
        {1, types::Material, "M_Brick"},
        {1, types::Material, "M_Concrete"},
        {1, types::Material, "M_Marble"},
        {2, types::Texture, "T_Brick"},
        {2, types::Texture, "T_Marble"},
        {2, types::Texture, "T_Noise"},
        {3, types::StaticMesh, "SM_Chair"},
        {3, types::StaticMesh, "SM_Table"},
        {3, types::SkeletalMesh, "SK_Mannequin"},
        {4, types::Level, "StarterMap"},
        {5, types::Prefab, "PF_Character"},
        {6, types::Sound, "S_Footstep"},
        {6, types::Sound, "S_Wind"},
        {7, types::Curve, "C_Falloff"},
        {8, types::Material, "M_Stone"},
        {8, types::MaterialInstance, "MI_Stone_Wet"},
        {8, types::Texture, "T_Stone_BaseColor"},
        {8, types::TextureCube, "TC_Sky"},
        {8, types::RenderTarget, "RT_Portal"},
        {8, types::StaticMesh, "SM_Column"},
        {8, types::SkeletalMesh, "SK_Hero"},
        {8, types::Skeleton, "SKEL_Hero"},
        {8, types::AnimationSequence, "A_Hero_Run"},
        {8, types::AnimationMontage, "AM_Hero_Attack"},
        {8, types::BlendSpace, "BS_Hero_Locomotion"},
        {8, types::AnimationGraph, "AG_Hero"},
        {8, types::PhysicsAsset, "PA_Hero"},
        {8, types::Level, "L_Courtyard"},
        {8, types::Prefab, "PF_Lantern"},
        {8, types::ParticleSystem, "FX_Sparks"},
        {8, types::Sound, "S_Footstep"},
        {8, types::SoundCue, "SC_Footsteps"},
        {8, types::SoundAttenuation, "SA_Ambience"},
        {8, types::Curve, "C_Jump"},
        {8, types::Font, "F_Interface"},
        {8, types::DataTable, "DT_Items"},
        {8, types::DataAsset, "DA_Character"},
        {8, types::UserInterface, "UI_Inventory"},
        {8, types::Timeline, "TL_Door"},
        {8, types::Sequence, "SEQ_Intro"},
        {8, types::Landscape, "LS_Terrain"},
        {8, types::PostProcess, "PP_Interior"},
    };
    for (const SeedAsset& asset : assets) {
        auto added = Add(ids[asset.folder], false, asset.type, asset.name, false);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return SeedEnvironment(content.Value());
}

Result<void> BrowserModel::SeedEnvironment(uint32 content) noexcept {
    namespace types = browser_types;
    struct Series {
        StringView stem;
        const BrowserAssetType& type;
    };
    struct Collection {
        StringView folder;
        Span<const Series> series;
        uint32 variants;
    };

    constexpr Series foliage[] = {{"SM_Fern", types::StaticMesh},
                                  {"SM_Birch", types::StaticMesh},
                                  {"M_Leaves", types::Material},
                                  {"PF_ShrubCluster", types::Prefab}};
    constexpr Series props[] = {{"SM_Crate", types::StaticMesh},
                                {"SM_Lamp", types::StaticMesh},
                                {"M_PaintedMetal", types::Material},
                                {"PF_Workbench", types::Prefab}};
    constexpr Series surfaces[] = {{"M_Granite", types::Material},
                                   {"T_Granite_BaseColor", types::Texture},
                                   {"T_Granite_Normal", types::Texture},
                                   {"T_Granite_Roughness", types::Texture},
                                   {"M_WeatheredWood", types::Material},
                                   {"T_WeatheredWood_BaseColor", types::Texture},
                                   {"T_WeatheredWood_Normal", types::Texture},
                                   {"T_WeatheredWood_Roughness", types::Texture}};
    const Collection collections[] = {
        {"Foliage", foliage, 12}, {"Props", props, 64}, {"Surfaces", surfaces, 256}};

    auto environment = Add(content, true, types::Folder, "Environment", false);
    if (!environment) {
        return Result<void>::Failure(environment.Error());
    }

    StringBuilder<> name(allocator_);
    for (const Collection& collection : collections) {
        auto folder = Add(environment.Value(), true, types::Folder, collection.folder, false);
        if (!folder) {
            return Result<void>::Failure(folder.Error());
        }

        for (uint32 variant = 1; variant <= collection.variants; ++variant) {
            for (const Series& series : collection.series) {
                name.Clear();
                if (auto formatted = name.TryAppendFormat("{}_{:03}", series.stem, variant);
                    !formatted) {
                    return formatted;
                }

                auto added = Add(folder.Value(), false, series.type, name.View(), false);
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }
            }
        }
    }

    return Result<void>::Success();
}

uint32 BrowserModel::RootId() const noexcept {
    return items_.IsEmpty() ? BrowserNoItem : items_[0].id;
}

bool BrowserModel::IsFixed(uint32 id) const noexcept {
    return id == RootId() || id == ContentId();
}

uint32 BrowserModel::ContentId() const noexcept {
    return items_.Size() < 2 ? BrowserNoItem : items_[1].id;
}

Span<const BrowserItem> BrowserModel::Items() const noexcept {
    return items_.View();
}

usize BrowserModel::IndexOf(uint32 id) const noexcept {
    if (id < items_.Size() && items_[id].id == id) {
        return id;
    }

    // ID는 추가할 때마다 증가하며 중간 항목을 지워도 정렬 순서는 유지된다.
    const usize index =
        algo::LowerBound(items_.View(), id, [](const BrowserItem& item, uint32 key) noexcept {
            return item.id < key;
        });
    return index < items_.Size() && items_[index].id == id ? index : items_.Size();
}

const BrowserItem* BrowserModel::Find(uint32 id) const noexcept {
    const usize index = IndexOf(id);
    return index < items_.Size() ? &items_[index] : nullptr;
}

BrowserItem* BrowserModel::FindMutable(uint32 id) noexcept {
    const usize index = IndexOf(id);
    return index < items_.Size() ? &items_[index] : nullptr;
}

uint32 BrowserModel::ParentOf(uint32 id) const noexcept {
    const BrowserItem* item = Find(id);
    return item ? item->parent : BrowserNoItem;
}

bool BrowserModel::IsBelow(uint32 id, uint32 ancestor) const noexcept {
    uint32 current = ParentOf(id);
    for (usize steps = 0; current != BrowserNoItem && steps < items_.Size(); ++steps) {
        if (current == ancestor) {
            return true;
        }

        current = ParentOf(current);
    }

    return false;
}

bool BrowserModel::Precedes(const BrowserItem& a, const BrowserItem& b, BrowserSortColumn column,
                            bool ascending) const noexcept {
    if (a.folder != b.folder) {
        return a.folder;
    }

    int32 compared = 0;
    if (column == BrowserSortColumn::Type) {
        compared = CompareNamesNoCase(a.type->name, b.type->name);
    } else if (column == BrowserSortColumn::Path && (a.folder || a.parent != b.parent)) {
        StringBuilder<> left(allocator_);
        StringBuilder<> right(allocator_);
        if (AppendFolderPath(a.id, left) && AppendFolderPath(b.id, right)) {
            compared = CompareNamesNoCase(left.View(), right.View());
        }
    }

    if (compared == 0) {
        compared = CompareNamesNoCase(a.name.View(), b.name.View());
    }

    if (compared == 0) {
        return a.order < b.order;
    }

    return ascending ? compared < 0 : compared > 0;
}

uint32 BrowserModel::FolderCount(uint32 parent) const noexcept {
    uint32 count = 0;
    for (const BrowserItem& item : items_) {
        count += item.folder && item.parent == parent ? 1u : 0u;
    }

    return count;
}

uint32 BrowserModel::FolderAt(uint32 parent, uint32 index) const noexcept {
    for (const BrowserItem& item : items_) {
        if (!item.folder || item.parent != parent) {
            continue;
        }

        uint32 before = 0;
        for (const BrowserItem& other : items_) {
            if (&other != &item && other.folder && other.parent == parent &&
                Precedes(other, item, BrowserSortColumn::Name, true)) {
                ++before;
            }
        }

        if (before == index) {
            return item.id;
        }
    }

    return BrowserNoItem;
}

Result<void> BrowserModel::PathTo(uint32 id, Array<uint32>& out) const noexcept {
    out.Clear();
    uint32 current = id;
    for (usize steps = 0; current != BrowserNoItem && steps <= items_.Size(); ++steps) {
        if (!Find(current)) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto pushed = out.TryPushBack(current); !pushed) {
            return pushed;
        }

        current = ParentOf(current);
    }

    // 루트가 먼저다.
    for (usize i = 0; i < out.Size() / 2; ++i) {
        const uint32 swap = out[i];
        out[i] = out[out.Size() - 1 - i];
        out[out.Size() - 1 - i] = swap;
    }

    return Result<void>::Success();
}

Result<void> BrowserModel::AppendFolderPath(uint32 id, StringBuilderBase& out) const noexcept {
    const BrowserItem* item = Find(id);
    if (!item) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<uint32> path(allocator_);
    if (auto found = PathTo(item->folder ? id : item->parent, path); !found) {
        return found;
    }

    // All·Content는 /Game이고 그 아래 폴더 이름을 잇는다.
    if (auto mounted = out.TryAppend(ContentMount); !mounted) {
        return mounted;
    }

    for (usize i = 2; i < path.Size(); ++i) {
        const BrowserItem* folder = Find(path[i]);
        if (!folder || !out.TryAppend("/") || !out.TryAppend(folder->name.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> BrowserModel::Collect(uint32 folder, StringView query, uint32 typeMask,
                                   BrowserSortColumn column, bool ascending,
                                   Array<uint32>& out) const noexcept {
    out.Clear();
    const bool filtering = !query.IsEmpty() || typeMask != 0;
    for (const BrowserItem& item : items_) {
        bool shown = false;
        if (!filtering) {
            shown = item.parent == folder;
        } else if (!item.folder && (item.parent == folder || IsBelow(item.id, folder))) {
            const Optional<usize> bit = FilterIndex(*item.type);
            const bool typeOk = typeMask == 0 || (bit && (typeMask >> *bit) & 1u);
            shown = typeOk && ContainsNameNoCase(item.name.View(), query);
        }

        if (shown) {
            if (auto pushed = out.TryPushBack(item.id); !pushed) {
                return pushed;
            }
        }
    }

    out.Sort([&](uint32 left, uint32 right) noexcept {
        return Precedes(*Find(left), *Find(right), column, ascending);
    });

    return Result<void>::Success();
}

bool BrowserModel::NameTaken(uint32 parent, bool folder, StringView name,
                             uint32 except) const noexcept {
    for (const BrowserItem& item : items_) {
        if (item.id != except && item.parent == parent && item.folder == folder &&
            CompareNamesNoCase(item.name.View(), name) == 0) {
            return true;
        }
    }

    return false;
}

StringView BrowserModel::ValidateName(uint32 id, StringView name,
                                      StringBuilderBase& scratch) const noexcept {
    const BrowserItem* item = Find(id);
    const StringView trimmed = TrimName(name);
    if (!item) {
        return {};
    }

    if (trimmed.IsEmpty()) {
        return item->folder ? FolderBlankError : AssetBlankError;
    }

    if (HasPathSeparator(trimmed)) {
        return SeparatorError;
    }

    if (!NameTaken(item->parent, item->folder, trimmed, id)) {
        return {};
    }

    if (item->folder) {
        return BrowserFolderExistsError;
    }

    // UE AssetViewUtils 1519행 무늬다.
    scratch.Clear();
    if (!scratch.TryAppendFormat("An asset already exists at this location with the name '{}'.",
                                 trimmed)) {
        return BrowserFolderExistsError;
    }

    return scratch.View();
}

Result<void> BrowserModel::Rename(uint32 id, StringView name) noexcept {
    StringBuilder<> scratch(allocator_);
    BrowserItem* item = FindMutable(id);
    if (!item || IsFixed(item->id) || !ValidateName(id, name, scratch).IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!item->name.TryAssign(TrimName(name))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    item->dirty = !item->folder;
    return Result<void>::Success();
}

Result<uint32> BrowserModel::Create(uint32 folder, const BrowserAssetType& type) noexcept {
    const BrowserItem* owner = Find(folder);
    if (!owner || !owner->folder) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const bool isFolder = &type == &browser_types::Folder;
    StringBuilder<> name(allocator_);
    // 처음은 번호 없는 이름, 겹치면 1부터 번호다(26.12절).
    if (!name.TryAppend(type.newStem)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 suffix = FirstNameSuffix; NameTaken(folder, isFolder, name.View(), BrowserNoItem);
         ++suffix) {
        name.Clear();
        if (suffix == 0 || !name.TryAppendFormat("{}{}", type.newStem, suffix)) {
            return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    return Add(folder, isFolder, type, name.View(), !isFolder);
}

Result<void> BrowserModel::Remove(uint32 id) noexcept {
    if (IsFixed(id) || !Find(id)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 폴더면 아래 전부를 함께 지운다(UE 폴더 삭제).
    for (usize i = items_.Size(); i > 0; --i) {
        const BrowserItem& item = items_[i - 1];
        if (item.id == id || IsBelow(item.id, id)) {
            if (auto removed = items_.TryRemoveAt(i - 1); !removed) {
                return removed;
            }
        }
    }

    return Result<void>::Success();
}

void BrowserModel::SaveAll() noexcept {
    for (BrowserItem& item : items_) {
        item.dirty = false;
    }
}

bool BrowserModel::AnyDirty() const noexcept {
    for (const BrowserItem& item : items_) {
        if (item.dirty) {
            return true;
        }
    }

    return false;
}

Optional<usize> BrowserModel::FilterIndex(const BrowserAssetType& type) noexcept {
    for (usize i = 0; i < browser_types::FilterableCount; ++i) {
        if (browser_types::Filterable[i] == &type) {
            return i;
        }
    }

    return {};
}

} // namespace rocks::ui::gallery
