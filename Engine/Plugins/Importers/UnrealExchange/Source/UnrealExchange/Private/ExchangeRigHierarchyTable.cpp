#include "ExchangeRigHierarchyTable.h"

namespace rocks::exchange_detail {

namespace exchange_rig_hierarchy_table {

// 부모가 빈 이름이면 UE는 항등을 부모로 본다. 그것은 rig의 원점이다.
constexpr StringView Transforms = R"(
GetTransform
  Transform -> Rig.GetTransform(Item, Space, bInitial)
GetTransformItemArray
  Transforms -> Rig.GetTransforms(Items, Space, bInitial)
SetTransform
  Rig.SetTransform(Item, Space, bInitial, Value, Weight, bPropagateToChildren)
SetTranslation
  Rig.SetTranslation(Item, Space, bInitial, Value, Weight, bPropagateToChildren)
SetRotation
  Rig.SetRotation(Item, Space, bInitial, Value, Weight, bPropagateToChildren)
SetScale
  Rig.SetScale(Item, Space, bInitial, Scale, Weight, bPropagateToChildren)
SetTransformItemArray
  Rig.SetTransforms(Items, Space, bInitial, Transforms, Weight, bPropagateToChildren)
OffsetTransformForItem
  Rig.OffsetTransform(Item, OffsetTransform, Weight, bPropagateToChildren)

GetRelativeTransformForItem
  when isNone(Parent) is true
    RelativeTransform -> Rig.GetTransform(Child, "Global", bChildInitial)
  when isNone(Parent) is false
    RelativeTransform -> Rig.GetRelativeTransform(Child, bChildInitial, Parent, bParentInitial)
ProjectTransformToNewParent
  when isNone(OldParent) is true
    child = Rig.GetTransform(Child, "Global", bChildInitial)
  when isNone(OldParent) is false
    child = Rig.GetRelativeTransform(Child, bChildInitial, OldParent, bOldParentInitial)
  when isNone(NewParent) is true
    Transform -> child.Transform
  when isNone(NewParent) is false
    Transform -> Rig.Math.MakeAbsolute(child.Transform,
      Rig.GetTransform(NewParent, "Global", bNewParentInitial))
SetRelativeTransformForItem
  when isNone(Parent) is true
    Rig.SetTransform(Child, "Global", false, Value, Weight, bPropagateToChildren)
  when isNone(Parent) is false
    Rig.SetRelativeTransform(Child, Parent, bParentInitial, Value, Weight, bPropagateToChildren)
SetRelativeTranslationForItem
  when isNone(Parent) is true
    Rig.SetTranslation(Child, "Global", false, Value, Weight, bPropagateToChildren)
  when isNone(Parent) is false
    Rig.SetRelativeTranslation(Child, Parent, bParentInitial, Value, Weight,
      bPropagateToChildren)
SetRelativeRotationForItem
  when isNone(Parent) is true
    Rig.SetRotation(Child, "Global", false, Value, Weight, bPropagateToChildren)
  when isNone(Parent) is false
    Rig.SetRelativeRotation(Child, Parent, bParentInitial, Value, Weight, bPropagateToChildren)

ToWorldSpace_Transform
  World -> Rig.ToWorldSpace{type: "Transform"}(Value)
ToRigSpace_Transform
  Global -> Rig.ToRigSpace{type: "Transform"}(Value)
ToWorldSpace_Location
  World -> Rig.ToWorldSpace{type: "Position"}(Value)
ToRigSpace_Location
  Global -> Rig.ToRigSpace{type: "Position"}(Value)
ToWorldSpace_Rotation
  World -> Rig.ToWorldSpace{type: "Rotation"}(Value)
ToRigSpace_Rotation
  Global -> Rig.ToRigSpace{type: "Rotation"}(Value)
)";

constexpr StringView Curves = R"(
CurveExists
  Exists -> Rig.ItemExists(curve(Curve))
GetCurveValue
  found = Rig.GetCurveValue(curve(Curve))
  Valid -> found.HasValue
  Value -> found.Value
SetCurveValue
  Rig.SetCurveValue(curve(Curve), Value)
UnsetCurveValue
  Rig.UnsetCurveValue(curve(Curve))
)";

