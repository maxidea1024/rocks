#include "ExchangeRigControlTable.h"

namespace rocks::exchange_detail {

namespace exchange_rig_control_table {

// 회전은 각도가 아니라 회전으로 읽고 쓴다. 회전 차례가 다른 컨트롤에서도 UE와 같다.
constexpr StringView Values = R"(
GetControlBool
  BoolValue -> Rig.GetControlValue{type: "Bool"}(control(Control))
GetControlFloat
  range = Rig.GetControlLimits{type: "Float"}(control(Control))
  FloatValue -> Rig.GetControlValue{type: "Float"}(control(Control))
  Minimum -> range.Minimum
  Maximum -> range.Maximum
  when isLimited(Control) is false
    when any(isRead(Minimum), isRead(Maximum)) is true
      differs a control without limits gives the largest numbers, and Unreal those kept in it
GetControlInteger
  range = Rig.GetControlLimits{type: "Int"}(control(Control))
  IntegerValue -> Rig.GetControlValue{type: "Int"}(control(Control))
  Minimum -> range.Minimum
  Maximum -> range.Maximum
  when isLimited(Control) is false
    when any(isRead(Minimum), isRead(Maximum)) is true
      differs a control without limits gives the largest numbers, and Unreal those kept in it
GetControlVector2D
  range = Rig.GetControlLimits{type: "Vec2"}(control(Control))
  Vector -> Rig.GetControlValue{type: "Vec2"}(control(Control))
  Minimum -> range.Minimum
  Maximum -> range.Maximum
  when isLimited(Control) is false
    when any(isRead(Minimum), isRead(Maximum)) is true
      differs a control without limits gives the largest numbers, and Unreal those kept in it
GetControlVector
  range = Rig.GetControlLimits{type: "Vec3"}(control(Control))
  Minimum -> range.Minimum
  Maximum -> range.Maximum
  when Space is LocalSpace
    Vector -> Rig.GetControlValue{type: "Vec3"}(control(Control))
  when Space is GlobalSpace
    place = Rig.GetTransform(control(Control), "Global")
    when controlType(Control) is Scale
      Vector -> place.Transform.Scale3D
    when controlType(Control) is Bool Int Float ScaleFloat Vec2 Position Rotator Transform Unknown
      Vector -> place.Transform.Translation
    when controlType(Control) is Unknown
      differs it reads the position, but Unreal reads the scale of a scale control
  when isLimited(Control) is false
    when any(isRead(Minimum), isRead(Maximum)) is true
      differs a control without limits gives the largest numbers, and Unreal those kept in it
GetControlRotator
  range = Rig.GetControlLimits{type: "Rotator"}(control(Control))
  place = Rig.GetTransform(control(Control), Space)
  Rotator -> Rig.Math.RotationToEuler(place.Transform.Rotation, "XYZ")
  Minimum -> range.Minimum
  Maximum -> range.Maximum
  when isLimited(Control) is false
    when any(isRead(Minimum), isRead(Maximum)) is true
      differs a control without limits gives the largest numbers, and Unreal those kept in it
GetControlPreferredEulerAngles
  found = Rig.GetControlValue{type: "Rotator"}(control(Control))
  Angles -> Rig.Math.MakeVector(found.Value.Roll, found.Value.Pitch, found.Value.Yaw)
  RotationOrder -> found.RotationOrder
GetControlTransform
  range = Rig.GetControlLimits{type: "Transform"}(control(Control))
  Transform -> Rig.GetTransform(control(Control), Space)
  Minimum.Translation -> range.TranslationMinimum
  Minimum.Rotation -> Rig.Math.EulerToRotation(range.RotationMinimum, "XYZ")
  Minimum.Scale3D -> range.ScaleMinimum
  Maximum.Translation -> range.TranslationMaximum
  Maximum.Rotation -> Rig.Math.EulerToRotation(range.RotationMaximum, "XYZ")
  Maximum.Scale3D -> range.ScaleMaximum
  when isLimited(Control) is false
    when any(isRead(Minimum), isRead(Maximum)) is true
      differs a control without limits gives the largest numbers, and Unreal those kept in it

SetControlBool
  Rig.SetControlValue{type: "Bool"}(control(Control), BoolValue)
  BoolValue -> BoolValue
SetControlFloat
  Rig.SetControlValue{type: "Float"}(control(Control), FloatValue, Weight)
  FloatValue -> FloatValue
SetControlIntegerFloatWeight
  Rig.SetControlValue{type: "Int"}(control(Control), IntegerValue, Weight)
  IntegerValue -> IntegerValue
  when is(Weight,1.0) is false
    differs it changes at half of the weight, and Unreal rounds the blended number down
SetControlVector2D
  Rig.SetControlValue{type: "Vec2"}(control(Control), Vector, Weight)
  Vector -> Vector
SetControlVector
  when Space is LocalSpace
    Rig.SetControlValue{type: "Vec3"}(control(Control), Vector, Weight)
  when Space is GlobalSpace
    when controlType(Control) is Scale
      Rig.SetScale(control(Control), "Global", false, Vector, Weight)
    when controlType(Control) is Bool Int Float ScaleFloat Vec2 Position Rotator Transform Unknown
      Rig.SetTranslation(control(Control), "Global", false, Vector, Weight)
    when controlType(Control) is Unknown
      differs it sets the position, but Unreal sets the scale of a scale control
  Vector -> Vector
  when Space is LocalSpace
    when is(Weight,1.0) is false
      differs it blends from the value of the control, and Unreal blends from zero
SetControlRotator
  Rig.SetRotation(control(Control), Space, false, Rig.Math.EulerToRotation(Rotator, "XYZ"),
    Weight)
  Rotator -> Rotator
  when Space is LocalSpace
    when is(Weight,1.0) is false
      differs it blends from the value of the control, and Unreal blends from zero
SetMultiControlBool
  each Entries
    Rig.SetControlValue{type: "Bool"}(control(Entries.Control), Entries.BoolValue)
SetMultiControlFloat
  each Entries
    Rig.SetControlValue{type: "Float"}(control(Entries.Control), Entries.FloatValue, Weight)
SetMultiControlInteger
  each Entries
    Rig.SetControlValue{type: "Int"}(control(Entries.Control), Entries.IntegerValue, Weight)
  when is(Weight,1.0) is false
    differs it changes at half of the weight, and Unreal rounds the blended number down
SetMultiControlVector2D
  each Entries
    Rig.SetControlValue{type: "Vec2"}(control(Entries.Control), Entries.Vector, Weight)
SetMultiControlRotator
  each Entries
    Rig.SetRotation(control(Entries.Control), Entries.Space, false,
      Rig.Math.EulerToRotation(Entries.Rotator, "XYZ"), Weight)
    when Entries.Space is LocalSpace
      when is(Weight,1.0) is false
        differs it blends from the value of the control, and Unreal blends from zero
)";

constexpr StringView Channels = R"(
GetBoolAnimationChannel
  Value -> Rig.GetControlValue{type: "Bool"}(channel(Control, Channel), bInitial)
SetBoolAnimationChannel
  Rig.SetControlValue{type: "Bool"}(channel(Control, Channel), Value, 1.0, bInitial)
GetBoolAnimationChannelFromItem
  Value -> Rig.GetControlValue{type: "Bool"}(Item, bInitial)
SetBoolAnimationChannelFromItem
  Rig.SetControlValue{type: "Bool"}(Item, Value, 1.0, bInitial)
GetFloatAnimationChannel
  Value -> Rig.GetControlValue{type: "Float"}(channel(Control, Channel), bInitial)
SetFloatAnimationChannel
  Rig.SetControlValue{type: "Float"}(channel(Control, Channel), Value, 1.0, bInitial)
GetFloatAnimationChannelFromItem
  Value -> Rig.GetControlValue{type: "Float"}(Item, bInitial)
SetFloatAnimationChannelFromItem
  Rig.SetControlValue{type: "Float"}(Item, Value, 1.0, bInitial)
GetIntAnimationChannel
  Value -> Rig.GetControlValue{type: "Int"}(channel(Control, Channel), bInitial)
SetIntAnimationChannel
  Rig.SetControlValue{type: "Int"}(channel(Control, Channel), Value, 1.0, bInitial)
GetIntAnimationChannelFromItem
  Value -> Rig.GetControlValue{type: "Int"}(Item, bInitial)
SetIntAnimationChannelFromItem
  Rig.SetControlValue{type: "Int"}(Item, Value, 1.0, bInitial)
GetVector2DAnimationChannel
  Value -> Rig.GetControlValue{type: "Vec2"}(channel(Control, Channel), bInitial)
SetVector2DAnimationChannel
  Rig.SetControlValue{type: "Vec2"}(channel(Control, Channel), Value, 1.0, bInitial)
GetVector2DAnimationChannelFromItem
  Value -> Rig.GetControlValue{type: "Vec2"}(Item, bInitial)
SetVector2DAnimationChannelFromItem
  Rig.SetControlValue{type: "Vec2"}(Item, Value, 1.0, bInitial)
GetVectorAnimationChannel
  Value -> Rig.GetControlValue{type: "Vec3"}(channel(Control, Channel), bInitial)
SetVectorAnimationChannel
  Rig.SetControlValue{type: "Vec3"}(channel(Control, Channel), Value, 1.0, bInitial)
GetVectorAnimationChannelFromItem
  Value -> Rig.GetControlValue{type: "Vec3"}(Item, bInitial)
SetVectorAnimationChannelFromItem
  Rig.SetControlValue{type: "Vec3"}(Item, Value, 1.0, bInitial)
GetRotatorAnimationChannel
  Value -> Rig.GetControlValue{type: "Rotator"}(channel(Control, Channel), bInitial)
SetRotatorAnimationChannel
  Rig.SetControlValue{type: "Rotator"}(channel(Control, Channel), Value, 1.0, bInitial)
GetRotatorAnimationChannelFromItem
  Value -> Rig.GetControlValue{type: "Rotator"}(Item, bInitial)
SetRotatorAnimationChannelFromItem
  Rig.SetControlValue{type: "Rotator"}(Item, Value, 1.0, bInitial)
GetTransformAnimationChannel
  Value -> Rig.GetControlValue{type: "Transform"}(channel(Control, Channel), bInitial)
SetTransformAnimationChannel
  Rig.SetControlValue{type: "Transform"}(channel(Control, Channel), Value, 1.0, bInitial)
GetTransformAnimationChannelFromItem
  Value -> Rig.GetControlValue{type: "Transform"}(Item, bInitial)
SetTransformAnimationChannelFromItem
  Rig.SetControlValue{type: "Transform"}(Item, Value, 1.0, bInitial)
)";

