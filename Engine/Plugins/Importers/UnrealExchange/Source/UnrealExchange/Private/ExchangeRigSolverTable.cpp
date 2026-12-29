#include "ExchangeRigSolverTable.h"

namespace rocks::exchange_detail {

namespace exchange_rig_solver_table {

// 디버그 설정은 선을 그릴 뿐이라 버린다.
constexpr StringView Constraints = R"(
AimItem
  Rig.Aim{targetKind: enum(Primary.Kind, Direction, Location=Position),
    isTargetInSpace: not(isNone(Primary.Space)),
    upKind: enum(Secondary.Kind, Direction, Location=Position),
    isUpInSpace: not(isNone(Secondary.Space))}(Item,
    Primary.Axis, Primary.Target, Primary.Weight, Secondary.Axis, Secondary.Target,
    Secondary.Weight, Weight, TargetSpace?: Primary.Space, UpSpace?: Secondary.Space)
  drop DebugSettings
AimBoneMath
  Result -> Rig.AimTransform{targetKind: enum(Primary.Kind, Direction, Location=Position),
    isTargetInSpace: not(isNone(Primary.Space)),
    upKind: enum(Secondary.Kind, Direction, Location=Position),
    isUpInSpace: not(isNone(Secondary.Space))}(InputTransform,
    Primary.Axis, Primary.Target, Primary.Weight, Secondary.Axis, Secondary.Target,
    Secondary.Weight, Weight, TargetSpace?: Primary.Space, UpSpace?: Secondary.Space)
  drop DebugSettings
AimConstraintLocalSpaceOffset
  Rig.AimConstraint{keepsOffset: bMaintainOffset, followsX: Filter.bX, followsY: Filter.bY, followsZ: Filter.bZ,
    upKind: enum(WorldUp.Kind, Direction, Location=Position),
    isUpInSpace: not(isNone(WorldUp.Space)),
    rotationOrder: AdvancedSettings.RotationOrderForFilter}(Child, Parents.Item,
    Parents.Weight, AimAxis, UpAxis, WorldUp.Target, Weight, UpSpace?: WorldUp.Space)
ParentConstraint
  Rig.ParentConstraint{keepsOffset: bMaintainOffset,
    rotationMix: AdvancedSettings.InterpolationType,
    rotationOrder: AdvancedSettings.RotationOrderForFilter,
    followsTranslationX: Filter.TranslationFilter.bX,
    followsTranslationY: Filter.TranslationFilter.bY,
    followsTranslationZ: Filter.TranslationFilter.bZ,
    followsRotationX: Filter.RotationFilter.bX,
    followsRotationY: Filter.RotationFilter.bY,
    followsRotationZ: Filter.RotationFilter.bZ,
    followsScaleX: Filter.ScaleFilter.bX,
    followsScaleY: Filter.ScaleFilter.bY,
    followsScaleZ: Filter.ScaleFilter.bZ}(Child, Parents.Item, Parents.Weight, Weight)
ParentConstraintMath
  Output -> Rig.ConstrainedTransform{rotationMix: AdvancedSettings.InterpolationType}(Input,
    Parents.Item, Parents.Weight)
PositionConstraintLocalSpaceOffset
  Rig.PositionConstraint{keepsOffset: bMaintainOffset, followsX: Filter.bX, followsY: Filter.bY, followsZ: Filter.bZ}(Child, Parents.Item, Parents.Weight, Weight)
RotationConstraintLocalSpaceOffset
  Rig.RotationConstraint{keepsOffset: bMaintainOffset, followsX: Filter.bX, followsY: Filter.bY, followsZ: Filter.bZ, rotationMix: AdvancedSettings.InterpolationType,
    rotationOrder: AdvancedSettings.RotationOrderForFilter}(Child, Parents.Item, Parents.Weight,
    Weight)
ScaleConstraintLocalSpaceOffset
  Rig.ScaleConstraint{keepsOffset: bMaintainOffset, followsX: Filter.bX, followsY: Filter.bY, followsZ: Filter.bZ}(Child, Parents.Item, Parents.Weight, Weight)
)";

// UE의 두 마디 풀이는 극의 방향도 자리로 쓴다. 기준이 있으면 기준의 회전으로 돌린 것이 자리다.
constexpr StringView TwoBones = R"(
TwoBoneIKSimplePerItem
  when PoleVectorKind is Location
    Rig.TwoBoneIK{poleKind: "Position", isPoleInSpace: not(isNone(PoleVectorSpace)),
      allowsStretch: bEnableStretch, hasEnd: not(isNone(EffectorItem))}(ItemA, ItemB,
      Target: Effector, PrimaryAxis: PrimaryAxis, SecondaryAxis: SecondaryAxis,
      SecondaryAxisWeight: SecondaryAxisWeight, UpperLength: ItemALength,
      LowerLength: ItemBLength, Weight: Weight, MoveChildren: bPropagateToChildren,
      End?: EffectorItem, Pole: PoleVector, PoleSpace?: PoleVectorSpace,
      StretchStart?: StretchStartRatio, MaximumStretch?: StretchMaximumRatio)
  when PoleVectorKind is Direction
    when isNone(PoleVectorSpace) is true
      Rig.TwoBoneIK{poleKind: "Position", allowsStretch: bEnableStretch,
        hasEnd: not(isNone(EffectorItem))}(ItemA, ItemB, Target: Effector,
        PrimaryAxis: PrimaryAxis, SecondaryAxis: SecondaryAxis,
        SecondaryAxisWeight: SecondaryAxisWeight, UpperLength: ItemALength,
        LowerLength: ItemBLength, Weight: Weight, MoveChildren: bPropagateToChildren,
        End?: EffectorItem, Pole: PoleVector, StretchStart?: StretchStartRatio,
        MaximumStretch?: StretchMaximumRatio)
    when isNone(PoleVectorSpace) is false
      place = Rig.GetTransform(PoleVectorSpace, "Global")
      Rig.TwoBoneIK{poleKind: "Position", allowsStretch: bEnableStretch,
        hasEnd: not(isNone(EffectorItem))}(ItemA, ItemB, Target: Effector,
        PrimaryAxis: PrimaryAxis, SecondaryAxis: SecondaryAxis,
        SecondaryAxisWeight: SecondaryAxisWeight, UpperLength: ItemALength,
        LowerLength: ItemBLength, Weight: Weight, MoveChildren: bPropagateToChildren,
        End?: EffectorItem, Pole: Rig.Math.RotateVector(PoleVector, place.Transform.Rotation),
        StretchStart?: StretchStartRatio, MaximumStretch?: StretchMaximumRatio)
  drop DebugSettings
TwoBoneIKSimpleVectors
  made = Rig.TwoBoneIKPositions{poleKind: "Position", allowsStretch: bEnableStretch}(Root, Root,
    Effector, Effector, BoneALength, BoneBLength, Pole: PoleVector,
    StretchStart?: StretchStartRatio, MaximumStretch?: StretchMaximumRatio)
  Elbow -> made.SolvedJoint
  Effector -> made.SolvedEnd
TwoBoneIKSimpleTransforms
  made = Rig.TwoBoneIKTransforms{poleKind: "Position", allowsStretch: bEnableStretch}(Root, Elbow,
    Effector, Effector, PrimaryAxis, SecondaryAxis, SecondaryAxisWeight, BoneALength,
    BoneBLength, Pole: PoleVector, StretchStart?: StretchStartRatio,
    MaximumStretch?: StretchMaximumRatio)
  Root -> made.SolvedUpper
  Elbow -> made.SolvedLower
  Effector -> made.SolvedEnd
)";

