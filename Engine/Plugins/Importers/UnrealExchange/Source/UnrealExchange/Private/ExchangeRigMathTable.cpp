#include "ExchangeRigMathTable.h"

namespace rocks::exchange_detail {

namespace exchange_rig_math_table {

// 회전의 "오일러 벡터"는 X와 Y의 부호가 FRotator와 반대다(UE QuatFromEuler의 기본).
constexpr StringView Numbers = R"(
MathBoolConstTrue
  Value -> true
MathBoolConstFalse
  Value -> false
MathBoolNot
  Result -> Rig.Logic.Not(Value)
MathBoolAnd
  Result -> Rig.Logic.And(A, B)
MathBoolNand2
  Result -> Rig.Logic.Nand(A, B)
MathBoolOr
  Result -> Rig.Logic.Or(A, B)
MathBoolToFloat
  Result -> Rig.If(Value, 1.0, 0.0)
MathBoolToInteger
  Result -> Rig.If(Value, 1, 0)
MathBoolAny
  Result -> Rig.Logic.AnyTrue(Array)
  IsEmpty -> Rig.Array.IsEmpty(Array)
MathBoolAll
  Result -> Rig.Logic.AllTrue(Array)
  IsEmpty -> Rig.Array.IsEmpty(Array)

MathFloatConstPi MathDoubleConstPi
  Value -> 3.141592653589793
MathFloatConstHalfPi MathDoubleConstHalfPi
  Value -> 1.5707963267948966
MathFloatConstTwoPi MathDoubleConstTwoPi
  Value -> 6.283185307179586
MathFloatConstE MathDoubleConstE
  Value -> 2.718281828459045

MathFloatAdd MathDoubleAdd MathIntAdd MathVectorAdd MathColorAdd
  Result -> Rig.Math.Add(A, B)
MathFloatSub MathDoubleSub MathIntSub MathVectorSub MathColorSub
  Result -> Rig.Math.Subtract(A, B)
MathFloatMul MathDoubleMul MathIntMul MathVectorMul MathColorMul
  Result -> Rig.Math.Multiply(A, B)
MathFloatDiv MathDoubleDiv MathIntDiv MathVectorDiv
  Result -> Rig.Math.Divide(A, B)
MathFloatMod MathDoubleMod MathIntMod MathVectorMod
  Result -> Rig.Math.Modulo(A, B)
MathFloatMin MathDoubleMin MathIntMin MathVectorMin
  Result -> Rig.Math.Minimum(A, B)
MathFloatMax MathDoubleMax MathIntMax MathVectorMax
  Result -> Rig.Math.Maximum(A, B)
MathFloatPow MathDoublePow MathIntPow
  Result -> Rig.Math.Power(A, B)
MathFloatSqrt MathDoubleSqrt
  Result -> Rig.Math.SquareRoot(Value)
MathFloatNegate MathDoubleNegate MathIntNegate MathVectorNegate
  Result -> Rig.Math.Negate(Value)
MathFloatAbs MathDoubleAbs MathIntAbs MathVectorAbs
  Result -> Rig.Math.Absolute(Value)
MathFloatOneMinus MathDoubleOneMinus
  Result -> Rig.Math.OneMinus(Value)
MathFloatFloor MathDoubleFloor
  Result -> Rig.Math.Floor(Value)
  Int -> Rig.Math.FloorToInt(Value)
MathFloatCeil MathDoubleCeil
  Result -> Rig.Math.Ceiling(Value)
  Int -> Rig.Math.CeilingToInt(Value)
MathFloatRound MathDoubleRound
  Result -> Rig.Math.Round(Value)
  Int -> Rig.Math.RoundToInt(Value)
MathVectorFloor
  Result -> Rig.Math.Floor(Value)
MathVectorCeil
  Result -> Rig.Math.Ceiling(Value)
MathVectorRound
  Result -> Rig.Math.Round(Value)
MathFloatToInt MathDoubleToInt
  Result -> Rig.Math.FloorToInt(Value)
MathFloatToDouble MathDoubleToFloat
  Result -> Value
MathIntToFloat MathIntToDouble
  Result -> Rig.Math.ToFloat(Value)
MathFloatSign MathDoubleSign MathIntSign MathVectorSign
  Result -> Rig.Math.Sign(Value)
MathFloatClamp MathDoubleClamp MathIntClamp MathVectorClamp
  Result -> Rig.Math.Clamp(Value, Minimum, Maximum)
MathFloatWrap MathDoubleWrap
  Result -> Rig.Math.Wrap(Value, Minimum, Maximum)
MathFloatLerp MathDoubleLerp MathVectorLerp MathColorLerp MathQuaternionSlerp MathTransformLerp
  Result -> Rig.Math.Lerp(A, B, T)
MathFloatRemap MathDoubleRemap MathVectorRemap
  Result -> Rig.Math.Remap(Value, SourceMinimum, SourceMaximum, TargetMinimum, TargetMaximum,
    bClamp)
MathFloatGreater MathDoubleGreater MathIntGreater
  Result -> Rig.Logic.Greater(A, B)
MathFloatLess MathDoubleLess MathIntLess
  Result -> Rig.Logic.Less(A, B)
MathFloatGreaterEqual MathDoubleGreaterEqual MathIntGreaterEqual
  Result -> Rig.Logic.GreaterEqual(A, B)
MathFloatLessEqual MathDoubleLessEqual MathIntLessEqual
  Result -> Rig.Logic.LessEqual(A, B)
MathFloatIsNearlyZero MathDoubleIsNearlyZero
  Result -> Rig.Logic.NearlyEqual(Value, 0.0, Tolerance)
MathVectorIsNearlyZero
  Result -> Rig.Logic.NearlyEqual(Value, {"X":0,"Y":0,"Z":0}, Tolerance)
MathFloatIsNearlyEqual MathDoubleIsNearlyEqual MathVectorIsNearlyEqual
  Result -> Rig.Logic.NearlyEqual(A, B, Tolerance)
MathFloatDeg MathDoubleDeg MathVectorDeg
  Result -> Rig.Math.ToDegrees(Value)
MathFloatRad MathDoubleRad MathVectorRad
  Result -> Rig.Math.ToRadians(Value)
MathFloatSin MathDoubleSin
  Result -> Rig.Math.Sine(Value)
MathFloatCos MathDoubleCos
  Result -> Rig.Math.Cosine(Value)
MathFloatTan MathDoubleTan
  Result -> Rig.Math.Tangent(Value)
MathFloatAsin MathDoubleAsin
  Result -> Rig.Math.ArcSine(Value)
MathFloatAcos MathDoubleAcos
  Result -> Rig.Math.ArcCosine(Value)
MathFloatAtan MathDoubleAtan
  Result -> Rig.Math.ArcTangent(Value)
MathFloatAtan2 MathDoubleAtan2
  Result -> Rig.Math.ArcTangent2(A, B)
MathFloatLawOfCosine MathDoubleLawOfCosine
  law = Rig.Math.LawOfCosines(A, B, C)
  AlphaAngle -> law.Alpha
  BetaAngle -> law.Beta
  GammaAngle -> law.Gamma
  bValid -> law.Valid
MathFloatExponential MathDoubleExponential
  Result -> Rig.Math.Exponential(Value)
MathFloatArraySum MathDoubleArraySum MathIntArraySum MathVectorArraySum
  Sum -> Rig.Math.Sum(Array)
MathFloatArrayAverage MathDoubleArrayAverage MathIntArrayAverage MathVectorArrayAverage
  Average -> Rig.Math.Average(Array)
MathIntToName MathIntToString
  Result -> Rig.Name.AppendNumber("", Number, PaddedSize)

MathColorFromFloat MathColorFromDouble
  Result -> Rig.Math.MakeColor(Value, Value, Value, 1.0)
)";

constexpr StringView Vectors = R"(
MathVectorFromFloat MathVectorFromDouble
  Result -> Rig.Math.MakeVector(Value, Value, Value)
MathVectorScale
  Result -> Rig.Math.Scale(Value, Factor)
MathVectorLengthSquared
  Result -> Rig.Math.LengthSquared(Value)
MathVectorLength
  Result -> Rig.Math.Length(Value)
MathVectorDistance
  Result -> Rig.Math.Distance(A, B)
MathVectorCross
  Result -> Rig.Math.Cross(A, B)
MathVectorDot MathQuaternionDot
  Result -> Rig.Math.Dot(A, B)
MathVectorUnit
  Result -> Rig.Math.Normalize(Value)
MathVectorSetLength
  Result -> Rig.Math.SetLength(Value, Length)
MathVectorClampLength
  Result -> Rig.Math.ClampLength(Value, MinimumLength, MaximumLength)
MathVectorMirror
  Result -> Rig.Math.ReflectVector(Value, Normal)
MathVectorAngle
  Result -> Rig.Math.AngleBetween(A, B)
MathVectorParallel
  Result -> Rig.Math.IsParallel(A, B)
MathVectorOrthogonal
  Result -> Rig.Math.IsOrthogonal(A, B)
MathVectorClampSpatially MathTransformClampSpatially
  Result -> Rig.Math.ClampSpatially(Value, enum(Type, Plane, Cylinder, Sphere, Capsule),
    axis(Axis), Minimum, Maximum, Space)
  drop bDrawDebug
  drop DebugColor
  drop DebugThickness
MathDistanceToPlane
  found = Rig.Math.DistanceToPlane(Point, PlanePoint, PlaneNormal)
  ClosestPointOnPlane -> found.ClosestPoint
  SignedDistance -> found.Distance
MathVectorMakeRelative
  Local -> Rig.Math.Subtract(Global, Parent)
MathVectorMakeAbsolute
  Global -> Rig.Math.Add(Parent, Local)
MathVectorMirrorTransform MathQuaternionMirrorTransform MathTransformMirrorTransform
  Result -> Rig.Math.Mirror(Value, axis(MirrorAxis), axis(AxisToFlip), CentralTransform)

# UE gives the hit even when the plane is behind the start. Parallel gives all zeros.
MathIntersectPlane
  normal = Rig.Math.Normalize(PlaneNormal)
  facing = Rig.Math.Dot(normal.Result, Direction)
  flat = Rig.Logic.NearlyEqual(facing.Result, 0.0, 0.00000001)
  ratio = Rig.Math.Divide(Rig.Math.Dot(normal.Result, Rig.Math.Subtract(PlanePoint, Start)),
    Rig.If(flat.Result, 1.0, facing.Result))
  way = Rig.Math.Scale(Direction, ratio.Result)
  Result -> Rig.If(flat.Result, {"X":0,"Y":0,"Z":0}, Rig.Math.Add(Start, way.Result))
  Distance -> Rig.If(flat.Result, 0.0, Rig.Math.Length(way.Result))
MathRayIntersectPlane
  normal = Rig.Math.Normalize(PlaneNormal)
  facing = Rig.Math.Dot(normal.Result, Ray.Direction)
  flat = Rig.Logic.NearlyEqual(facing.Result, 0.0, 0.00000001)
  ratio = Rig.Math.Divide(Rig.Math.Dot(normal.Result, Rig.Math.Subtract(PlanePoint, Ray.Origin)),
    Rig.If(flat.Result, 1.0, facing.Result))
  way = Rig.Math.Scale(Ray.Direction, ratio.Result)
  Result -> Rig.If(flat.Result, {"X":0,"Y":0,"Z":0}, Rig.Math.Add(Ray.Origin, way.Result))
  Distance -> Rig.If(flat.Result, 0.0, Rig.Math.Length(way.Result))
  Ratio -> Rig.If(flat.Result, 0.0, ratio.Result)
# UE takes a segment stretched 10000 times both ways, not a ray. The start moves back by that much.
MathRayIntersectRay
  startA = Rig.Math.Subtract(A.Origin, Rig.Math.Scale(A.Direction, 10000.0))
  startB = Rig.Math.Subtract(B.Origin, Rig.Math.Scale(B.Direction, 10000.0))
  near = Rig.Math.ClosestPointsOnRays(startA.Result, A.Direction, startB.Result, B.Direction)
  Result -> Rig.Math.Lerp(near.PointA, near.PointB, 0.5)
  Distance -> near.Distance
  RatioA -> Rig.Math.Dot(Rig.Math.Subtract(near.PointA, A.Origin), A.Direction)
  RatioB -> Rig.Math.Dot(Rig.Math.Subtract(near.PointB, B.Origin), B.Direction)
MathRayGetAt
  Result -> Rig.Math.Add(Ray.Origin, Rig.Math.Scale(Ray.Direction, Ratio))
MathRayTransform
  Result.Origin -> Rig.Math.TransformPoint(Ray.Origin, Transform)
  Result.Direction -> Rig.Math.TransformVector(Ray.Direction, Transform)

MathBoxFromArray
  bounds = Rig.Math.BoundsOfPoints(Array)
  Box.Min -> bounds.Minimum
  Box.Max -> bounds.Maximum
  Box.IsValid -> true
  Minimum -> bounds.Minimum
  Maximum -> bounds.Maximum
  Center -> bounds.Center
  Size -> bounds.Size
MathBoxIsValid
  Valid -> Box.IsValid
MathBoxGetCenter
  Center -> Rig.If(Box.IsValid, Rig.Math.Lerp(Box.Min, Box.Max, 0.5), {"X": 0.0, "Y": 0.0, "Z": 0.0})
MathBoxGetSize
  size = Rig.If(Box.IsValid, Rig.Math.Subtract(Box.Max, Box.Min), {"X": 0.0, "Y": 0.0, "Z": 0.0})
  Size -> size.Result
  Extent -> Rig.Math.Scale(size.Result, 0.5)
MathBoxShift
  Result.Min -> Rig.Math.Add(Box.Min, Amount)
  Result.Max -> Rig.Math.Add(Box.Max, Amount)
  Result.IsValid -> Box.IsValid
MathBoxMoveTo
  extent = Rig.Math.Scale(Rig.Math.Subtract(Box.Max, Box.Min), 0.5)
  Result.Min -> Rig.Math.Subtract(Center, extent.Result)
  Result.Max -> Rig.Math.Add(Center, extent.Result)
  Result.IsValid -> Box.IsValid
MathBoxExpand
  Result.Min -> Rig.Math.Subtract(Box.Min, Amount)
  Result.Max -> Rig.Math.Add(Box.Max, Amount)
  Result.IsValid -> Box.IsValid
MathBoxTransform
  moved = Rig.Math.TransformBounds(Box.Min, Box.Max, Transform)
  Result.Min -> moved.NewMinimum
  Result.Max -> moved.NewMaximum
  Result.IsValid -> Box.IsValid
MathBoxGetDistance
  Valid -> Box.IsValid
  away = Rig.Math.DistanceToBox(Position, Box.Min, Box.Max)
  when Square is true
    Distance -> Rig.If(Box.IsValid, Rig.Math.Multiply(away.Distance, away.Distance), 0.0)
  when Square is false
    Distance -> Rig.If(Box.IsValid, away.Distance, 0.0)
MathBoxIsInside
  Result -> Rig.Logic.And(Box.IsValid, Rig.Math.IsInBox(Position, Box.Min, Box.Max))
MathBoxGetVolume
  size = Rig.Math.BreakVector(Rig.Math.Subtract(Box.Max, Box.Min))
  Volume -> Rig.If(Box.IsValid, Rig.Math.Multiply(Rig.Math.Multiply(size.X, size.Y), size.Z),
    0.0)
)";