// UE의 "default"는 에셋에서 정한 첫 부모이고 Rocks는 지금 따르는 부모를 본다. rig가 부모를 바꾸지
// 않으면 둘은 같다.
constexpr StringView Parents = R"(
AddParent
  Rig.AddParent(Child, Parent, 0.0)
  drop DisplayLabel
SetDefaultParent
  Rig.SetParent(Child, Parent, true)
AddAvailableSpaces SetChannelHosts
  skip
SwitchParent
  Rig.SwitchParent{target: enum(Mode, World=Origin, DefaultParent=Default, ParentItem=Parent)}(
    Child, Parent?: Parent, KeepGlobal: bMaintainGlobal)
HierarchyGetParentWeightsArray
  found = Rig.GetParentWeights(Child)
  weights = Rig.Math.BreakVectors(found.Weights)
  Parents -> found.Parents
  Weights.Location -> weights.X
  Weights.Rotation -> weights.Y
  Weights.Scale -> weights.Z
HierarchySetParentWeights
  found = Rig.GetParentWeights(Child)
  Rig.SetParentWeights{isPerComponent: true}(Child, found.Parents,
    Rig.Math.MakeVectors(Weights.Location, Weights.Rotation, Weights.Scale))

HierarchyGetParent
  Parent -> Rig.GetParent(Child)
  when changesParents() is true
    when bDefaultParent is true
      differs it uses the parent that the item follows now, not the first one
HierarchyGetParentsItemArray
  Parents -> Rig.GetParents(Child, bIncludeChild, not(bReverse))
  when changesParents() is true
    when bDefaultParent is true
      differs it uses the parent that the item follows now, not the first one
HierarchyGetSiblingsItemArray
  parent = Rig.GetParent(Item)
  Siblings -> Rig.If(parent.Found, Rig.GetSiblings{isWholeRig: true}(Item, bIncludeItem),
    Rig.GetParents(Item, bIncludeItem, false))
  when changesParents() is true
    when bDefaultSiblings is true
      differs it uses the parent that the item follows now, not the first one
HierarchyGetChainItemArray
  Chain -> Rig.GetChain(Start, End, bIncludeStart, bIncludeEnd, bReverse)
)";

constexpr StringView Searches = R"(
CollectionNameSearchArray
  Items -> Rig.GetItems{isWholeRig: true}(PartialName, filter(TypeToSearch))
CollectionGetAll
  Items -> Rig.GetItems{isWholeRig: true}(Kind: filter(TypeToSearch))
# Any kind of parent can be given.
CollectionChildrenArray
  when bIncludeParent is true
    Items -> Rig.Array.Join(Rig.Array.Make{count: 1}(Parent), Rig.GetChildren(Parent, false,
      bRecursive, filter(TypeToSearch)))
  when bIncludeParent is false
    Items -> Rig.GetChildren(Parent, false, bRecursive, filter(TypeToSearch))
  when changesParents() is true
    when bDefaultChildren is true
      differs it finds the items that follow the parent now
CollectionReplaceItemsArray
  found = Rig.ReplaceItems(Items, Old, New, RemoveMissing: RemoveInvalidItems)
  when bAllowDuplicates is true
    Result -> found.Results
  when bAllowDuplicates is false
    Result -> Rig.Array.Unique(found.Results)
CollectionItems
  when bAllowDuplicates is true
    Collection -> Items
  when bAllowDuplicates is false
    Collection -> Rig.Array.Unique(Items)
CollectionGetItems
  Items -> Collection
CollectionGetParentIndicesItemArray
  ParentIndices -> Rig.GetParentIndices(Items)
FindClosestItem
  Item -> Rig.FindClosestItem(Items, Point)

Item
  Item -> Item
ItemExists
  Exists -> Rig.ItemExists(Item)
ItemReplace
  parts = Rig.BreakItem(Item)
  Result -> Rig.MakeItem(parts.Kind, Rig.Name.Replace(parts.Name, Old, New))
ItemTypeEquals
  a = Rig.BreakItem(A)
  b = Rig.BreakItem(B)
  Result -> Rig.Logic.Equal(a.Kind, b.Kind)