constexpr StringView Chains = R"(
CCDIKItemArray
  Rig.CCDIK(Items, EffectorTransform, Precision, MaxIterations, bStartFromTail,
    BaseRotationLimit, TurnLimits: RotationLimits.Limit, LimitItems: RotationLimits.Item,
    Weight: Weight, MoveChildren: bPropagateToChildren)
  when is(Weight,1.0) is false
    differs it blends the whole chain once, and Unreal blends each item again after its parent moved
FABRIKItemArray
  Rig.FABRIK(Items, EffectorTransform, Precision, MaxIterations, bSetEffectorTransform, Weight,
    bPropagateToChildren)
  when is(Weight,1.0) is false
    differs it blends the whole chain once, and Unreal blends each item again after its parent moved
MultiFABRIK
  Rig.MultiFABRIK(bone(RootBone), bone(Effectors.Bone), Effectors.Location, Precision,
    MaxIterations, MoveChildren: bPropagateToChildren)
  differs its root turns with the chains, and in Unreal the root keeps its rotation
# A direction pole in UE is the place that far from the middle of both ends. At 1 cm the side the second axis
# faces differs from that of a far pole.
SpringIK
  when PoleVectorKind is Direction
    first = Rig.GetTransform(bone(StartBone), "Global")
    last = Rig.GetTransform(bone(EndBone), "Global")
    center = Rig.Math.Lerp(first.Transform.Translation, last.Transform.Translation, 0.5)
    when isNone(PoleVectorSpace) is true
      pole = Rig.Math.Add(center.Result, PoleVector)
    when isNone(PoleVectorSpace) is false
      place = Rig.GetTransform(bone(PoleVectorSpace), "Global")
      pole = Rig.Math.Add(center.Result, Rig.Math.RotateVector(PoleVector,
        place.Transform.Rotation))
    when bLiveSimulation is false
      Rig.SpringIK{poleKind: "Position", iterations: Iterations,
        keepsLengths: bLimitLocalPosition}(Rig.GetChain(bone(StartBone), bone(EndBone)),
        HierarchyStrength, EffectorStrength, EffectorRatio, RootStrength, RootRatio, Damping,
        Pole: pole.Result, FlipPole: bFlipPolePlane, PrimaryAxis: PrimaryAxis,
        SecondaryAxis: SecondaryAxis, MoveChildren: bPropagateToChildren)
    when bLiveSimulation is true
      Rig.SpringIKOverTime{poleKind: "Position",
        keepsLengths: bLimitLocalPosition}(Rig.GetChain(bone(StartBone), bone(EndBone)),
        HierarchyStrength, EffectorStrength, EffectorRatio, RootStrength, RootRatio, Damping,
        Pole: pole.Result, FlipPole: bFlipPolePlane, PrimaryAxis: PrimaryAxis,
        SecondaryAxis: SecondaryAxis, MoveChildren: bPropagateToChildren)
  when PoleVectorKind is Location
    when bLiveSimulation is false
      Rig.SpringIK{poleKind: "Position", isPoleInSpace: not(isNone(PoleVectorSpace)),
        iterations: Iterations,
        keepsLengths: bLimitLocalPosition}(Rig.GetChain(bone(StartBone), bone(EndBone)),
        HierarchyStrength, EffectorStrength, EffectorRatio, RootStrength, RootRatio, Damping,
        Pole: PoleVector, FlipPole: bFlipPolePlane, PrimaryAxis: PrimaryAxis,
        SecondaryAxis: SecondaryAxis, MoveChildren: bPropagateToChildren,
        PoleSpace?: bone(PoleVectorSpace))
    when bLiveSimulation is true
      Rig.SpringIKOverTime{poleKind: "Position", isPoleInSpace: not(isNone(PoleVectorSpace)),
        keepsLengths: bLimitLocalPosition}(Rig.GetChain(bone(StartBone), bone(EndBone)),
        HierarchyStrength, EffectorStrength, EffectorRatio, RootStrength, RootRatio, Damping,
        Pole: PoleVector, FlipPole: bFlipPolePlane, PrimaryAxis: PrimaryAxis,
        SecondaryAxis: SecondaryAxis, MoveChildren: bPropagateToChildren,
        PoleSpace?: bone(PoleVectorSpace))
  when bLiveSimulation is true
    differs it moves in real time, and Unreal moves as many times faster as its iterations
  drop Iterations
  drop DebugSettings