constexpr StringView Rotations = R"(
MathQuaternionMake
  Result.X -> X
  Result.Y -> Y
  Result.Z -> Z
  Result.W -> W
MathQuaternionFromAxisAndAngle
  Result -> Rig.Math.AxisAngleToRotation(Axis, Angle)
MathQuaternionFromEuler
  Result -> Rig.Math.EulerToRotation(Rig.Math.MakeRotator(Rig.Math.Negate(Euler.Y), Euler.Z,
    Rig.Math.Negate(Euler.X)), RotationOrder)
MathQuaternionFromRotatorV2
  Result -> Rig.Math.EulerToRotation(Value, "XYZ")
MathQuaternionFromTwoVectors
  Result -> Rig.Math.RotationBetween(A, B)
MathQuaternionToAxisAndAngle
  turn = Rig.Math.RotationToAxisAngle(Value)
  Axis -> turn.Axis
  Angle -> turn.Angle
MathQuaternionToVectors MathTransformToVectors
  Forward -> Rig.Math.GetAxis(Value, "X")
  Right -> Rig.Math.GetAxis(Value, "Y")
  Up -> Rig.Math.GetAxis(Value, "Z")
MathQuaternionScaleV2
  Result -> Rig.Math.ScaleRotation(Value, Factor)
MathQuaternionToEuler
  turn = Rig.Math.BreakRotator(Rig.Math.RotationToEuler(Value, RotationOrder))
  Result.X -> Rig.Math.Negate(turn.Roll)
  Result.Y -> Rig.Math.Negate(turn.Pitch)
  Result.Z -> turn.Yaw
