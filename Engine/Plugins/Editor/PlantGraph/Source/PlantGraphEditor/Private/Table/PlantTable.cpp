#include "PlantTable.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Body/PlantFoliage.h>
#include <PlantGraphTools/Bones/PlantBones.h>
#include <PlantGraphTools/Seeds/PlantSeeds.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral RowText = Loc("PlantGraphEditor.Table.Row", "#");
constexpr TextLiteral RowToolTip =
    Loc("PlantGraphEditor.Table.RowToolTip",
        "The number of this row. Columns of other tables that refer to it show this number.");
constexpr TextLiteral RadiusText = Loc("PlantGraphEditor.Table.Radius", "Radius");
constexpr TextLiteral FromRootText = Loc("PlantGraphEditor.Table.FromRoot", "From Root");
constexpr TextLiteral FromRootToolTip =
    Loc("PlantGraphEditor.Table.FromRootToolTip", "Distance along the branches from the root (cm)");
constexpr TextLiteral ParentText = Loc("PlantGraphEditor.Table.Parent", "Parent");
constexpr TextLiteral BranchText = Loc("PlantGraphEditor.Table.Branch", "Branch");

constexpr PlantTableColumn RowColumn{"Row", RowText, RowToolTip, 0, 64.0f};
constexpr PlantTableColumn XColumn{"X", Loc("PlantGraphEditor.Table.X", "X"),
                                   Loc("PlantGraphEditor.Table.XToolTip", "Position on X (cm)"), 1,
                                   64.0f};
constexpr PlantTableColumn YColumn{"Y", Loc("PlantGraphEditor.Table.Y", "Y"),
                                   Loc("PlantGraphEditor.Table.YToolTip", "Position on Y (cm)"), 1,
                                   64.0f};
constexpr PlantTableColumn ZColumn{"Z", Loc("PlantGraphEditor.Table.Z", "Z"),
                                   Loc("PlantGraphEditor.Table.ZToolTip", "Height (cm)"), 1, 64.0f};

// 앞의 일곱은 늘 있고 나머지는 성장의 값이 있을 때만 있다.
constexpr usize PlainPointColumns = 7;
constexpr PlantTableColumn PointColumns[] = {
    RowColumn,
    XColumn,
    YColumn,
    ZColumn,
    {"Radius", RadiusText,
     Loc("PlantGraphEditor.Table.PointRadiusToolTip", "Radius of the branch here (cm)"), 2, 64.0f},
    {"FromRoot", FromRootText, FromRootToolTip, 1, 80.0f},
    {"FromSeed", Loc("PlantGraphEditor.Table.FromSeed", "From Seed"),
     Loc("PlantGraphEditor.Table.FromSeedToolTip",
         "Distance along the branches from the seed (cm)"),
     1, 80.0f},
    {"BudAge", Loc("PlantGraphEditor.Table.BudAge", "Bud Age"),
     Loc("PlantGraphEditor.Table.BudAgeToolTip", "Age of the bud (years)"), 0, 72.0f},
    {"BranchAge", Loc("PlantGraphEditor.Table.BranchAge", "Branch Age"),
     Loc("PlantGraphEditor.Table.BranchAgeToolTip", "Age of the branch at this bud (years)"), 0,
     84.0f},
    {"Light", Loc("PlantGraphEditor.Table.Light", "Light"),
     Loc("PlantGraphEditor.Table.LightToolTip", "Light the bud received"), 3, 64.0f},
    {"Resource", Loc("PlantGraphEditor.Table.Resource", "Resource"),
     Loc("PlantGraphEditor.Table.ResourceToolTip", "Resource the bud had for growing"), 3, 72.0f},
    {"Apical", Loc("PlantGraphEditor.Table.Apical", "Apical"),
     Loc("PlantGraphEditor.Table.ApicalToolTip", "Hormone of the leading bud"), 3, 64.0f},
    {"Ethylene", Loc("PlantGraphEditor.Table.Ethylene", "Ethylene"),
     Loc("PlantGraphEditor.Table.EthyleneToolTip", "Hormone that builds up toward the root"), 3,
     72.0f}};