constexpr StringView Shapes = R"(
GetControlOffset
  OffsetTransform -> Rig.GetControlOffset(control(Control), Space, true)
SetControlOffset
  Rig.SetControlOffset(control(Control), Offset, Space)
  Offset -> Offset
SetControlTranslationOffset
  now = Rig.GetControlOffset(control(Control), Space, true)
  Rig.SetControlOffset(control(Control), Rig.Math.MakeTransform(Offset, now.Offset.Rotation,
    now.Offset.Scale3D), Space)
  Offset -> Offset
SetControlRotationOffset
  now = Rig.GetControlOffset(control(Control), Space, true)
  Rig.SetControlOffset(control(Control), Rig.Math.MakeTransform(now.Offset.Translation, Offset,
    now.Offset.Scale3D), Space)
  Offset -> Offset
SetControlScaleOffset
  now = Rig.GetControlOffset(control(Control), Space, true)
  Rig.SetControlOffset(control(Control), Rig.Math.MakeTransform(now.Offset.Translation,
    now.Offset.Rotation, Scale), Space)
  Scale -> Scale

GetShapeTransform
  shape = Rig.GetControlShape(control(Control))
  Transform -> shape.ShapeTransform
SetShapeTransform
  shape = Rig.GetControlShape(control(Control))
  Rig.SetControlShape(control(Control), shape.Visible, shape.Color, shape.Shape, Transform)