MathQuaternionToRotator
  Result -> Rig.Math.RotationToEuler(Value, "XYZ")
# The UE quaternion product applies B first.
MathQuaternionMul
  Result -> Rig.Math.CombineRotations(B, A)
MathQuaternionInverse MathTransformInverse
  Result -> Rig.Math.Inverse(Value)
# Rocks always reads quaternions at unit length.
MathQuaternionUnit
  Result -> Value
MathQuaternionRotateVector
  Result -> Rig.Math.RotateVector(Vector, Transform)
MathQuaternionGetAxis
  Result -> Rig.Math.GetAxis(Quaternion, axis(Axis))
MathQuaternionSwingTwist
  parts = Rig.Math.SwingTwist(Input, TwistAxis)
  Swing -> parts.Swing
  Twist -> parts.Twist
MathQuaternionMakeRelative
  Local -> Rig.Math.MakeRelative(Global, Rig.Math.MakeTransform(Rotation: Parent))
MathQuaternionMakeAbsolute
  Global -> Rig.Math.MakeAbsolute(Local, Rig.Math.MakeTransform(Rotation: Parent))
MathQuaternionFromXVector
  Result -> Rig.Math.LookRotation(Value)

MathTransformFromEulerTransformV2 MathTransformToEulerTransform
  Result -> Value