PBIK
  Rig.FullBodyIK{iterations: Settings.Iterations, subIterations: Settings.SubIterations,
    massMultiplier: Settings.MassMultiplier, allowsStretch: Settings.bAllowStretch,
    rootBehavior: Settings.RootBehavior, rootPrePull: Settings.PrePullRootSettings,
    pullChainAlpha: Settings.GlobalPullChainAlpha, maxAngle: Settings.MaxAngle,
    overRelaxation: Settings.OverRelaxation,
    goals: columns(Effectors, Bone, StrengthAlpha, ChainDepth, PullChainAlpha, PinRotation),
    bones: BoneSettings, excludedBones: ExcludedBones}(bone(Root), bone(Effectors.Bone),
    Effectors.Transform, Effectors.PositionAlpha, Effectors.RotationAlpha)
  drop Debug
SlideChainItemArray
  Rig.SlideChain(Items, SlideAmount, MoveChildren: bPropagateToChildren)
DistributeRotationForItemArray
  Rig.DistributeRotation(Items, Rotations.Rotation, Rotations.Ratio, RotationEaseType,
    Weight: Weight)
ModifyTransforms
  when is(WeightMinimum,0.0) is true
    when is(WeightMaximum,1.0) is true
      Rig.ModifyTransforms{mode: Mode}(ItemToModify.Item, ItemToModify.Transform, Weight)
    when is(WeightMaximum,1.0) is false
      Rig.ModifyTransforms{mode: Mode}(ItemToModify.Item, ItemToModify.Transform,
        Rig.Math.Remap(Weight, Rig.Math.Minimum(WeightMinimum, WeightMaximum),
        Rig.Math.Maximum(WeightMinimum, WeightMaximum), 0.0, 1.0, true))
  when is(WeightMinimum,0.0) is false
    Rig.ModifyTransforms{mode: Mode}(ItemToModify.Item, ItemToModify.Transform,
      Rig.Math.Remap(Weight, Rig.Math.Minimum(WeightMinimum, WeightMaximum),
      Rig.Math.Maximum(WeightMinimum, WeightMaximum), 0.0, 1.0, true))
  when Mode is AdditiveGlobal
    when hasMany(ItemToModify) is true
      differs an item whose parent is also in the list moves once, and in Unreal it moves twice