GetControlColor
  shape = Rig.GetControlShape(control(Control))
  Color -> shape.Color
SetControlColor
  Rig.SetControlColor(control(Control), Color)
GetControlVisibility
  shape = Rig.GetControlShape(Item)
  bVisible -> shape.Visible
SetControlVisibility
  when isNone(Item) is false
    Rig.SetControlVisibility(Item, bVisible)
    drop Pattern
  when isNone(Item) is true
    when isNone(Pattern) is true
      skip
    when isNone(Pattern) is false
      none it finds the controls by a pattern; use Get Items and For Each instead
HierarchyGetShapeSettings
  shape = Rig.GetControlShape(Item)
  Settings.bVisible -> shape.Visible
  Settings.Name -> shape.Shape
  Settings.Color -> shape.Color
  Settings.Transform -> shape.ShapeTransform
HierarchySetShapeSettings
  Rig.SetControlShape(Item, Settings.bVisible, Settings.Color, Settings.Name, Settings.Transform)
# Only the editor uses which controls move along.
GetControlDrivenList
  Driven -> []
  drop Control
SetControlDrivenList
  skip
)";

constexpr StringView Elements = R"(
HierarchyReset
  none Rocks starts the construction event with the elements of the asset
HierarchyImportFromSkeleton
  done = Rig.ImportBones(bIncludeCurves)
  Items -> done.Items
  when isNone(NameSpace) is false
    differs the names of the bones have no name space in front
  drop bIncludeMeshSockets unless false
  drop bIncludeVirtualBones
HierarchyRemoveElement
  done = Rig.RemoveItem(Item)
  bSuccess -> done.Removed
HierarchyAddBone
  made = Rig.AddBone(Parent, Name, Transform, Space)
  Item -> made.Item
HierarchyAddNull
  made = Rig.AddPivot(Parent, Name, Transform, Space)
  Item -> made.Item
HierarchyAddSocket
  made = Rig.AddSocket(Parent, Name, Transform, Space, Color, Description)
  Item -> made.Item
)";