constexpr PlantTableColumn BranchColumns[] = {
    RowColumn,
    {"Parent", ParentText,
     Loc("PlantGraphEditor.Table.BranchParentToolTip",
         "Row of the branch this one grows from. Empty for a trunk."),
     0, 64.0f},
    {"Generation", Loc("PlantGraphEditor.Table.Generation", "Generation"),
     Loc("PlantGraphEditor.Table.GenerationToolTip",
         "How many times it has branched. A trunk is 1."),
     0, 84.0f},
    {"Points", Loc("PlantGraphEditor.Table.Points", "Points"),
     Loc("PlantGraphEditor.Table.PointsToolTip", "Number of points on the branch"), 0, 64.0f},
    {"Length", Loc("PlantGraphEditor.Table.Length", "Length"),
     Loc("PlantGraphEditor.Table.LengthToolTip", "Length of the branch (cm)"), 1, 72.0f},
    {"Radius", RadiusText,
     Loc("PlantGraphEditor.Table.BranchRadiusToolTip", "Radius where the branch starts (cm)"), 2,
     64.0f},
    {"Age", Loc("PlantGraphEditor.Table.Age", "Age"),
     Loc("PlantGraphEditor.Table.AgeToolTip", "Age of the plant (years). Only trunks have it."), 0,
     56.0f}};

constexpr PlantTableColumn LeafColumns[] = {
    RowColumn,
    {"Mesh", Loc("PlantGraphEditor.Table.Mesh", "Mesh"),
     Loc("PlantGraphEditor.Table.MeshToolTip",
         "Which of the foliage meshes it is, counted from 0 in the order of the palette"),
     0, 56.0f},
    XColumn,
    YColumn,
    ZColumn,
    {"Scale", Loc("PlantGraphEditor.Table.Scale", "Scale"),
     Loc("PlantGraphEditor.Table.ScaleToolTip", "Size of the mesh. 1 is its own size."), 2, 56.0f},
    {"Branch", BranchText,
     Loc("PlantGraphEditor.Table.LeafBranchToolTip", "Row of the branch it is attached to"), 0,
     64.0f},
    {"Segment", Loc("PlantGraphEditor.Table.Segment", "Segment"),
     Loc("PlantGraphEditor.Table.SegmentToolTip",
         "Which point of the branch is just before it, counted from 0"),
     0, 72.0f},
    {"FromRoot", FromRootText, FromRootToolTip, 1, 80.0f}};

constexpr PlantTableColumn BoneColumns[] = {
    RowColumn,
    {"Parent", ParentText,
     Loc("PlantGraphEditor.Table.BoneParentToolTip",
         "Row of the parent bone. Empty for the root bone."),
     0, 64.0f},
    {"Branch", BranchText,
     Loc("PlantGraphEditor.Table.BoneBranchToolTip",
         "Row of the branch it is on. Empty for the root bone."),
     0, 64.0f},
    {"Along", Loc("PlantGraphEditor.Table.Along", "Along Branch"),
     Loc("PlantGraphEditor.Table.AlongToolTip", "Distance from the start of the branch (cm)"), 1,
     96.0f},
    XColumn,
    YColumn,
    ZColumn};

constexpr PlantTableColumn SeedColumns[] = {
    RowColumn,
    XColumn,
    YColumn,
    ZColumn,
    {"Radius", RadiusText,
     Loc("PlantGraphEditor.Table.SeedRadiusToolTip", "Radius the trunk starts with (cm)"), 2,
     64.0f}};

double Axis(const Vec3& position, usize axis) noexcept {
    return axis == 0 ? position.x : axis == 1 ? position.y : position.z;
}

Optional<double> RowNumber(uint32 index, uint32 none) noexcept {
    return index == none ? Optional<double>() : Optional<double>(static_cast<double>(index));
}

Result<void> AddMark(const Vec3& start, const Vec3& end, usize limit,
                     Array<PlantTableMark>& marks) noexcept {
    return marks.Size() < limit ? marks.TryPushBack({start, end}) : Result<void>::Success();
}

} // namespace