ChainInfo
  info = Rig.ChainInfo(Items, Param, bInitial)
  InterpolatedTransform -> info.Transform
  ChainLength -> info.Length
  ParamLength -> info.Distance
  SegmentInfo.SegmentIndex -> info.Segment
  SegmentInfo.SegmentLength -> info.SegmentLength
  SegmentInfo.SegmentParam -> info.SegmentRatio
  SegmentInfo.SegmentParamLength -> Rig.Math.Multiply(info.SegmentLength, info.SegmentRatio)
  SegmentInfo.SegmentStartItem -> info.SegmentStart
  SegmentInfo.SegmentStartItemIndex -> info.Segment
  SegmentInfo.SegmentEndItem -> info.SegmentEnd
  SegmentInfo.SegmentEndItemIndex -> Rig.Math.Add(info.Segment, 1)
  when bCalculateStretch is true
    ChainStretchFactor -> info.Stretch
    SegmentInfo.SegmentStretchFactor -> info.SegmentStretch
  when bCalculateStretch is false
    ChainStretchFactor -> 1.0
    SegmentInfo.SegmentStretchFactor -> 1.0
  drop bDebug
  drop DebugScale
)";

// UE의 물결은 라디안이고 Rocks는 도다. 키가 없는 커브는 UE에서 1이다.
constexpr StringView Harmonics = R"(
ItemHarmonics
  Rig.ItemHarmonics{rotationOrder: RotationOrder}(Targets.Item, Targets.Ratio, WaveSpeed,
    WaveAmplitude, WaveFrequency, WaveOffset, WaveNoise, WaveEase, WaveMinimum, WaveMaximum)