// 한 축만 막은 제한의 나머지 축에는 닿지 않는 수를 적는다. 처음 값이 global이면 만든 뒤에 그
// 자리를 기준으로 바꿔 쓴다.
constexpr StringView Controls = R"(
HierarchyAddControlFloat
  made = Rig.AddControl{type: pick(Settings.bIsScale, "ScaleFloat", "Float"),
    role: pick(Settings.Proxy.bIsProxy, "Proxy", pick(Settings.bSelectable, "Animated",
    "Display")), primaryAxis: Settings.PrimaryAxis, hasMinimum: Settings.Limits.Limit.bMinimum,
    hasMaximum: Settings.Limits.Limit.bMaximum}(Parent, Name, OffsetTransform, OffsetSpace,
    ValueFloat?: InitialValue, ValueScaleFloat?: InitialValue,
    MinimumFloat?: Settings.Limits.MinValue, MinimumScaleFloat?: Settings.Limits.MinValue,
    MaximumFloat?: Settings.Limits.MaxValue, MaximumScaleFloat?: Settings.Limits.MaxValue,
    Shape: Settings.Shape.Name, Color: Settings.Shape.Color,
    ShapeTransform: Settings.Shape.Transform, Visible: Settings.Shape.bVisible)
  Item -> made.Item
  when isNone(Settings.DisplayName) is false
    Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Settings.DisplayName)
  drop Settings.Limits.bDrawLimits
  drop Settings.Proxy.DrivenControls
  drop Settings.Proxy.ShapeVisibility
HierarchyAddControlInteger
  made = Rig.AddControl{type: "Int", role: pick(Settings.Proxy.bIsProxy, "Proxy",
    pick(Settings.bSelectable, "Animated", "Display")), primaryAxis: Settings.PrimaryAxis,
    hasMinimum: Settings.Limits.Limit.bMinimum,
    hasMaximum: Settings.Limits.Limit.bMaximum}(Parent, Name, OffsetTransform, OffsetSpace,
    ValueInt: InitialValue, MinimumInt?: Settings.Limits.MinValue,
    MaximumInt?: Settings.Limits.MaxValue, Shape: Settings.Shape.Name,
    Color: Settings.Shape.Color, ShapeTransform: Settings.Shape.Transform,
    Visible: Settings.Shape.bVisible)
  Item -> made.Item
  when isNone(Settings.DisplayName) is false
    Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Settings.DisplayName)
  drop Settings.Limits.bDrawLimits
  drop Settings.Proxy.DrivenControls
  drop Settings.Proxy.ShapeVisibility
  when isNone(Settings.ControlEnum) is false
    differs its numbers are not limited to those of its enumeration
HierarchyAddControlVector2D
  made = Rig.AddControl{type: "Vec2", role: pick(Settings.Proxy.bIsProxy, "Proxy",
    pick(Settings.bSelectable, "Animated", "Display")), primaryAxis: Settings.PrimaryAxis,
    hasMinimum: any(Settings.Limits.LimitX.bMinimum, Settings.Limits.LimitY.bMinimum),
    hasMaximum: any(Settings.Limits.LimitX.bMaximum, Settings.Limits.LimitY.bMaximum)}(Parent,
    Name, OffsetTransform, OffsetSpace, ValueVec2: InitialValue,
    MinimumVec2?: Rig.Math.MakeVector2D(pick(Settings.Limits.LimitX.bMinimum,
    Settings.Limits.MinValue.X, -1000000000000.0), pick(Settings.Limits.LimitY.bMinimum,
    Settings.Limits.MinValue.Y, -1000000000000.0)),
    MaximumVec2?: Rig.Math.MakeVector2D(pick(Settings.Limits.LimitX.bMaximum,
    Settings.Limits.MaxValue.X, 1000000000000.0), pick(Settings.Limits.LimitY.bMaximum,
    Settings.Limits.MaxValue.Y, 1000000000000.0)), Shape: Settings.Shape.Name,
    Color: Settings.Shape.Color, ShapeTransform: Settings.Shape.Transform,
    Visible: Settings.Shape.bVisible)
  Item -> made.Item
  when isNone(Settings.DisplayName) is false
    Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Settings.DisplayName)
  drop Settings.Limits.bDrawLimits
  drop Settings.Proxy.DrivenControls
  drop Settings.Proxy.ShapeVisibility
  drop Settings.FilteredChannels