MathTransformMul
  Result -> Rig.Math.CombineTransforms(A, B)
MathTransformMakeRelative
  Local -> Rig.Math.MakeRelative(Global, Parent)
MathTransformMakeAbsolute
  Global -> Rig.Math.MakeAbsolute(Local, Parent)
MathTransformAccumulateArray
  Transforms -> Rig.Math.AccumulateTransforms(Transforms, ParentIndices, Root,
    is(TargetSpace, GlobalSpace))
MathTransformRotateVector
  Result -> Rig.Math.TransformVector(Vector, Transform)
MathTransformTransformVector
  Result -> Rig.Math.TransformPoint(Location, Transform)
MathTransformFromSRT
  made = Rig.Math.MakeTransform(Location,
    Rig.Math.EulerToRotation(Rig.Math.MakeRotator(Rig.Math.Negate(Rotation.Y), Rotation.Z,
    Rig.Math.Negate(Rotation.X)), RotationOrder), Scale)
  Transform -> made.Result
  EulerTransform -> made.Result
MathTransformArrayToSRT
  parts = Rig.Math.BreakTransforms(Transforms)
  Translations -> parts.Translations
  Rotations -> parts.Rotations
  Scales -> parts.Scales

MathMatrixToVectors MathMatrixFromVectors MathMatrixMul MathMatrixInverse
MathMatrixToTransform MathMatrixFromTransformV2
  none Rocks rigs have no matrix values
)";

