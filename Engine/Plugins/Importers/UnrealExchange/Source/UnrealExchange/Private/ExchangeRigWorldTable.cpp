#include "ExchangeRigWorldTable.h"

namespace rocks::exchange_detail {

namespace exchange_rig_world_table {

// UE의 물음은 프로젝트 설정의 번호로 채널을 부른다. 번호가 정해진 것은 엔진의 것뿐이다.
constexpr StringView Traces = R"(
LineTraceByTraceChannel
  hit = Rig.LineTrace{filter: "Channel"}(Start, End, Channel: enum(TraceChannel, TraceTypeQuery1=Visibility,
    TraceTypeQuery2=Camera))
  bHit -> hit.Hit
  HitLocation -> hit.Position
  HitNormal -> hit.Normal
LineTraceByObjectTypes
  hit = Rig.LineTrace{filter: "ObjectTypes"}(Start, End, ObjectTypes: enum(ObjectTypes,
    ObjectTypeQuery1=WorldStatic, ObjectTypeQuery2=WorldDynamic, ObjectTypeQuery3=Pawn,
    ObjectTypeQuery4=PhysicsBody, ObjectTypeQuery5=Vehicle, ObjectTypeQuery6=Destructible))
  bHit -> hit.Hit
  HitLocation -> hit.Position
  HitNormal -> hit.Normal
LineTraceByProfile
  hit = Rig.LineTrace{filter: "Profile"}(Start, End, Profile: ProfileName)
  bHit -> hit.Hit
  HitLocation -> hit.Position
  HitNormal -> hit.Normal
SphereTraceByTraceChannel
  hit = Rig.SphereTrace{filter: "Channel"}(Start, End, Radius: Radius, Channel: enum(TraceChannel, TraceTypeQuery1=Visibility,
    TraceTypeQuery2=Camera))
  bHit -> hit.Hit
  HitLocation -> hit.Position
  HitNormal -> hit.Normal
SphereTraceByObjectTypes
  hit = Rig.SphereTrace{filter: "ObjectTypes"}(Start, End, Radius: Radius, ObjectTypes: enum(ObjectTypes,
    ObjectTypeQuery1=WorldStatic, ObjectTypeQuery2=WorldDynamic, ObjectTypeQuery3=Pawn,
    ObjectTypeQuery4=PhysicsBody, ObjectTypeQuery5=Vehicle, ObjectTypeQuery6=Destructible))
  bHit -> hit.Hit
  HitLocation -> hit.Position
  HitNormal -> hit.Normal
SphereTraceByProfile
  hit = Rig.SphereTrace{filter: "Profile"}(Start, End, Radius: Radius, Profile: ProfileName)
  bHit -> hit.Hit
  HitLocation -> hit.Position
  HitNormal -> hit.Normal
)";

constexpr StringView Shapes = R"(
DebugHierarchy
  Rig.Debug.DrawHierarchy{isWholeRig: true}(isEmpty(Items), Items, Scale, Color: Color,
    Thickness: Thickness, Enabled: bEnabled)
  drop WorldOffset unless Identity
DebugPose
  parts = Rig.BreakPose(Pose)
  places = Rig.Math.BreakTransforms(parts.Global)
  Rig.Debug.DrawPoints(places.Translations, Color, 5.0, Enabled: bEnabled)
  differs it draws the positions of the pose only
  drop Items
  drop Scale
  drop Thickness
  drop WorldOffset unless Identity
)";

constexpr StringView Draws = R"(
DebugLineNoSpace
  Rig.Debug.DrawLine(A, B, Color, Thickness, Enabled: bEnabled)
  drop WorldOffset unless Identity
DebugLineStripNoSpace
  Rig.Debug.DrawLineStrip(Points, Color, Thickness, Enabled: bEnabled)
  drop WorldOffset unless Identity
DebugRectangleNoSpace
  half = Rig.Math.Multiply(Scale, 0.5)
  Rig.Debug.DrawRectangle(Transform, Rig.Math.MakeVector2D(half.Result, half.Result), Color,
    Thickness, Enabled: bEnabled)
  drop WorldOffset unless Identity
DebugArcNoSpace
  Rig.Debug.DrawArc(Transform, Radius, Detail, MinimumDegrees, MaximumDegrees, Color, Thickness,
    Enabled: bEnabled)
  drop WorldOffset unless Identity
DebugBoxNoSpace
  center = Rig.Math.Lerp(Box.Min, Box.Max, 0.5)
  half = Rig.Math.Scale(Rig.Math.Subtract(Box.Max, Box.Min), 0.5)
  Rig.Debug.DrawBox(Rig.Math.MakeTransform(center.Result), half.Result, Color, Thickness,
    Enabled: Rig.Logic.And(bEnabled, Box.IsValid))
  drop WorldOffset unless Identity
DebugTransformMutableNoSpace
  when Mode is Axes
    Rig.Debug.DrawAxes(Transform, Scale, Thickness, Enabled: bEnabled)
  when Mode is Point
    Rig.Debug.DrawPoint(Transform.Translation, Color, Scale, Enabled: bEnabled)
  when Mode is Box
    half = Rig.Math.Multiply(Scale, 0.5)
    Rig.Debug.DrawBox(Transform, Rig.Math.MakeVector(half.Result, half.Result, half.Result),
      Color, Thickness, Enabled: bEnabled)
  drop WorldOffset unless Identity
DebugTransformArrayMutableNoSpace
  places = Rig.Math.BreakTransforms(Transforms)
  when Mode is Point
    Rig.Debug.DrawPoints(places.Translations, Color, Scale, Enabled: bEnabled)
  when Mode is Axes Box
    Rig.Debug.DrawPoints(places.Translations, Color, 5.0, Enabled: bEnabled)
    differs it draws the positions only
  when isEmpty(ParentIndices) is false
    differs it does not draw the lines to the parents
  drop Thickness
  drop WorldOffset unless Identity
# UE value nodes draw when they are read. Rocks value nodes only give the value.
VisualDebugVectorNoSpace
  Value -> Value
  differs it passes the value on and draws nothing
  drop bEnabled
  drop Mode
  drop Color
  drop Thickness
  drop Scale
VisualDebugQuatNoSpace VisualDebugTransformNoSpace
  Value -> Value
  differs it passes the value on and draws nothing
  drop bEnabled
  drop Thickness
  drop Scale
IsHostBeingDebugged
  Result -> false
VisualLogArrow VisualLogBox VisualLogCapsule VisualLogCircle VisualLogCone
VisualLogCylinder VisualLogLocation VisualLogOrientedBox VisualLogSegment VisualLogSphere
VisualLogText
  skip
)";

constexpr ExchangeRigTableText Tables[] = {
    {"RigUnit_", Traces}, {"RigUnit_", Shapes}, {"RigVMFunction_", Draws}};

} // namespace exchange_rig_world_table

Span<const ExchangeRigTableText> ExchangeRigWorldTables() noexcept {
    return exchange_rig_world_table::Tables;
}

} // namespace rocks::exchange_detail