const PlantSkeleton* PlantTable::Skeleton() const noexcept {
    if (value_.Is(PlantPinType::Mesh)) {
        return &value_.Body().skeleton;
    }

    return value_.Is(PlantPinType::Skeleton) ? &value_.Skeleton() : nullptr;
}

const PlantSkeletonTree* PlantTable::Tree() const noexcept {
    if (value_.Is(PlantPinType::Mesh)) {
        return &value_.BodyTree();
    }

    return value_.Is(PlantPinType::Skeleton) ? &value_.Tree() : nullptr;
}

bool PlantTable::Has(PlantTableKind kind) const noexcept {
    switch (kind) {
    case PlantTableKind::Points:
    case PlantTableKind::Branches:
        return Skeleton() != nullptr;
    case PlantTableKind::Leaves:
        return value_.Is(PlantPinType::Mesh) && value_.Foliage() != nullptr;
    case PlantTableKind::Bones:
        return value_.Is(PlantPinType::Mesh) && value_.Bones() != nullptr;
    case PlantTableKind::Seeds:
        return value_.Is(PlantPinType::Seeds);
    }

    return false;
}

usize PlantTable::CountOf(PlantTableKind kind) const noexcept {
    if (!Has(kind)) {
        return 0;
    }

    switch (kind) {
    case PlantTableKind::Points:
        return Skeleton()->points.Size();
    case PlantTableKind::Branches:
        return Skeleton()->branches.Size();
    case PlantTableKind::Leaves:
        return value_.Foliage()->leaves.Size();
    case PlantTableKind::Bones:
        return value_.Bones()->bones.Size();
    case PlantTableKind::Seeds:
        return value_.Seeds().points.Size();
    }

    return 0;
}

Span<const PlantTableColumn> PlantTable::Columns() const noexcept {
    if (!Has(kind_)) {
        return {};
    }

    switch (kind_) {
    case PlantTableKind::Points: {
        const Span<const PlantTableColumn> all = PointColumns;
        return Skeleton()->HasGrowth() ? all : all.Slice(0, PlainPointColumns);
    }
    case PlantTableKind::Branches:
        return BranchColumns;
    case PlantTableKind::Leaves:
        return LeafColumns;
    case PlantTableKind::Bones:
        return BoneColumns;
    case PlantTableKind::Seeds:
        return SeedColumns;
    }

    return {};
}

Result<void> PlantTable::Show(const PlantValue& value) noexcept {
    value_ = value;
    if (!Has(kind_)) {
        for (uint32 kind = 0; kind < PlantTableKindCount; ++kind) {
            if (Has(static_cast<PlantTableKind>(kind))) {
                kind_ = static_cast<PlantTableKind>(kind);
                sort_ = {};
                break;
            }
        }
    }

    if (sort_.column >= Columns().Size()) {
        sort_ = {};
    }

    return Rebuild();
}

void PlantTable::Clear() noexcept {
    value_ = {};
    order_.Clear();
}

Result<void> PlantTable::SetKind(PlantTableKind kind) noexcept {
    if (kind == kind_ || !Has(kind)) {
        return Result<void>::Success();
    }

    kind_ = kind;
    sort_ = {};
    return Rebuild();
}

Result<void> PlantTable::SetOrder(Order order) noexcept {
    if (order == sort_ || order.column >= Columns().Size()) {
        return Result<void>::Success();
    }

    sort_ = order;
    return Rebuild();
}