constexpr StringView Times = R"(
MathBoolToggled
  Toggled -> Rig.Toggled(Value)
MathBoolFlipFlop
  Result -> Rig.FlipFlop(StartValue, Duration)
  when StartValue is true
    differs it starts with true, and Unreal always starts with false
MathBoolOnce
  Result -> Rig.Once(Duration)

AnimEvalRichCurve
  when hasCurveAsset(Curve) is true
    none its curve is an asset; copy the keys into the node
  when hasCurveAsset(Curve) is false
    ratio = Rig.Math.Remap(Value, SourceMinimum, SourceMaximum, 0.0, 1.0, true)
    when hasKeys(Curve) is true
      Result -> Rig.Math.Lerp(TargetMinimum, TargetMaximum,
        Rig.EvaluateCurve{curve: Curve}(ratio.Result))
    when hasKeys(Curve) is false
      Result -> Rig.Math.Lerp(TargetMinimum, TargetMaximum, ratio.Result)
# The previous value comes in through a pin. What remains is e^(-time / Smoothing Time).
DampFloat DampVector DampQuaternion
  kept = Rig.Math.Exponential(Rig.Math.Divide(Rig.Math.Negate(Rig.DeltaSeconds()),
    Rig.Math.Maximum(SmoothingTime, 0.0001)))
  Result -> Rig.Math.Lerp(Target, Value, kept.Result)
AnimEasing
  Result -> Rig.Math.Lerp(TargetMinimum, TargetMaximum,
    Rig.Math.Ease(Rig.Math.Remap(Value, SourceMinimum, SourceMaximum, 0.0, 1.0, true), Type))
GetDeltaTime
  Result -> Rig.DeltaSeconds()
GetAbsoluteTime
  Result -> Rig.WorldSeconds()
GetWorldTime
  none the clock of the computer would make the pose different every time
FramesToSeconds
  Seconds -> Rig.Math.Multiply(Frames, Rig.DeltaSeconds())
  differs the length of a frame is the time of this frame
SecondsToFrames
  Frames -> Rig.Math.Divide(Seconds, Rig.DeltaSeconds())
  differs the length of a frame is the time of this frame

NoiseFloat NoiseDouble
  Result -> Rig.Math.Noise(Value, Speed, Frequency, Minimum, Maximum)
NoiseVector2
  noise = Rig.Math.Noise{type: "Vec3"}(Value, Speed, Frequency, Minimum, Maximum)
  Result -> noise.Result
RandomInt
  Result -> Rig.Math.Random{type: "Int"}(Seed, Minimum, Maximum, Duration)
RandomFloat
  Result -> Rig.Math.Random(Seed, Minimum, Maximum, Duration)
RandomVector
  Result -> Rig.Math.Random{type: "Vec3"}(Seed, Rig.Math.MakeVector(Minimum, Minimum, Minimum),
    Rig.Math.MakeVector(Maximum, Maximum, Maximum), Duration)

# A critically damped spring with 1 / (pi * SmoothingTime) cycles a second. Zero arrives at once, like UE.
SpringDampFloat SpringDampVector
  spring = Rig.SpringInterpolate{usesCurrent: true}(Target: Target, Current: Value,
    Strength: Rig.Math.Divide(0.3183098861837907, Rig.Math.Maximum(SmoothingTime, 0.0001)))
  Value -> spring.Result
  ValueVelocity -> spring.Velocity
  differs the node keeps its own velocity and does not read the pin
SpringDampQuat
  spring = Rig.SpringRotation{usesCurrent: true}(Target: Target, Current: Value,
    Strength: Rig.Math.Divide(0.3183098861837907, Rig.Math.Maximum(SmoothingTime, 0.0001)))
  Value -> spring.Result
  ValueVelocity -> Rig.Math.ToRadians(spring.Velocity)
  differs the node keeps its own velocity and does not read the pin

AccumulateFloatAdd AccumulateVectorAdd
  Result -> Rig.Accumulate(Increment, InitialValue, bIntegrateDeltaTime)
AccumulateFloatMul AccumulateVectorMul
  Result -> Rig.AccumulateMultiply(Multiplier, InitialValue, bIntegrateDeltaTime)
# bFlipOrder means the opposite for rotations and for transforms.
AccumulateQuatMul
  Result -> Rig.AccumulateMultiply(Multiplier, InitialValue, bIntegrateDeltaTime,
    Rig.Logic.Not(bFlipOrder))
AccumulateTransformMul
  Result -> Rig.AccumulateMultiply(Multiplier, InitialValue, bIntegrateDeltaTime, bFlipOrder)
AccumulateFloatLerp AccumulateVectorLerp AccumulateQuatLerp AccumulateTransformLerp
  Result -> Rig.AccumulateBlend(TargetValue, InitialValue, Blend, bIntegrateDeltaTime)
AccumulateFloatRange AccumulateVectorRange
  range = Rig.AccumulateRange(Value)
  Minimum -> range.Minimum
  Maximum -> range.Maximum