HierarchyAddControlVector
  made = Rig.AddControl{type: pick(Settings.bIsPosition, "Position", "Scale"),
    role: pick(Settings.Proxy.bIsProxy, "Proxy", pick(Settings.bSelectable, "Animated",
    "Display")), hasMinimum: any(Settings.Limits.LimitX.bMinimum,
    Settings.Limits.LimitY.bMinimum, Settings.Limits.LimitZ.bMinimum),
    hasMaximum: any(Settings.Limits.LimitX.bMaximum, Settings.Limits.LimitY.bMaximum,
    Settings.Limits.LimitZ.bMaximum)}(Parent, Name, OffsetTransform, OffsetSpace,
    ValuePosition?: InitialValue, ValueScale?: InitialValue,
    MinimumPosition?: Rig.Math.MakeVector(pick(Settings.Limits.LimitX.bMinimum,
    Settings.Limits.MinValue.X, -1000000000000.0), pick(Settings.Limits.LimitY.bMinimum,
    Settings.Limits.MinValue.Y, -1000000000000.0), pick(Settings.Limits.LimitZ.bMinimum,
    Settings.Limits.MinValue.Z, -1000000000000.0)),
    MinimumScale?: Rig.Math.MakeVector(pick(Settings.Limits.LimitX.bMinimum,
    Settings.Limits.MinValue.X, -1000000000000.0), pick(Settings.Limits.LimitY.bMinimum,
    Settings.Limits.MinValue.Y, -1000000000000.0), pick(Settings.Limits.LimitZ.bMinimum,
    Settings.Limits.MinValue.Z, -1000000000000.0)),
    MaximumPosition?: Rig.Math.MakeVector(pick(Settings.Limits.LimitX.bMaximum,
    Settings.Limits.MaxValue.X, 1000000000000.0), pick(Settings.Limits.LimitY.bMaximum,
    Settings.Limits.MaxValue.Y, 1000000000000.0), pick(Settings.Limits.LimitZ.bMaximum,
    Settings.Limits.MaxValue.Z, 1000000000000.0)),
    MaximumScale?: Rig.Math.MakeVector(pick(Settings.Limits.LimitX.bMaximum,
    Settings.Limits.MaxValue.X, 1000000000000.0), pick(Settings.Limits.LimitY.bMaximum,
    Settings.Limits.MaxValue.Y, 1000000000000.0), pick(Settings.Limits.LimitZ.bMaximum,
    Settings.Limits.MaxValue.Z, 1000000000000.0)), Shape: Settings.Shape.Name,
    Color: Settings.Shape.Color, ShapeTransform: Settings.Shape.Transform,
    Visible: Settings.Shape.bVisible)
  Item -> made.Item
  when isNone(Settings.DisplayName) is false
    Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Settings.DisplayName)
  when Settings.InitialSpace is GlobalSpace
    when Settings.bIsPosition is true
      origin = Rig.GetControlOffset(made.Item, "Global", true)
      local = Rig.Math.InverseTransformPoint(InitialValue, origin.Offset)
      Rig.SetControlValue{type: "Vec3"}(made.Item, local.Result, 1.0, true)
      Rig.SetControlValue{type: "Vec3"}(made.Item, local.Result)
    when Settings.bIsPosition is false
      when isNone(Parent) is false
        parent = Rig.GetTransform(Parent, "Global")
        local = Rig.Math.Multiply(InitialValue, parent.Transform.Scale3D)
        Rig.SetControlValue{type: "Vec3"}(made.Item, local.Result, 1.0, true)
        Rig.SetControlValue{type: "Vec3"}(made.Item, local.Result)
  drop Settings.Limits.bDrawLimits
  drop Settings.Proxy.DrivenControls
  drop Settings.Proxy.ShapeVisibility
  drop Settings.FilteredChannels
HierarchyAddControlRotator
  made = Rig.AddControl{type: "Rotator", role: pick(Settings.Proxy.bIsProxy, "Proxy",
    pick(Settings.bSelectable, "Animated", "Display")),
    rotationOrder: pick(Settings.bUsePreferredRotationOrder, Settings.PreferredRotationOrder,
    "XYZ"), hasMinimum: any(Settings.Limits.LimitPitch.bMinimum,
    Settings.Limits.LimitYaw.bMinimum, Settings.Limits.LimitRoll.bMinimum),
    hasMaximum: any(Settings.Limits.LimitPitch.bMaximum, Settings.Limits.LimitYaw.bMaximum,
    Settings.Limits.LimitRoll.bMaximum)}(Parent, Name, OffsetTransform, OffsetSpace,
    ValueRotator: pick(Settings.bUsePreferredRotationOrder,
    Rig.Math.RotationToEuler(Rig.Math.EulerToRotation(InitialValue, "XYZ"),
    Settings.PreferredRotationOrder), InitialValue),
    MinimumRotator?: Rig.Math.MakeRotator(pick(Settings.Limits.LimitPitch.bMinimum,
    Settings.Limits.MinValue.Pitch, -1000000000000.0), pick(Settings.Limits.LimitYaw.bMinimum,
    Settings.Limits.MinValue.Yaw, -1000000000000.0), pick(Settings.Limits.LimitRoll.bMinimum,
    Settings.Limits.MinValue.Roll, -1000000000000.0)),
    MaximumRotator?: Rig.Math.MakeRotator(pick(Settings.Limits.LimitPitch.bMaximum,
    Settings.Limits.MaxValue.Pitch, 1000000000000.0), pick(Settings.Limits.LimitYaw.bMaximum,
    Settings.Limits.MaxValue.Yaw, 1000000000000.0), pick(Settings.Limits.LimitRoll.bMaximum,
    Settings.Limits.MaxValue.Roll, 1000000000000.0)), Shape: Settings.Shape.Name,
    Color: Settings.Shape.Color, ShapeTransform: Settings.Shape.Transform,
    Visible: Settings.Shape.bVisible)
  Item -> made.Item
  when isNone(Settings.DisplayName) is false
    Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Settings.DisplayName)
  when Settings.InitialSpace is GlobalSpace
    origin = Rig.GetControlOffset(made.Item, "Global", true)
    local = Rig.Math.MakeRelative(Rig.Math.MakeTransform(
      Rotation: Rig.Math.EulerToRotation(InitialValue, "XYZ")), origin.Offset)
    angles = Rig.Math.RotationToEuler(local.Result.Rotation,
      pick(Settings.bUsePreferredRotationOrder, Settings.PreferredRotationOrder, "XYZ"))
    Rig.SetControlValue{type: "Rotator"}(made.Item, angles.Result, 1.0, true)
    Rig.SetControlValue{type: "Rotator"}(made.Item, angles.Result)
  when Settings.bUsePreferredRotationOrder is true
    when any(Settings.Limits.LimitPitch.bMinimum, Settings.Limits.LimitPitch.bMaximum,
      Settings.Limits.LimitYaw.bMinimum, Settings.Limits.LimitYaw.bMaximum,
      Settings.Limits.LimitRoll.bMinimum, Settings.Limits.LimitRoll.bMaximum) is true
      differs Unreal limits the angles in the XYZ order, and Rocks in the order of the control
  drop Settings.Limits.bDrawLimits
  drop Settings.Proxy.DrivenControls
  drop Settings.Proxy.ShapeVisibility
  drop Settings.FilteredChannels