Result<void> PlantTable::Rebuild() noexcept {
    order_.Clear();
    const auto count = static_cast<uint32>(CountOf(kind_));
    if (auto sized = order_.TryReserve(count); !sized) {
        return sized;
    }

    if (sort_.column == 0) {
        for (uint32 row = 0; row < count; ++row) {
            if (auto added = order_.TryPushBack(sort_.isDescending ? count - 1 - row : row);
                !added) {
                order_.Clear();
                return added;
            }
        }

        return Result<void>::Success();
    }

    struct Key {
        double value = 0.0;
        uint32 row = 0;
        bool hasValue = false;
    };
    Array<Key> keys(order_.GetAllocator());
    if (auto sized = keys.TryReserve(count); !sized) {
        return sized;
    }

    for (uint32 row = 0; row < count; ++row) {
        const Optional<double> value = Value(row, sort_.column);
        const bool hasValue = value.HasValue() && math::IsFinite(*value);
        if (auto added = keys.TryPushBack({hasValue ? *value : 0.0, row, hasValue}); !added) {
            return added;
        }
    }

    const bool isDescending = sort_.isDescending;
    algo::Sort(keys.View(), [isDescending](const Key& a, const Key& b) noexcept {
        if (a.hasValue != b.hasValue) {
            return a.hasValue;
        }

        if (a.value != b.value) {
            return isDescending ? a.value > b.value : a.value < b.value;
        }

        return a.row < b.row;
    });
    for (const Key& key : keys) {
        if (auto added = order_.TryPushBack(key.row); !added) {
            order_.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantTable::SortRows(Span<uint32> rows) const noexcept {
    Array<uint32> places(order_.GetAllocator());
    if (auto sized = places.TryResize(order_.Size()); !sized) {
        return sized;
    }

    for (uint32 position = 0; position < RowCount(); ++position) {
        places[order_[position]] = position;
    }

    algo::Sort(rows, [&places](uint32 a, uint32 b) noexcept { return places[a] < places[b]; });
    return Result<void>::Success();
}

Optional<double> PlantTable::PointValue(uint32 row, usize column) const noexcept {
    const PlantPoint& point = Skeleton()->points[row];
    switch (column) {
    case 1:
    case 2:
    case 3:
        return Axis(point.position, column - 1);
    case 4:
        return point.radius;
    case 5:
        return point.lengthFromRoot;
    case 6:
        return point.lengthFromSeed;
    default:
        break;
    }

    if (!Skeleton()->HasGrowth()) {
        return {};
    }

    const PlantBudGrowth& growth = Skeleton()->growth[row];
    switch (column) {
    case 7:
        return static_cast<double>(growth.development.budAge);
    case 8:
        return static_cast<double>(growth.development.branchAge);
    case 9:
        return growth.light.available;
    case 10:
        return growth.light.resource;
    case 11:
        return growth.hormones.apical;
    case 12:
        return growth.hormones.ethylene;
    default:
        return {};
    }
}

Optional<double> PlantTable::BranchValue(uint32 row, usize column) const noexcept {
    const PlantSkeleton& skeleton = *Skeleton();
    const PlantBranch& branch = skeleton.branches[row];
    const Span<const uint32> points = skeleton.PointsOf(branch);
    switch (column) {
    case 1:
        return RowNumber(Tree()->Parent(row), PlantSkeletonTree::NoBranch);
    case 2:
        return static_cast<double>(branch.generation);
    case 3:
        return static_cast<double>(points.Size());
    case 4:
        return static_cast<double>(skeleton.points[points.Last()].lengthFromRoot) -
               static_cast<double>(skeleton.points[points[0]].lengthFromRoot);
    case 5:
        if (value_.Is(PlantPinType::Mesh)) {
            return value_.Body().baseRadii[row];
        }

        // 줄기가 아니면 첫 점은 부모의 것이다.
        return skeleton.points[points[branch.IsTrunk() || points.Size() < 2 ? 0 : 1]].radius;
    case 6:
        // 줄기만 센다.
        return branch.IsTrunk() ? Optional<double>(static_cast<double>(branch.plantAge))
                                : Optional<double>();
    default:
        return {};
    }
}

Optional<double> PlantTable::LeafValue(uint32 row, usize column) const noexcept {
    const PlantLeaf& leaf = value_.Foliage()->leaves[row];
    switch (column) {
    case 1:
        return static_cast<double>(leaf.mesh);
    case 2:
    case 3:
    case 4:
        return Axis(leaf.position, column - 2);
    case 5:
        return leaf.scale;
    case 6:
        return static_cast<double>(leaf.branch);
    case 7:
        return static_cast<double>(leaf.segment);
    case 8:
        return leaf.lengthFromRoot;
    default:
        return {};
    }
}

Optional<double> PlantTable::BoneValue(uint32 row, usize column) const noexcept {
    const PlantBone& bone = value_.Bones()->bones[row];
    switch (column) {
    case 1:
        return RowNumber(bone.parent, PlantBone::None);
    case 2:
        return RowNumber(bone.branch, PlantBone::None);
    case 3:
        return bone.along;
    case 4:
    case 5:
    case 6:
        return Axis(bone.position, column - 4);
    default:
        return {};
    }
}

Optional<double> PlantTable::Value(uint32 row, usize column) const noexcept {
    if (column == 0) {
        return static_cast<double>(row);
    }

    switch (kind_) {
    case PlantTableKind::Points:
        return PointValue(row, column);
    case PlantTableKind::Branches:
        return BranchValue(row, column);
    case PlantTableKind::Leaves:
        return LeafValue(row, column);
    case PlantTableKind::Bones:
        return BoneValue(row, column);
    case PlantTableKind::Seeds: {
        const PlantSeedPoint& seed = value_.Seeds().points[row];
        return column <= 3 ? Axis(seed.position, column - 1) : seed.radius;
    }
    }

    return {};
}

Result<void> PlantTable::AppendCell(uint32 row, usize column,
                                    StringBuilderBase& out) const noexcept {
    const Optional<double> value = Value(row, column);
    if (!value.HasValue()) {
        return Result<void>::Success();
    }

    switch (Columns()[column].digits) {
    case 0:
        return out.TryAppendFormat("{}", static_cast<int64>(*value));
    case 1:
        return out.TryAppendFormat("{:.1f}", *value);
    case 2:
        return out.TryAppendFormat("{:.2f}", *value);
    default:
        return out.TryAppendFormat("{:.3f}", *value);
    }
}

Result<void> PlantTable::AppendRows(Span<const uint32> rows,
                                    StringBuilderBase& out) const noexcept {
    const Span<const PlantTableColumn> columns = Columns();
    const auto separate = [&](usize column) noexcept {
        return out.TryAppend(column + 1 < columns.Size() ? StringView("\t") : StringView("\n"));
    };
    for (usize column = 0; column < columns.Size(); ++column) {
        if (auto added = out.TryAppend(columns[column].id); !added) {
            return added;
        }

        if (auto added = separate(column); !added) {
            return added;
        }
    }

    for (const uint32 row : rows) {
        for (usize column = 0; column < columns.Size(); ++column) {
            if (auto added = AppendCell(row, column, out); !added) {
                return added;
            }

            if (auto added = separate(column); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlantTable::AppendMarks(uint32 row, usize limit,
                                     Array<PlantTableMark>& marks) const noexcept {
    switch (kind_) {
    case PlantTableKind::Points: {
        const Vec3& position = Skeleton()->points[row].position;
        return AddMark(position, position, limit, marks);
    }
    case PlantTableKind::Branches: {
        const PlantSkeleton& skeleton = *Skeleton();
        const Span<const uint32> points = skeleton.PointsOf(skeleton.branches[row]);
        for (usize index = 1; index < points.Size(); ++index) {
            if (auto added = AddMark(skeleton.points[points[index - 1]].position,
                                     skeleton.points[points[index]].position, limit, marks);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }
    case PlantTableKind::Leaves: {
        const Vec3& position = value_.Foliage()->leaves[row].position;
        return AddMark(position, position, limit, marks);
    }
    case PlantTableKind::Bones: {
        const Array<PlantBone>& bones = value_.Bones()->bones;
        const PlantBone& bone = bones[row];
        return AddMark(bone.parent == PlantBone::None ? bone.position : bones[bone.parent].position,
                       bone.position, limit, marks);
    }
    case PlantTableKind::Seeds: {
        const Vec3& position = value_.Seeds().points[row].position;
        return AddMark(position, position, limit, marks);
    }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