# The differences of numbers and vectors have the opposite sign in UE.
DeltaFromPreviousFloat DeltaFromPreviousVector
  change = Rig.DeltaFromPrevious(Value)
  Delta -> Rig.Math.Negate(change.Delta)
  PreviousValue -> change.Previous
DeltaFromPreviousQuat DeltaFromPreviousTransform
  change = Rig.DeltaFromPrevious(Value)
  Delta -> change.Delta
  PreviousValue -> change.Previous

# UE takes a number of frames, not seconds. It is read at 60 frames a second.
KalmanFloat KalmanVector KalmanTransform
  Result -> Rig.AverageOverTime(Value, Rig.Math.Divide(Rig.Math.ToFloat(BufferSize), 60.0))
  differs the number of frames became seconds at 60 frames per second
TimeOffsetFloat TimeOffsetVector TimeOffsetTransform
  Result -> Rig.ValueOverTime{samples: BufferSize, maximumSeconds: TimeRange}(Value, SecondsAgo)

Timeline
  Time -> Rig.AccumulatedTime(Speed)
TimeLoop
  loop = Rig.TimeLoop(Speed, Duration, Normalize)
  Absolute -> loop.Absolute
  Relative -> loop.Relative
  FlipFlop -> loop.FlipFlop
  Even -> loop.Even
TimerValue
  timer = Rig.Timer(Duration, Speed, Repeats, Reset)
  JustStarted -> timer.JustStarted
  IsRunning -> timer.IsRunning
  JustFinished -> timer.JustFinished
  Time -> timer.Time
  Ratio -> timer.Ratio
VerletIntegrateVector
  point = Rig.Verlet(Target, Strength, Damp, Blend, Force)
  Position -> point.Position
  Velocity -> point.Velocity
  Acceleration -> point.Acceleration

AlphaInterp AlphaInterpVector
  Result -> Rig.AlphaInterpolate{mapsRange: bMapRange, clampsResult: bClampResult,
    interpolatesResult: bInterpResult}(Value: Value, Scale: Scale, Bias: Bias,
    SourceMinimum?: InRange.Min, SourceMaximum?: InRange.Max, TargetMinimum?: OutRange.Min,
    TargetMaximum?: OutRange.Max, ClampMinimum?: ClampMin, ClampMaximum?: ClampMax,
    SpeedUp?: InterpSpeedIncreasing, SpeedDown?: InterpSpeedDecreasing)
# A rotation turns one by the eased ratio.
AlphaInterpQuat
  ratio = Rig.AlphaInterpolate{mapsRange: bMapRange, clampsResult: bClampResult,
    interpolatesResult: bInterpResult}(Value: 1.0, Scale: Scale, Bias: Bias,
    SourceMinimum?: InRange.Min, SourceMaximum?: InRange.Max, TargetMinimum?: OutRange.Min,
    TargetMaximum?: OutRange.Max, ClampMinimum?: ClampMin, ClampMaximum?: ClampMax,
    SpeedUp?: InterpSpeedIncreasing, SpeedDown?: InterpSpeedDecreasing)
  Result -> Rig.Math.ScaleRotation(Value, ratio.Result)
)";

constexpr StringView Names = R"(
NameConcat StringConcat
  Result -> Rig.Name.Concat(A, B)
NameTruncate StringTruncate
  cut = Rig.Name.Truncate(Name, Count, FromEnd)
  Remainder -> cut.Result
  Chopped -> cut.Removed
NameReplace StringReplace
  Result -> Rig.Name.Replace(Name, Old, New)
EndsWith StringEndsWith
  when isNone(Ending) is true
    Result -> false
  when isNone(Ending) is false
    Result -> Rig.Name.EndsWith(Name, Ending)
StartsWith StringStartsWith
  when isNone(Start) is true
    Result -> false
  when isNone(Start) is false
    Result -> Rig.Name.StartsWith(Name, Start)
Contains StringContains
  when isNone(Search) is true
    Result -> false
  when isNone(Search) is false
    Result -> Rig.Name.Contains(Name, Search)
GetNameNumericSuffix
  suffix = Rig.Name.NumberSuffix(Name)
  Suffix -> Rig.If(suffix.Found, suffix.Number, -1)
  Success -> suffix.Found
IsNone
  Result -> Rig.Name.IsEmpty(Name)
StringLeft
  cut = Rig.Name.Truncate(Value, Count, false)
  Result -> cut.Removed
StringRight
  cut = Rig.Name.Truncate(Value, Count, true)
  Result -> cut.Removed
StringMiddle
  rest = Rig.Name.Truncate(Value, Start, false)
  cut = Rig.Name.Truncate(rest.Result, Count, false)
  Result -> Rig.If(Rig.Logic.Less(Count, 0), rest.Result, cut.Removed)
StringPadInteger
  Result -> Rig.Name.AppendNumber("", Value, Digits)
# Text is a name in Rocks rigs, and names do not tell upper and lower case apart.
StringToUppercase StringToLowercase
  Result -> Value