HierarchyAddControlTransform
  made = Rig.AddControl{type: "Transform", role: pick(Settings.Proxy.bIsProxy, "Proxy",
    pick(Settings.bSelectable, "Animated", "Display")),
    rotationOrder: pick(Settings.bUsePreferredRotationOrder, Settings.PreferredRotationOrder,
    "XYZ"), hasMinimum: any(Settings.Limits.LimitTranslationX.bMinimum,
    Settings.Limits.LimitTranslationY.bMinimum, Settings.Limits.LimitTranslationZ.bMinimum,
    Settings.Limits.LimitPitch.bMinimum, Settings.Limits.LimitYaw.bMinimum,
    Settings.Limits.LimitRoll.bMinimum, Settings.Limits.LimitScaleX.bMinimum,
    Settings.Limits.LimitScaleY.bMinimum, Settings.Limits.LimitScaleZ.bMinimum),
    hasMaximum: any(Settings.Limits.LimitTranslationX.bMaximum,
    Settings.Limits.LimitTranslationY.bMaximum, Settings.Limits.LimitTranslationZ.bMaximum,
    Settings.Limits.LimitPitch.bMaximum, Settings.Limits.LimitYaw.bMaximum,
    Settings.Limits.LimitRoll.bMaximum, Settings.Limits.LimitScaleX.bMaximum,
    Settings.Limits.LimitScaleY.bMaximum, Settings.Limits.LimitScaleZ.bMaximum)}(Parent, Name,
    OffsetTransform, OffsetSpace, ValueTransformTranslation: InitialValue.Translation,
    ValueTransformRotation: Rig.Math.RotationToEuler(InitialValue.Rotation,
    pick(Settings.bUsePreferredRotationOrder, Settings.PreferredRotationOrder, "XYZ")),
    ValueTransformScale: InitialValue.Scale3D,
    MinimumTransformTranslation?: Rig.Math.MakeVector(pick(Settings.Limits.LimitTranslationX.bMinimum,
    Settings.Limits.MinValue.Location.X, -1000000000000.0),
    pick(Settings.Limits.LimitTranslationY.bMinimum, Settings.Limits.MinValue.Location.Y,
    -1000000000000.0), pick(Settings.Limits.LimitTranslationZ.bMinimum,
    Settings.Limits.MinValue.Location.Z, -1000000000000.0)),
    MinimumTransformRotation?: Rig.Math.MakeRotator(pick(Settings.Limits.LimitPitch.bMinimum,
    Settings.Limits.MinValue.Rotation.Pitch, -1000000000000.0),
    pick(Settings.Limits.LimitYaw.bMinimum, Settings.Limits.MinValue.Rotation.Yaw,
    -1000000000000.0), pick(Settings.Limits.LimitRoll.bMinimum,
    Settings.Limits.MinValue.Rotation.Roll, -1000000000000.0)),
    MinimumTransformScale?: Rig.Math.MakeVector(pick(Settings.Limits.LimitScaleX.bMinimum,
    Settings.Limits.MinValue.Scale.X, -1000000000000.0),
    pick(Settings.Limits.LimitScaleY.bMinimum, Settings.Limits.MinValue.Scale.Y,
    -1000000000000.0), pick(Settings.Limits.LimitScaleZ.bMinimum,
    Settings.Limits.MinValue.Scale.Z, -1000000000000.0)),
    MaximumTransformTranslation?: Rig.Math.MakeVector(pick(Settings.Limits.LimitTranslationX.bMaximum,
    Settings.Limits.MaxValue.Location.X, 1000000000000.0),
    pick(Settings.Limits.LimitTranslationY.bMaximum, Settings.Limits.MaxValue.Location.Y,
    1000000000000.0), pick(Settings.Limits.LimitTranslationZ.bMaximum,
    Settings.Limits.MaxValue.Location.Z, 1000000000000.0)),
    MaximumTransformRotation?: Rig.Math.MakeRotator(pick(Settings.Limits.LimitPitch.bMaximum,
    Settings.Limits.MaxValue.Rotation.Pitch, 1000000000000.0),
    pick(Settings.Limits.LimitYaw.bMaximum, Settings.Limits.MaxValue.Rotation.Yaw,
    1000000000000.0), pick(Settings.Limits.LimitRoll.bMaximum,
    Settings.Limits.MaxValue.Rotation.Roll, 1000000000000.0)),
    MaximumTransformScale?: Rig.Math.MakeVector(pick(Settings.Limits.LimitScaleX.bMaximum,
    Settings.Limits.MaxValue.Scale.X, 1000000000000.0),
    pick(Settings.Limits.LimitScaleY.bMaximum, Settings.Limits.MaxValue.Scale.Y,
    1000000000000.0), pick(Settings.Limits.LimitScaleZ.bMaximum,
    Settings.Limits.MaxValue.Scale.Z, 1000000000000.0)), Shape: Settings.Shape.Name,
    Color: Settings.Shape.Color, ShapeTransform: Settings.Shape.Transform,
    Visible: Settings.Shape.bVisible)
  Item -> made.Item
  when isNone(Settings.DisplayName) is false
    Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Settings.DisplayName)
  when Settings.InitialSpace is GlobalSpace
    origin = Rig.GetControlOffset(made.Item, "Global", true)
    local = Rig.Math.MakeRelative(InitialValue, origin.Offset)
    Rig.SetControlValue{type: "Transform"}(made.Item, local.Result, 1.0, true)
    Rig.SetControlValue{type: "Transform"}(made.Item, local.Result)
  when Settings.bUsePreferredRotationOrder is true
    when any(Settings.Limits.LimitPitch.bMinimum, Settings.Limits.LimitPitch.bMaximum,
      Settings.Limits.LimitYaw.bMinimum, Settings.Limits.LimitYaw.bMaximum,
      Settings.Limits.LimitRoll.bMinimum, Settings.Limits.LimitRoll.bMaximum) is true
      differs Unreal limits the angles in the XYZ order, and Rocks in the order of the control
  drop Settings.Limits.bDrawLimits
  drop Settings.Proxy.DrivenControls
  drop Settings.Proxy.ShapeVisibility
  drop Settings.FilteredChannels
)";