ItemTypeNotEquals
  a = Rig.BreakItem(A)
  b = Rig.BreakItem(B)
  Result -> Rig.Logic.NotEqual(a.Kind, b.Kind)
ItemToName
  parts = Rig.BreakItem(Value)
  Result -> parts.Name
)";

constexpr StringView Poses = R"(
HierarchyGetPoseItemArray
  Pose -> Rig.GetPose{isWholeRig: true}(isEmpty(ItemsToGet), ItemsToGet, filter(ElementType),
    Initial)
HierarchySetPoseItemArray
  Rig.SetPose{isWholeRig: true}(Pose, isEmpty(ItemsToSet), ItemsToSet, filter(ElementType),
    Space, Weight)
PoseIsEmpty
  IsEmpty -> Rig.Array.IsEmpty(Pose)
PoseGetItemsItemArray
  parts = Rig.BreakPose(Pose, filter(ElementType))
  Items -> parts.Items
PoseGetDelta
  found = Rig.ComparePoses(PoseA, PoseB, isEmpty(ItemsToCompare), ItemsToCompare,
    filter(ElementType), Space, Rig.Math.Absolute(PositionThreshold),
    Rig.Math.Absolute(RotationThreshold), Rig.Math.Absolute(ScaleThreshold),
    Rig.Math.Absolute(CurveThreshold))
  PosesAreEqual -> found.Equal
  ItemsWithDelta -> found.Changed
PoseGetTransform
  found = Rig.FindPoseItem(Pose, Item)
  parts = Rig.BreakPoseItem(found.PoseItem)
  Valid -> found.Found
  CurveValue -> parts.CurveValue
  when Space is LocalSpace
    Transform -> parts.Local
  when Space is GlobalSpace
    Transform -> parts.Global
PoseGetTransformArray
  parts = Rig.BreakPose(Pose)
  Valid -> true
  when Space is LocalSpace
    Transforms -> parts.Local
  when Space is GlobalSpace
    Transforms -> parts.Global
PoseGetCurve
  found = Rig.FindPoseItem(Pose, curve(Curve))
  parts = Rig.BreakPoseItem(found.PoseItem)
  Valid -> found.Found
  CurveValue -> parts.CurveValue
# The Euler angles only tell turns of more than one revolution apart. The rotation is in the transform.
HierarchyCreatePoseItemArray
  Pose -> Rig.MakePose(Entries.Item, Entries.LocalTransform, Entries.GlobalTransform,
    Entries.CurveValue)
  drop Entries.UseEulerAngles
  drop Entries.EulerAngles
)";

// 타입이 달라도 이름이 같으면 Rocks에서는 같은 메타데이터다. UE도 이름마다 하나만 갖는다.
constexpr StringView Metadata = R"(
RemoveMetadata
  done = Rig.RemoveMetadata{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item, Name)
  Removed -> done.Removed
RemoveAllMetadata
  done = Rig.RemoveAllMetadata{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item)
  Removed -> done.Removed
HasMetadata
  Found -> Rig.HasMetadata{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item, Name)
  drop Type