StringLength StringTrimWhitespace StringReverse StringFind StringSplit StringJoin StringToInteger
  none Rocks rigs have names in place of texts, and no node that does this to a name
IsNameValid
  Result -> Rig.Logic.Not(Rig.Name.IsEmpty(Value))
)";

constexpr StringView Interpolations = R"(
# The UE Gaussian is exp(-distance / radius^2). It equals Exponential with the radius 2 * radius^2 (Docs/Design/
# ControlRig section 14.4). The UE angles are degrees; the ArcLength radius of vectors is in radians.
MathRBFInterpolateQuatFloat MathRBFInterpolateQuatVector
  when isLongerThan(Targets,64) is true
    none Rocks mixes 64 targets at most
  when DistanceFunction is SwingAngle
    differs the swing is the angle between the directions of the twist axis, and Unreal measures the angle between the rotations without their twist
  when SmoothingFunction is Gaussian
    Output -> Rig.RbfInterpolate{inputType: "Quaternion", rotationDistance: DistanceFunction,
      kernel: "Exponential"}(Input, Targets.Target, Targets.Value,
      TwistAxis?: TwistAxis,
      Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingAngle, SmoothingAngle), 0.03490658503988659),
      Normalize: bNormalizeOutput)
  when SmoothingFunction is Exponential Linear Cubic Quintic
    Output -> Rig.RbfInterpolate{inputType: "Quaternion", rotationDistance: DistanceFunction,
      kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value,
      TwistAxis?: TwistAxis, Radius: SmoothingAngle, Normalize: bNormalizeOutput)
MathRBFInterpolateQuatColor
  when isLongerThan(Targets,64) is true
    none Rocks mixes 64 targets at most
  when DistanceFunction is SwingAngle
    differs the swing is the angle between the directions of the twist axis, and Unreal measures the angle between the rotations without their twist
  when SmoothingFunction is Gaussian
    Output -> Rig.RbfInterpolate{inputType: "Quaternion", rotationDistance: DistanceFunction,
      kernel: "Exponential"}(Input, Targets.Target, Targets.Value, Default: {"R":0,"G":0,"B":0,"A":0},
      TwistAxis?: TwistAxis,
      Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingAngle, SmoothingAngle), 0.03490658503988659),
      Normalize: bNormalizeOutput)
  when SmoothingFunction is Exponential Linear Cubic Quintic
    Output -> Rig.RbfInterpolate{inputType: "Quaternion", rotationDistance: DistanceFunction,
      kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value, Default: {"R":0,"G":0,"B":0,"A":0},
      TwistAxis?: TwistAxis, Radius: SmoothingAngle, Normalize: bNormalizeOutput)
MathRBFInterpolateQuatQuat
  when isLongerThan(Targets,64) is true
    none Rocks mixes 64 targets at most
  when DistanceFunction is SwingAngle
    differs the swing is the angle between the directions of the twist axis, and Unreal measures the angle between the rotations without their twist
  when SmoothingFunction is Gaussian
    Output -> Rig.RbfInterpolate{inputType: "Quaternion", rotationDistance: DistanceFunction,
      kernel: "Exponential"}(Input, Targets.Target, Targets.Value,
      TwistAxis?: TwistAxis,
      Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingAngle, SmoothingAngle), 0.03490658503988659),
      Normalize: bNormalizeOutput)
  when SmoothingFunction is Exponential Linear Cubic Quintic
    Output -> Rig.RbfInterpolate{inputType: "Quaternion", rotationDistance: DistanceFunction,
      kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value,
      TwistAxis?: TwistAxis, Radius: SmoothingAngle, Normalize: bNormalizeOutput)
  differs Unreal adds the identity rotation to every result, which halves the rotation on a target
MathRBFInterpolateQuatXform
  when isLongerThan(Targets,64) is true
    none Rocks mixes 64 targets at most
  when DistanceFunction is SwingAngle
    differs the swing is the angle between the directions of the twist axis, and Unreal measures the angle between the rotations without their twist
  when SmoothingFunction is Gaussian
    Output -> Rig.RbfInterpolate{inputType: "Quaternion", rotationDistance: DistanceFunction,
      kernel: "Exponential"}(Input, Targets.Target, Targets.Value,
      TwistAxis?: TwistAxis,
      Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingAngle, SmoothingAngle), 0.03490658503988659),
      Normalize: bNormalizeOutput)
  when SmoothingFunction is Exponential Linear Cubic Quintic
    Output -> Rig.RbfInterpolate{inputType: "Quaternion", rotationDistance: DistanceFunction,
      kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value,
      TwistAxis?: TwistAxis, Radius: SmoothingAngle, Normalize: bNormalizeOutput)
  differs Unreal adds the identity rotation to every result, which halves the rotation on a target, and shrinks the scale away from the targets