// UE는 채널을 보이는 이름으로 찾는다. 같은 이름의 요소가 있으면 Rocks가 이름에 번호를 붙이므로
// 원래 이름을 메타데이터로 남긴다.
constexpr StringView AddedChannels = R"(
HierarchyAddAnimationChannelBool
  made = Rig.AddControl{type: "Bool", role: "Channel"}(Parent, Name, ValueBool: InitialValue)
  Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Name)
  Item -> made.Item
  drop MinimumValue
  drop MaximumValue
  drop LimitsEnabled
HierarchyAddAnimationChannelFloat
  made = Rig.AddControl{type: "Float", role: "Channel",
    hasMinimum: LimitsEnabled.Enabled.bMinimum,
    hasMaximum: LimitsEnabled.Enabled.bMaximum}(Parent, Name, ValueFloat: InitialValue,
    MinimumFloat?: MinimumValue, MaximumFloat?: MaximumValue)
  Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Name)
  Item -> made.Item
HierarchyAddAnimationChannelScaleFloat
  made = Rig.AddControl{type: "ScaleFloat", role: "Channel",
    hasMinimum: LimitsEnabled.Enabled.bMinimum,
    hasMaximum: LimitsEnabled.Enabled.bMaximum}(Parent, Name, ValueScaleFloat: InitialValue,
    MinimumScaleFloat?: MinimumValue, MaximumScaleFloat?: MaximumValue)
  Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Name)
  Item -> made.Item
HierarchyAddAnimationChannelInteger
  made = Rig.AddControl{type: "Int", role: "Channel",
    hasMinimum: LimitsEnabled.Enabled.bMinimum,
    hasMaximum: LimitsEnabled.Enabled.bMaximum}(Parent, Name, ValueInt: InitialValue,
    MinimumInt?: MinimumValue, MaximumInt?: MaximumValue)
  Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Name)
  Item -> made.Item
  when isNone(ControlEnum) is false
    differs its numbers are not limited to those of its enumeration
HierarchyAddAnimationChannelVector2D
  made = Rig.AddControl{type: "Vec2", role: "Channel", hasMinimum: any(LimitsEnabled.X.bMinimum,
    LimitsEnabled.Y.bMinimum), hasMaximum: any(LimitsEnabled.X.bMaximum,
    LimitsEnabled.Y.bMaximum)}(Parent, Name, ValueVec2: InitialValue,
    MinimumVec2?: Rig.Math.MakeVector2D(pick(LimitsEnabled.X.bMinimum, MinimumValue.X,
    -1000000000000.0), pick(LimitsEnabled.Y.bMinimum, MinimumValue.Y, -1000000000000.0)),
    MaximumVec2?: Rig.Math.MakeVector2D(pick(LimitsEnabled.X.bMaximum, MaximumValue.X,
    1000000000000.0), pick(LimitsEnabled.Y.bMaximum, MaximumValue.Y, 1000000000000.0)))
  Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Name)
  Item -> made.Item