FindItemsWithMetadata
  Items -> Rig.GetItemsWithMetadata{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(
    Name)
  drop Type

GetMetadataTags
  Tags -> Rig.GetTags{scope: "Rig"}(Item)
SetMetadataTag
  Rig.AddTags{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item,
    Rig.Array.Make{count: 1}(Tag))
SetMetadataTagArray
  Rig.AddTags{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item, Tags)
RemoveMetadataTag
  done = Rig.RemoveTags{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item,
    Rig.Array.Make{count: 1}(Tag))
  Removed -> done.Removed
HasMetadataTag
  Found -> Rig.HasTags{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item,
    Rig.Array.Make{count: 1}(Tag))
HasMetadataTagArray
  Found -> Rig.HasTags{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item, Tags)
FindItemsWithMetadataTag
  Items -> Rig.GetItemsWithTags{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(
    Rig.Array.Make{count: 1}(Tag))
FindItemsWithMetadataTagArray
  Items -> Rig.GetItemsWithTags{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Tags)
FilterItemsByMetadataTags
  Result -> Rig.FilterItemsByTags{scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(
    Items, Tags, Inclusive)
)";

// UE는 이은 것이 없으면 커넥터를 그대로 내고, 여럿이면 처음 것을 낸다.
constexpr StringView Modules = R"(
ResolveConnector
  found = Rig.GetConnections{skipsSocket: SkipSocket}(Connector)
  bIsConnected -> Rig.Logic.Not(Rig.Array.IsEmpty(found.Items))
  Result -> Rig.If(Rig.Array.IsEmpty(found.Items), Connector,
    Rig.Array.GetAtIndex(found.Items, 0))
ResolveArrayConnector
  found = Rig.GetConnections{skipsSocket: SkipSocket}(Connector)
  bIsConnected -> Rig.Logic.Not(Rig.Array.IsEmpty(found.Items))
  Result -> Rig.If(Rig.Array.IsEmpty(found.Items), Rig.Array.Make{count: 1}(Connector),
    found.Items)
GetModuleName
  Module -> Rig.GetModuleName()
GetItemModuleName
  found = Rig.GetItemModule(Item)
  IsPartOfModule -> found.IsInModule
  Module -> found.Module
IsItemInCurrentModule
  Result -> Rig.IsInThisModule(Item)
GetItemsInModule
  Items -> Rig.GetModuleItems(Rig.GetModuleName(), filter(TypeToSearch))
GetCandidates
  found = Rig.GetCandidates()
  Connector -> Rig.MakeItem("Connector", found.Connector)
  Candidates -> found.Items
DiscardMatches
  Rig.DiscardCandidates(Excluded, Message)
SetDefaultMatch
  Rig.SetDefaultTargets(Rig.Array.Make{count: 1}(Default))
SetDefaultMatchArray
  Rig.SetDefaultTargets(Default)
)";

// 편집기에서만 뜻이 있는 노드다.
constexpr StringView Editor = R"(
SendEvent StartProfilingTimer
  skip
EndProfilingTimer
  AverageTime -> 0.0
  drop NumberOfMeasurements
  drop Prefix
IsInteracting
  bIsInteracting -> false
  bIsTranslating -> false
  bIsRotating -> false
  bIsScaling -> false
  Items -> []
)";

constexpr StringView Assets = R"(
PoseAssetGetPoseNames PoseAssetGetActivePoses PoseAssetHasRootMotion PoseAssetIsAdditive
  none Rocks has no pose assets
PoseAssetContainsPose PoseAssetGetBoneNames PoseAssetGetInfluences PoseAssetGetBoneIndex
  none Rocks has no pose assets
PoseAssetGetPoseForItems PoseAssetGetRigPose PoseAssetGetCurveNames PoseAssetApplyMultiplePoses
  none Rocks has no pose assets
PoseAssetApplyAllPoses
  none Rocks has no pose assets
SetupShapeLibraryFromUserData ShapeExists
  none a Rocks rig does not list its shape libraries
)";

constexpr StringView UserData = R"(
GetUserData
  none a Rocks skeletal mesh has no user data
SpawnComponent GetComponentContent SetComponentContent
  none the items of a Rocks rig have no components
)";

// UE의 두 Set은 요소가 있으면 언제나 성공한다.
constexpr StringView MetadataValues = R"(
GetMetadata
  when isArray(Value) is false
    found = Rig.GetMetadata{type: enum(typeOf(Value), bool=Bool, float=Float, double=Float, int32=Int,
      FName=Name, FVector=Vec3, FRotator=Rotator, FQuat=Quaternion, FTransform=Transform,
      FLinearColor=Color, FRigElementKey=Element),
      scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item, Name, Default)
    Value -> found.Value
    Found -> found.Found
  when isArray(Value) is true
    found = Rig.GetMetadataArray{type: enum(typeOf(Value), bool=Bool, float=Float, double=Float, int32=Int,
      FName=Name, FVector=Vec3, FRotator=Rotator, FQuat=Quaternion, FTransform=Transform,
      FLinearColor=Color, FRigElementKey=Element),
      scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item, Name, Default)
    Value -> found.Values
    Found -> found.Found