MathRBFInterpolateVectorFloat MathRBFInterpolateVectorVector
  when isLongerThan(Targets,64) is true
    none Rocks mixes 64 targets at most
  when SmoothingFunction is Gaussian
    when DistanceFunction is Euclidean Manhattan
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: "Exponential"}(Input, Targets.Target, Targets.Value,
        Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingRadius, SmoothingRadius), 2.0),
        Normalize: bNormalizeOutput)
    when DistanceFunction is ArcLength
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: "Exponential"}(Input, Targets.Target, Targets.Value,
        Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingRadius, SmoothingRadius), 114.59155902616465),
        Normalize: bNormalizeOutput)
  when SmoothingFunction is Exponential Linear Cubic Quintic
    when DistanceFunction is Euclidean Manhattan
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value,
        Radius: SmoothingRadius, Normalize: bNormalizeOutput)
    when DistanceFunction is ArcLength
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value,
        Radius: Rig.Math.Multiply(SmoothingRadius, 57.29577951308232), Normalize: bNormalizeOutput)
MathRBFInterpolateVectorColor
  when isLongerThan(Targets,64) is true
    none Rocks mixes 64 targets at most
  when SmoothingFunction is Gaussian
    when DistanceFunction is Euclidean Manhattan
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: "Exponential"}(Input, Targets.Target, Targets.Value, Default: {"R":0,"G":0,"B":0,"A":0},
        Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingRadius, SmoothingRadius), 2.0),
        Normalize: bNormalizeOutput)
    when DistanceFunction is ArcLength
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: "Exponential"}(Input, Targets.Target, Targets.Value, Default: {"R":0,"G":0,"B":0,"A":0},
        Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingRadius, SmoothingRadius), 114.59155902616465),
        Normalize: bNormalizeOutput)
  when SmoothingFunction is Exponential Linear Cubic Quintic
    when DistanceFunction is Euclidean Manhattan
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value, Default: {"R":0,"G":0,"B":0,"A":0},
        Radius: SmoothingRadius, Normalize: bNormalizeOutput)
    when DistanceFunction is ArcLength
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value, Default: {"R":0,"G":0,"B":0,"A":0},
        Radius: Rig.Math.Multiply(SmoothingRadius, 57.29577951308232), Normalize: bNormalizeOutput)
MathRBFInterpolateVectorQuat
  when isLongerThan(Targets,64) is true
    none Rocks mixes 64 targets at most
  when SmoothingFunction is Gaussian
    when DistanceFunction is Euclidean Manhattan
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: "Exponential"}(Input, Targets.Target, Targets.Value,
        Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingRadius, SmoothingRadius), 2.0),
        Normalize: bNormalizeOutput)
    when DistanceFunction is ArcLength
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: "Exponential"}(Input, Targets.Target, Targets.Value,
        Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingRadius, SmoothingRadius), 114.59155902616465),
        Normalize: bNormalizeOutput)
  when SmoothingFunction is Exponential Linear Cubic Quintic
    when DistanceFunction is Euclidean Manhattan
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value,
        Radius: SmoothingRadius, Normalize: bNormalizeOutput)
    when DistanceFunction is ArcLength
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value,
        Radius: Rig.Math.Multiply(SmoothingRadius, 57.29577951308232), Normalize: bNormalizeOutput)
  differs Unreal adds the identity rotation to every result, which halves the rotation on a target
MathRBFInterpolateVectorXform
  when isLongerThan(Targets,64) is true
    none Rocks mixes 64 targets at most
  when SmoothingFunction is Gaussian
    when DistanceFunction is Euclidean Manhattan
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: "Exponential"}(Input, Targets.Target, Targets.Value,
        Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingRadius, SmoothingRadius), 2.0),
        Normalize: bNormalizeOutput)
    when DistanceFunction is ArcLength
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: "Exponential"}(Input, Targets.Target, Targets.Value,
        Radius: Rig.Math.Multiply(Rig.Math.Multiply(SmoothingRadius, SmoothingRadius), 114.59155902616465),
        Normalize: bNormalizeOutput)
  when SmoothingFunction is Exponential Linear Cubic Quintic
    when DistanceFunction is Euclidean Manhattan
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value,
        Radius: SmoothingRadius, Normalize: bNormalizeOutput)
    when DistanceFunction is ArcLength
      Output -> Rig.RbfInterpolate{inputType: "Vector", vectorDistance: DistanceFunction,
        kernel: SmoothingFunction}(Input, Targets.Target, Targets.Value,
        Radius: Rig.Math.Multiply(SmoothingRadius, 57.29577951308232), Normalize: bNormalizeOutput)
  differs Unreal adds the identity rotation to every result, which halves the rotation on a target, and shrinks the scale away from the targets
)";

constexpr StringView Prefix = "RigVMFunction_";

constexpr ExchangeRigTableText Tables[] = {
    {Prefix, Numbers}, {Prefix, Vectors}, {Prefix, Rotations},
    {Prefix, Times},   {Prefix, Names},   {Prefix, Interpolations},
};

} // namespace exchange_rig_math_table

Span<const ExchangeRigTableText> ExchangeRigMathTables() noexcept {
    return exchange_rig_math_table::Tables;
}

} // namespace rocks::exchange_detail