HierarchyAddAnimationChannelVector
  made = Rig.AddControl{type: "Position", role: "Channel",
    hasMinimum: any(LimitsEnabled.X.bMinimum, LimitsEnabled.Y.bMinimum,
    LimitsEnabled.Z.bMinimum), hasMaximum: any(LimitsEnabled.X.bMaximum,
    LimitsEnabled.Y.bMaximum, LimitsEnabled.Z.bMaximum)}(Parent, Name,
    ValuePosition: InitialValue,
    MinimumPosition?: Rig.Math.MakeVector(pick(LimitsEnabled.X.bMinimum, MinimumValue.X,
    -1000000000000.0), pick(LimitsEnabled.Y.bMinimum, MinimumValue.Y, -1000000000000.0),
    pick(LimitsEnabled.Z.bMinimum, MinimumValue.Z, -1000000000000.0)),
    MaximumPosition?: Rig.Math.MakeVector(pick(LimitsEnabled.X.bMaximum, MaximumValue.X,
    1000000000000.0), pick(LimitsEnabled.Y.bMaximum, MaximumValue.Y, 1000000000000.0),
    pick(LimitsEnabled.Z.bMaximum, MaximumValue.Z, 1000000000000.0)))
  Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Name)
  Item -> made.Item
HierarchyAddAnimationChannelScaleVector
  made = Rig.AddControl{type: "Scale", role: "Channel",
    hasMinimum: any(LimitsEnabled.X.bMinimum, LimitsEnabled.Y.bMinimum,
    LimitsEnabled.Z.bMinimum), hasMaximum: any(LimitsEnabled.X.bMaximum,
    LimitsEnabled.Y.bMaximum, LimitsEnabled.Z.bMaximum)}(Parent, Name, ValueScale: InitialValue,
    MinimumScale?: Rig.Math.MakeVector(pick(LimitsEnabled.X.bMinimum, MinimumValue.X,
    -1000000000000.0), pick(LimitsEnabled.Y.bMinimum, MinimumValue.Y, -1000000000000.0),
    pick(LimitsEnabled.Z.bMinimum, MinimumValue.Z, -1000000000000.0)),
    MaximumScale?: Rig.Math.MakeVector(pick(LimitsEnabled.X.bMaximum, MaximumValue.X,
    1000000000000.0), pick(LimitsEnabled.Y.bMaximum, MaximumValue.Y, 1000000000000.0),
    pick(LimitsEnabled.Z.bMaximum, MaximumValue.Z, 1000000000000.0)))
  Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Name)
  Item -> made.Item
HierarchyAddAnimationChannelRotator
  made = Rig.AddControl{type: "Rotator", role: "Channel",
    hasMinimum: any(LimitsEnabled.Pitch.bMinimum, LimitsEnabled.Yaw.bMinimum,
    LimitsEnabled.Roll.bMinimum), hasMaximum: any(LimitsEnabled.Pitch.bMaximum,
    LimitsEnabled.Yaw.bMaximum, LimitsEnabled.Roll.bMaximum)}(Parent, Name,
    ValueRotator: InitialValue,
    MinimumRotator?: Rig.Math.MakeRotator(pick(LimitsEnabled.Pitch.bMinimum, MinimumValue.Pitch,
    -1000000000000.0), pick(LimitsEnabled.Yaw.bMinimum, MinimumValue.Yaw, -1000000000000.0),
    pick(LimitsEnabled.Roll.bMinimum, MinimumValue.Roll, -1000000000000.0)),
    MaximumRotator?: Rig.Math.MakeRotator(pick(LimitsEnabled.Pitch.bMaximum, MaximumValue.Pitch,
    1000000000000.0), pick(LimitsEnabled.Yaw.bMaximum, MaximumValue.Yaw, 1000000000000.0),
    pick(LimitsEnabled.Roll.bMaximum, MaximumValue.Roll, 1000000000000.0)))
  Rig.SetMetadata{type: "Name", scope: "Rig"}(made.Item, "DisplayName", Name)
  Item -> made.Item
)";

constexpr StringView Prefix = "RigUnit_";

constexpr ExchangeRigTableText Tables[] = {
    {Prefix, Values},   {Prefix, Channels}, {Prefix, Shapes},
    {Prefix, Elements}, {Prefix, Controls}, {Prefix, AddedChannels},
};

} // namespace exchange_rig_control_table

Span<const ExchangeRigTableText> ExchangeRigControlTables() noexcept {
    return exchange_rig_control_table::Tables;
}

} // namespace rocks::exchange_detail