SetMetadata
  when isArray(Value) is false
    Rig.SetMetadata{type: enum(typeOf(Value), bool=Bool, float=Float, double=Float, int32=Int,
      FName=Name, FVector=Vec3, FRotator=Rotator, FQuat=Quaternion, FTransform=Transform,
      FLinearColor=Color, FRigElementKey=Element),
      scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item, Name, Value)
  when isArray(Value) is true
    Rig.SetMetadataArray{type: enum(typeOf(Value), bool=Bool, float=Float, double=Float, int32=Int,
      FName=Name, FVector=Vec3, FRotator=Rotator, FQuat=Quaternion, FTransform=Transform,
      FLinearColor=Color, FRigElementKey=Element),
      scope: enum(NameSpace, None=Rig, Self=Module, Parent, Root)}(Item, Name, Value)
  Success -> Rig.ItemExists(Item)
GetModuleMetadata
  when isArray(Value) is false
    found = Rig.GetModuleMetadata{type: enum(typeOf(Value), bool=Bool, float=Float, double=Float, int32=Int,
      FName=Name, FVector=Vec3, FRotator=Rotator, FQuat=Quaternion, FTransform=Transform,
      FLinearColor=Color, FRigElementKey=Element),
      module: enum(NameSpace, None=This, Self=This, Parent, Root)}(Name, Default)
    Value -> found.Value
    Found -> found.Found
  when isArray(Value) is true
    found = Rig.GetModuleMetadataArray{type: enum(typeOf(Value), bool=Bool, float=Float, double=Float, int32=Int,
      FName=Name, FVector=Vec3, FRotator=Rotator, FQuat=Quaternion, FTransform=Transform,
      FLinearColor=Color, FRigElementKey=Element),
      module: enum(NameSpace, None=This, Self=This, Parent, Root)}(Name, Default)
    Value -> found.Values
    Found -> found.Found
SetModuleMetadata
  when isArray(Value) is false
    Rig.SetModuleMetadata{type: enum(typeOf(Value), bool=Bool, float=Float, double=Float, int32=Int,
      FName=Name, FVector=Vec3, FRotator=Rotator, FQuat=Quaternion, FTransform=Transform,
      FLinearColor=Color, FRigElementKey=Element),
      module: enum(NameSpace, None=This, Self=This, Parent, Root)}(Name, Value)
  when isArray(Value) is true
    Rig.SetModuleMetadataArray{type: enum(typeOf(Value), bool=Bool, float=Float, double=Float, int32=Int,
      FName=Name, FVector=Vec3, FRotator=Rotator, FQuat=Quaternion, FTransform=Transform,
      FLinearColor=Color, FRigElementKey=Element),
      module: enum(NameSpace, None=This, Self=This, Parent, Root)}(Name, Value)
  Success -> true
GetAnimAttribute
  found = Rig.GetAnimationAttribute{type: enum(typeOf(Value), float=Float, double=Float, int32=Int, FString=Text, FName=Text,
    FVector=Vector, FQuat=Quaternion, FTransform=Transform)}(Name, BoneName, Default)
  Value -> found.Value
  Found -> found.Found
SetAnimAttribute
  done = Rig.SetAnimationAttribute{type: enum(typeOf(Value), float=Float, double=Float, int32=Int, FString=Text, FName=Text,
    FVector=Vector, FQuat=Quaternion, FTransform=Transform)}(Name, BoneName, Value)
  Success -> done.Success
)";

constexpr StringView Prefix = "RigUnit_";
constexpr StringView DispatchPrefix = "RigDispatch_";

constexpr ExchangeRigTableText Tables[] = {
    {Prefix, Transforms},
    {Prefix, Curves},
    {Prefix, Parents},
    {Prefix, Searches},
    {Prefix, Poses},
    {Prefix, Metadata},
    {Prefix, Modules},
    {Prefix, Editor},
    {Prefix, Assets},
    {DispatchPrefix, UserData},
    {DispatchPrefix, MetadataValues},
};

} // namespace exchange_rig_hierarchy_table

Span<const ExchangeRigTableText> ExchangeRigHierarchyTables() noexcept {
    return exchange_rig_hierarchy_table::Tables;
}

} // namespace rocks::exchange_detail