ChainHarmonicsPerItem
  chain = Rig.GetFirstChildChain(ChainRoot)
  when Reach.bEnabled is true
    Rig.ChainReach{targetKind: "Position"}(chain.Items, Reach.ReachTarget, Reach.ReachAxis,
      Reach.ReachMinimum, Reach.ReachMaximum, Reach.ReachEase)
  when Wave.bEnabled is true
    when hasCurveAsset(WaveCurve) is true
      none its curve is an asset; copy the keys into the node
    Rig.ChainWave{curve: pick(hasKeys(WaveCurve), WaveCurve, 1.0)}(chain.Items, Speed: Speed,
      Amplitude: Rig.Math.Scale(Wave.WaveAmplitude, 57.29577951308232),
      Frequency: Wave.WaveFrequency, Offset: Wave.WaveOffset, Noise: Wave.WaveNoise,
      Ease: Wave.WaveEase, Minimum: Wave.WaveMinimum, Maximum: Wave.WaveMaximum)
  when Pendulum.bEnabled is true
    Rig.ChainPendulum(chain.Items, Pendulum.PendulumStiffness, Pendulum.PendulumGravity,
      Pendulum.PendulumBlend, Pendulum.PendulumDrag, Pendulum.PendulumMinimum,
      Pendulum.PendulumMaximum, Pendulum.PendulumEase, Pendulum.UnwindAxis,
      Pendulum.UnwindMinimum, Pendulum.UnwindMaximum)
    differs its pendulum does not depend on the frame rate, and swings the next item of the chain
  when Reach.bEnabled is true
    when any(Wave.bEnabled, Pendulum.bEnabled) is true
      differs the whole chain reaches before it waves, and in Unreal each item does both in turn
  drop bDrawDebug
  drop DrawWorldOffset
)";

// 처음 값은 지금 값을 넘겨받을 때만 뜻이 있다. UE의 회전 스프링은 라디안이고 Rocks는 도다.
constexpr StringView Springs = R"(
SpringInterpV2 SpringInterpVectorV2
  spring = Rig.SpringInterpolate{usesCurrent: bUseCurrentInput}(Target, Strength,
    CriticalDamping, Force, TargetVelocityAmount, Current?: Current)
  Result -> spring.Result
  Velocity -> spring.Velocity
  when bUseCurrentInput is true
    when bInitializeFromTarget is true
      differs it starts at the current value, not at the target
SpringInterpQuaternionV2
  spring = Rig.SpringRotation{usesCurrent: bUseCurrentInput}(Target, Strength, CriticalDamping,
    Rig.Math.Scale(Torque, 57.29577951308232), TargetVelocityAmount, Current?: Current)
  Result -> spring.Result
  AngularVelocity -> Rig.Math.ToRadians(spring.Velocity)
  when bUseCurrentInput is true
    when bInitializeFromTarget is true
      differs it starts at the current value, not at the target
SphericalPoseReader
  OutputParam -> Rig.SphericalPoseReader{isInSpace: not(isNone(OptionalParentItem))}(DriverItem,
    DriverAxis, Rig.Math.MakeRotator(RotationOffset.Y, RotationOffset.Z, RotationOffset.X),
    ActiveRegionSize, FalloffSize, ActiveRegionScaleFactors.PositiveWidth,
    ActiveRegionScaleFactors.NegativeWidth, ActiveRegionScaleFactors.PositiveHeight,
    ActiveRegionScaleFactors.NegativeHeight, FalloffRegionScaleFactors.PositiveWidth,
    FalloffRegionScaleFactors.NegativeWidth, FalloffRegionScaleFactors.PositiveHeight,
    FalloffRegionScaleFactors.NegativeHeight, FlipWidthScaling, FlipHeightScaling,
    Space?: OptionalParentItem)
  drop Debug
)";

constexpr StringView Prefix = "RigUnit_";

constexpr ExchangeRigTableText Tables[] = {
    {Prefix, Constraints}, {Prefix, TwoBones}, {Prefix, Chains},
    {Prefix, Harmonics},   {Prefix, Springs},
};

} // namespace exchange_rig_solver_table

Span<const ExchangeRigTableText> ExchangeRigSolverTables() noexcept {
    return exchange_rig_solver_table::Tables;
}

} // namespace rocks::exchange_detail
