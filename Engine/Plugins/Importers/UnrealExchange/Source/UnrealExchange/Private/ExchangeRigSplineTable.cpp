#include "ExchangeRigSplineTable.h"

namespace rocks::exchange_detail {

namespace exchange_rig_spline_table {

// UE는 만드는 노드가 돌 때마다 스플라인을 비우므로 거기 적은 길이의 제한은 듣지 않는다.
constexpr StringView Makers = R"(
ControlRigSplineFromPoints
  Spline -> Rig.MakeSpline{pointType: "Vec3", splineType: SplineMode, isClosed: bClosed}(Points,
    SamplesPerSegment)
  drop Compression
  drop Stretch
ControlRigSplineFromTransforms
  Spline -> Rig.MakeSpline{pointType: "Transform", splineType: SplineMode, isClosed: bClosed}(
    Transforms, SamplesPerSegment)
  drop Compression
  drop Stretch
)";

// UE의 스플라인은 만든 설정을 담고 있고 점만 바꾼다. Rocks의 스플라인은 표본이라, rig에서
// 스플라인을 만드는 노드들의 설정으로 새로 만든다.
constexpr StringView Changers = R"(
SetSplinePoints
  when any(is(made("SplineMode"),Unknown),is(made("bClosed"),Unknown),is(made("SamplesPerSegment"),Unknown)) is true
    none the splines of the rig are not all made in the same way, so its settings are not known
  Spline -> Rig.MakeSpline{pointType: "Vec3", splineType: made("SplineMode"),
    isClosed: made("bClosed")}(Points, made("SamplesPerSegment"))
  when is(made("Compression"),0.0) is false
    differs the length of its spline is not limited
  when is(made("Stretch"),0.0) is false
    differs the length of its spline is not limited
SetSplineTransforms
  when any(is(made("SplineMode"),Unknown),is(made("bClosed"),Unknown),is(made("SamplesPerSegment"),Unknown)) is true
    none the splines of the rig are not all made in the same way, so its settings are not known
  Spline -> Rig.MakeSpline{pointType: "Transform", splineType: made("SplineMode"),
    isClosed: made("bClosed")}(Transforms, made("SamplesPerSegment"))
  when is(made("Compression"),0.0) is false
    differs the length of its spline is not limited
  when is(made("Stretch"),0.0) is false
    differs the length of its spline is not limited
FitSplineCurveToChainItemArray
  when any(is(made("SplineMode"),Unknown),is(made("bClosed"),Unknown),is(made("SamplesPerSegment"),Unknown)) is true
    none the splines of the rig are not all made in the same way, so its settings are not known
  size = Rig.Array.Length(Spline)
  segments = Rig.Math.Divide(Rig.Math.Subtract(size.Length, 1), made("SamplesPerSegment"))
  when made("bClosed") is true
    places = Rig.PointsFromChain{isClosed: true}(Items, segments.Result)
    Spline -> Rig.MakeSpline{pointType: "Transform", splineType: made("SplineMode"),
      isClosed: true}(places.Points, made("SamplesPerSegment"))
  when made("bClosed") is false
    places = Rig.PointsFromChain(Items, Rig.Math.Add(segments.Result, 1))
    Spline -> Rig.MakeSpline{pointType: "Transform", splineType: made("SplineMode")}(
      places.Points, made("SamplesPerSegment"))
  when is(made("Compression"),0.0) is false
    differs the length of its spline is not limited
  when is(made("Stretch"),0.0) is false
    differs the length of its spline is not limited
)";

constexpr StringView Readers = R"(
PositionFromControlRigSpline
  place = Rig.SampleSpline(Spline, U)
  Position -> place.Transform.Translation
TangentFromControlRigSpline
  place = Rig.SampleSpline(Spline, U)
  Tangent -> place.Tangent
TransformFromControlRigSpline
  Transform -> Rig.SampleSpline{upKind: "Direction"}(Spline, U, {"X": 1.0, "Y": 0.0, "Z": 0.0},
    {"X": 0.0, "Y": 1.0, "Z": 0.0}, Up: UpVector, Roll: Roll)
# Without an axis it is the rotation of the sample itself.
TransformFromControlRigSpline2
  Transform -> Rig.SampleSpline(Spline, U,
    pick(isIdentity(PrimaryAxis), {"X": 1.0, "Y": 0.0, "Z": 0.0}, PrimaryAxis),
    pick(isIdentity(SecondaryAxis), {"X": 0.0, "Y": 0.0, "Z": 1.0}, SecondaryAxis))
GetLengthAtParamControlRigSpline
  place = Rig.SampleSpline(Spline, U)
  Length -> place.Length
GetLengthControlRigSpline
  Length -> Rig.SplineLength(Spline)
ParameterAtPercentage
  place = Rig.SampleSpline{ratioBy: "Length"}(Spline, Percentage)
  U -> place.U
ClosestParameterFromControlRigSpline
  U -> Rig.ClosestOnSpline(Spline, Position)
DrawControlRigSpline
  Rig.Debug.DrawSpline(Spline, Color, Thickness)
  drop Detail
)";

constexpr StringView Followers = R"(
SplineConstraint
  Rig.SplineConstraint{alignment: Alignment}(Items, Spline, Minimum, Maximum,
    pick(isIdentity(PrimaryAxis), {"X": 1.0, "Y": 0.0, "Z": 0.0}, PrimaryAxis),
    pick(isIdentity(SecondaryAxis), {"X": 0.0, "Y": 0.0, "Z": 1.0}, SecondaryAxis),
    MoveChildren: bPropagateToChildren)
  when is(Maximum,1.0) is false
    when Alignment is Stretched
      differs the chain ends at the maximum, and Unreal multiplies the maximum in twice
    when Alignment is Front
      differs the chain leaves the spline at the maximum, and Unreal does not use the maximum
FitChainToSplineCurveItemArray
  Rig.FitChainOnSpline{alignment: Alignment, poleKind: "Position"}(Items, Spline, Minimum,
    Maximum, PrimaryAxis, SecondaryAxis, Pole: PoleVectorPosition, Weight: Weight,
    MoveChildren: bPropagateToChildren)
  when isEmpty(Rotations) is false
    Rig.DistributeRotation(Items, Rotations.Rotation, Rotations.Ratio, RotationEaseType,
      Weight: Weight, MoveChildren: bPropagateToChildren)
  drop SamplingPrecision
  drop RotationEaseType
  drop DebugSettings
)";

constexpr StringView Prefix = "RigUnit_";

constexpr ExchangeRigTableText Tables[] = {
    {Prefix, Makers}, {Prefix, Changers}, {Prefix, Readers}, {Prefix, Followers}};

} // namespace exchange_rig_spline_table

Span<const ExchangeRigTableText> ExchangeRigSplineTables() noexcept {
    return exchange_rig_spline_table::Tables;
}

} // namespace rocks::exchange_detail
