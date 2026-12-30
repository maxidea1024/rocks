# 25. 부록: UE 5.8 Niagara 콘텐츠 전수 목록

`Engine/Build/Commit.gitdeps.xml`(UE 5.8.4 로컬 클론)에서 `Engine/Plugins/FX/Niagara/Content/` 아래 `.uasset` 경로를 폴더별로 모은 목록이다(2026-12-14 생성). 파일 1,276개 중 `.uasset` 1,157개, 나머지는 아이콘 `.png` 71·`.svg` 47과 변환 스크립트 `.py` 1이다. 로컬 클론에 실제로 있는 것은 154개(19.1절 등급 L)이고 나머지는 경로만 있다(등급 P, PUO1).

19장 라이브러리 완료 기준(PU24)은 이 표 전부다. 이름 끝 `_V2`·`V2/` 폴더 같은 버전 판은 최신 판만 Rocks 자산으로 만들고 옛 판은 버전 변환 대상이다(16.9절). `CascadeConversion` 폴더는 Cascade 변환 전용이라 범위 밖이다(1.4절).

| 폴더 | 수 | 자산 |
|---|---|---|
| `Blueprints` | 3 | NiagaraPreview, NiagaraPreviewAxisLODDistance, PreviewMat |
| `DefaultAssets` | 18 | DefaultDecalMaterial, DefaultDynamicInputs, DefaultFunction, DefaultModule, DefaultRIbbonMaterial, DefaultSpriteMaterial, DefaultSystem, DefaultTextureSpriteMaterial, M_DepthFade_SpriteSimple, M_Gnomon, M_Gnomon_Alpha, M_NiagaraUVDebug, S_Arrow, S_Gnomon, ScenePreviewCube, TABC_EmitterWizard, TABC_SystemWizard, T_NiagaraUVDebug |
| `DefaultAssets/Curves` | 3 | DefaultAlphaScaleByDistance, DefaultSizeScaleByDistance, DefaultSpawnCountScaleByDistance |
| `DefaultAssets/Curves/Templates` | 10 | DropOff, EaseIn, LinearRampDown, LinearRampDownUp, LinearRampUp, LinearRampUpDown, PulseOut, RampUpDown, SmoothRampDown, SmoothRampUp |
| `DefaultAssets/GeometryCache` | 5 | DefaultGeometryCacheAsset, M_DefaultGeometryCacheMaterial, M_DefaultGeometryCacheMaterial_Blue, M_DefaultGeometryCacheMaterial_Green, M_DefaultGeometryCacheMaterial_Red |
| `DefaultAssets/Icons` | 1 | Niagara_Icon |
| `DefaultAssets/Structs` | 3 | CollisionEvent, LocationEvent, LocationEvent_V2 |
| `DefaultAssets/Templates/BehaviorExamples` | 25 | GridLocation, InfiniteParticleLifetime, InterpolateValueOverTime, KillParticles, MeshArrays, MeshOrientation, MeshRotationForce, NormalizedExecutionIndex, ParticlesUniqueID, PendulumConstraint, PlayAudio, RenderTargetTexturePainter, RendererBindingOverrides, RendererVisibility, RenderersWithNoParticles, RibbonID, RibbonLinkOrder, RibbonShapes, SpawnGroups, SpawnGroupsFromMultipleBones, SpawnInterpolation, SpriteFacingAndAlignment, SubUVAnimation, WaveForms, WorkingWithAttributes |
| `DefaultAssets/Templates/CascadeConversion` | 1 | CompletelyEmpty |
| `DefaultAssets/Templates/Emitters` | 14 | BlowingParticles, ConfettiBurst, DirectionalBurst, DynamicBeam, Fountain, HangingParticulates, LocationBasedRibbon, Minimal, OmnidirectionalBurst, RecycleParticlesInView, SimpleSpriteBurst, SingleLoopingParticle, StaticBeam, UpwardMeshBurst |
| `DefaultAssets/Templates/Systems` | 7 | AttributeReaderTrails, DirectionalBurst, DirectionalBurstLightweight, FountainLightweight, MinimalLightweight, RadialBurst, SimpleExplosion |
| `DynamicInputs/Add` | 6 | Add_Float, Add_Integer, Add_LinearColor, Add_Vector, Add_Vector2, Add_Vector4 |
| `DynamicInputs/Angles` | 9 | AngleConversion, Cosine, DegreesToNormalizedAngle, DegreesToRadians, NormalizedAngleToDegrees, NormalizedAngleToRadians, RadiansToDegrees, RadiansToNormalizedAngle, Sine |
| `DynamicInputs/Arrays` | 12 | SelectBoolFromArray, SelectFloatFromArray, SelectIntFromArray, SelectIntFromWeightedDistributionArray, SelectLinearColorFromArray, SelectMatrixFromArray, SelectNiagaraID_FromArray, SelectPositionFromArray, SelectQuaternionFromArray, SelectVector2DFromArray, SelectVector4_FromArray, SelectVectorFromArray |
| `DynamicInputs/Bool` | 7 | Boolean_AndOperation, Boolean_NotOperation, Boolean_OrOperation, ENiagaraBooleanLogicOps, InvertBool, SetBoolByFloatComparison, SetBoolByIntComparison |
| `DynamicInputs/Bool/v2` | 1 | SetBoolByFloatComparison |
| `DynamicInputs/Camera` | 2 | CameraFade, DistanceToCamera |
| `DynamicInputs/CascadeConversion` | 1 | SplitVector |
| `DynamicInputs/Clamp` | 1 | ClampFloat |
| `DynamicInputs/Clamp/Float` | 1 | RemapRange |
| `DynamicInputs/DataInterface` | 3 | GenerateIntFromCounter, RandomTriCoordinate_SkeletalMesh, RandomTriCoordinate_StaticMesh |
| `DynamicInputs/Divide` | 8 | Divide_Float, Divide_Int, Divide_LinearColor, Divide_LinearColorByFloat, Divide_Vector, Divide_Vector2, Divide_Vector4, Divide_Vector4_ByFloat |
| `DynamicInputs/Execution` | 4 | ReturnExecIndex, ReturnNormalizedExecIndex, ReturnParticleID, ReturnParticleID_AsFloat |
| `DynamicInputs/Execution/V2` | 1 | ReturnParticleIDAttributes |
| `DynamicInputs/Fmod` | 4 | Fmod_Float, Fmod_INT, ModuloFloat, ModuloInt |
| `DynamicInputs/Helpers` | 24 | DistributionCurveFloat, DistributionCurveVector, DistributionCurveVector2D, MaskBool, MaskBoolBySpawnGroup, MaskFloat, MaskFloatBySpawnGroup, MaskInt, MaskIntBySpawnGroup, MaskLinearColor, MaskLinearColorBySpawnGroup, MaskPosition, MaskQuaternion, MaskVector, MaskVector2d, MaskVector2dBySpawnGroup, MaskVector4, MaskVectorBySpawnGroup, NormalizeDistanceRange, NormalizeVector, RampInOut, SafeNormalizeVector, SimulationPosition, Waveform |
| `DynamicInputs/Integer` | 4 | Round_Float, Round_Vector, Round_Vector2D, Round_Vector4 |
| `DynamicInputs/Integer/V2` | 1 | Round_Float |
| `DynamicInputs/Lerp` | 9 | Lerp_Float, Lerp_Position, Lerp_Vector, Lerp_Vector2, Lerp_VectorComponents, SmoothLerpOverTime_Color, SmoothLerpOverTime_Float, SmoothLerpOverTime_Position, SmoothLerpOverTime_Vector |
| `DynamicInputs/LinearColor` | 10 | HueShiftLinearColor, LerpLinearColors, MakeFloat4FromVectorAndFloat, MakeLinearColorFromFloat4, MakeLinearColorFromHSV, MakeLinearColorFromVector4, MakeLinearColorFromVectorAndFloat, MakeVector4FromVectorAndFloat, MakeVector4_FromLinearColor, MultiplyLinearColor |
| `DynamicInputs/Masks` | 1 | ConeMask |
| `DynamicInputs/Masks/V2` | 1 | ConeMask |
| `DynamicInputs/Math` | 39 | Abs_Float, CalculateParticleRadius, CalculateRadiusFromSpriteSize, CalculateTheVolumeOfA_Box, Ceil_Float, Clamp_Vector, CompareFloats, ConeSphereIntersection, DeriveZ, Floor_Float, Frac_Float, GetBoolArrayCount, GetColorArrayCount, GetFloatArrayCount, GetInt32ArrayCount, GetMatrixArrayCount, GetMatrixRotation, GetMatrixScale, GetMeshArrayCount, GetNiagaraIDArrayCount, GetPositionArrayCount, GetQuaternionArrayCount, GetUInt8ArrayCount, GetVector2DArrayCount, GetVector4ArrayCount, GetVectorArrayCount, LerpMultipleFloats, LerpMultipleVectors, MakeTransform, Max_Float, Max_Int, Min_Float, Min_Int, Nlerp_input, OneMinusFloat, ReturnLargestFloat, SlerpVector, TransformPositionByMatrix, TransformVectorByMatrix |
| `DynamicInputs/Meshes` | 10 | GetMeshBounds, GetMeshRendererRadius, GetVertexCount, MakeRibbonIDFromSpawnGroup, RandomSpecificBone, RandomSpecificSocket, SpawnGroup, SpecificBone, SpecificSocket, SplitMeshTriCoordinate |
| `DynamicInputs/Multiply` | 12 | Multiply_Float, Multiply_FloatByInt, Multiply_Int, Multiply_LinearColorByFloat, Multiply_Vector, Multiply_Vector2, Multiply_Vector2D, Multiply_Vector2D_ByFloat, Multiply_Vector4, Multiply_Vector4_ByFloat, Multiply_VectorByFloat, ScaleAndBiasFloat |
| `DynamicInputs/NiagaraID` | 1 | MakeNiagaraIDFromInt |
| `DynamicInputs/Power` | 1 | Power |
| `DynamicInputs/Random` | 5 | FixedSeedRandomFloat, RandomBool, RandomInt, RandomIntFromBoolCondition, RandomVector |
| `DynamicInputs/Random/V2` | 2 | RandomBool, RandomVector |
| `DynamicInputs/Rotation` | 5 | InvertQuaternion, LerpQuaternion, MakeQuaternion, MultiplyQuaternion, RandomQuaternion |
| `DynamicInputs/Scalability` | 10 | DistanceBasedColor, DistanceBasedFloat, DistanceBasedVec2, DistanceBasedVec3, IsEmitterComplete, IsPlatformSetActive, ScalabilityDistanceBasedFloat, ScalabilityDistanceBasedLinearColor, ScalabilityDistanceBasedVector, ScalabilityDistanceBasedVector2D |
| `DynamicInputs/ScaleByCurve` | 4 | ScaleFloatByCurve, ScaleLinearColorByCurve, ScaleVector2DByCurve, ScaleVectorByCurve |
| `DynamicInputs/Splitscreen` | 2 | IsSplitscreenActive, SplitscreenPlayerCount |
| `DynamicInputs/StaticBool` | 1 | StaticBool_NotOperation |
| `DynamicInputs/Subtract` | 7 | Subtract_Float, Subtract_Integer, Subtract_LinearColor, Subtract_Position, Subtract_Vector, Subtract_Vector2, Subtract_Vector4 |
| `DynamicInputs/Transforms` | 5 | ConvertPositionToVector, ConvertVectorToPosition, MultiplyMatrix, TransformPosition, TransformVector |
| `DynamicInputs/Transforms/Position` | 1 | TransformPosition |
| `DynamicInputs/TypeConversions` | 44 | BaryCentricCoordFromTriangleCoordinate, BreakLinearColor, BreakVector, BreakVector2D, BreakVector4, FloatFromBool, FloatToInt, MakeCustomFloatFromBool, MakeCustomIntFromBool, MakeCustomLinearColorFromBool, MakeCustomPositionFromBool, MakeCustomQuaternionFromBool, MakeCustomVector2DFromBool, MakeCustomVector4FromBool, MakeCustomVectorFromBool, MakeFloatFromInt, MakeFloatFromLinearColor, MakeFloatFromVector, MakeFloatFromVector2d, MakeFloatFromVector4, MakeIntFromBool, MakeIntFromFloat, MakeLinearColor, MakeLinearColorFromFloat, MakeQuatFromAxisAngle, MakeVector, MakeVector2D, MakeVector3_FromColor, MakeVector4, MakeVector4_FromFloat, MakeVectorFromLinearColorHSV, MakeVectorFromLinearColorRGB, NormalizeFloat, SplitLinearColor, SplitVector, SplitVector2D, SplitVector4, ToAxisAngle, TriangleIndexFromTriangleCoordinate, Vector2DFromFloat, Vector2DLength, VectorFromFloat, VectorLength, VectorLengthSafe |
| `DynamicInputs/UniformRange` | 8 | LinearColorAlongVector, UniformAOrBFloat, UniformRangedFloat, UniformRangedInt, UniformRangedLinearColor, UniformRangedVector, UniformRangedVector2D, UniformRangedVector4 |
| `DynamicInputs/UniformRange/V2` | 11 | RandomJitterFloat, RandomJitterInt, RandomJitterVector, RandomJitterVector2D, RandomJitterVector4, RandomRangeFloat, RandomRangeInt, RandomRangeVector, RandomRangeVector2D, RandomRangeVector4, UniformRangedLinearColor |
| `DynamicInputs/UniformRange/V3` | 1 | RandomRangeLinearColor |
| `DynamicInputs/ValueFromCurve` | 5 | ColorFromCurve, FloatFromCurve, Vector2DFromCurve, Vector4FromCurve, VectorFromCurve |
| `DynamicInputs/Vectors` | 13 | CrossProduct, DotProduct, FindMidPointBetweenPositions, FindMidPointBetweenVectors, FindQuatBetweenTwoVectors, NegateVector, OrientMeshToVector, ReturnCameraProperty, ReturnCameraVector, ReturnMeshOrientationAxis, RotateVector, RotateVectorByQuaternion, ScaleAndBiasA_Vector |
| `DynamicInputs/Vectors/Position` | 6 | AddVectorToPosition, DistanceBetweenPositions, FindMidPointBetweenPositions, LerpPosition, ReturnCameraPosition, SubtractVectorFromPosition |
| `Enums` | 112 | ENiagaraAerodynamicDragPivotMode, ENiagaraAnimTrailWidthMode, ENiagaraArraySamplingMode, ENiagaraBoneSamplingMode, ENiagaraBoneSocketSamplingMode, ENiagaraBooleanLogicOps, ENiagaraBooleanLogicOps_v2, ENiagaraCalculateRadiusOptions, ENiagaraCalculateSpriteRadiusOptions, ENiagaraChannelCorrelation, ENiagaraCollisionRadiusOptions, ENiagaraCoordinateSpace, ENiagaraCurlNoiseQuality, ENiagaraDecalTransforms, ENiagaraDragCoefficientShapeMode, ENiagaraDragMethodMode, ENiagaraEmitterLifeCycleMode, ENiagaraEmitterScalabilityMode, ENiagaraEmitterScalabilityMode_Limited, ENiagaraExpansionMode, ENiagaraFloatFromLinearColorOptions, ENiagaraFrictionMergeType, ENiagaraGBufferList_v2, ENiagaraGBufferSnapToDepth, ENiagaraGPUDepthResponseType, ENiagaraGridPlacementType, ENiagaraHSVToRGBInputSelector, ENiagaraInactiveMode, ENiagaraKillVolumeOptions, ENiagaraLinearColor_Channels, ENiagaraMassByVolume, ENiagaraMassCalculationForRendererTypes, ENiagaraMeshOrSprite, ENiagaraMeshSamplingMode, ENiagaraMeshSurfaceSamplingMode, ENiagaraMeshTransforms, ENiagaraMinOrMax, ENiagaraNumericVariableTypes, ENiagaraOrientationAxis, ENiagaraQuaternionDerivationTechnique, ENiagaraRandomnessEvaluation, ENiagaraRandomnessMode, ENiagaraRegionCoordinateSpace, ENiagaraRegionTransformOrder, ENiagaraRestitutionMergeType, ENiagaraSUbUVAnimationMode, ENiagaraScaleColorMode, ENiagaraShapeTorusMode, ENiagaraSimulationTarget, ENiagaraSkelMeshPositionSamplingMode, ENiagaraSkelMeshTransforms, ENiagaraSkelSamplingFilteringMode, ENiagaraSkelSamplingModeFull, ENiagaraSkeletalSpawning, ENiagaraSocketSamplingMode, ENiagaraSphereDistributionMode, ENiagaraSystemInactiveMode, ENiagaraTorusDistributionMode, ENiagaraTorusMode, ENiagaraTriangleSamplingMode, ENiagaraVector2_Channels, ENiagaraVector3_Channels, ENiagaraVector4_Channels, ENiagaraVectorNoiseQuality, ENiagaraVertexFilteringMode, ENiagaraVertexSamplingMode, ENiagara_AttributeSamplingApplyOutput, ENiagara_AudioParamType, ENiagara_BankOnTurns, ENiagara_CPUCollisionType, ENiagara_CameraMeshOrientation, ENiagara_CameraProperties, ENiagara_CameraVectors, ENiagara_CollisionType, ENiagara_ColorInitializationMode, ENiagara_ColorInput, ENiagara_DirectReadApplicationMode, ENiagara_DirectReadParticleIDSampling, ENiagara_DirectReadSamplingMode, ENiagara_EmitterLocSamplingMode, ENiagara_EmitterStateOptions, ENiagara_FadeOperationType, ENiagara_Float4Channel, ENiagara_GPUCollisionType, ENiagara_IDAttributes, ENiagara_InfiniteLoopDuration, ENiagara_LifetimeInheritanceOptions, ENiagara_LifetimeMode, ENiagara_MassInitializationMode, ENiagara_MultipleLerpCount, ENiagara_PositionInitializationMode, ENiagara_PositionInput, ENiagara_RotationDefinitionApproach, ENiagara_SizeScaleMode, ENiagara_SpawnBurstMode, ENiagara_SpriteRotationMode, ENiagara_SubUVLookupMode, ENiagara_SubUVLookupModeV2, ENiagara_TransformBaseOptions, ENiagara_TransformMode, ENiagara_TransformOrientationMode, ENiagara_UVFlippingMode, ENiagara_VelocityInput, ENiagara_WaterInteractionStruct, ENiagara_WaveformBlendMode, ENiagara_WaveformCount, ENiagara_Waveforms, ENiagara_WrapClamp, EniagaraAlternateRendererModes, Niagara_Units, SpriteRadius, TorusMode |
| `Enums/Angles` | 1 | ENiagara_AngleInput |
| `Enums/Audio` | 1 | PlayAudioMode |
| `Enums/CascadeConversion` | 2 | ECascadeNiagaraOrbitChainMode, ECascadeNiagaraTwoVectorChannels |
| `Enums/Collision` | 1 | SceneDepthCollisionQueryMethod |
| `Enums/Comparison` | 1 | CompareValues |
| `Enums/DistanceFields` | 3 | ENiagara_BoundsCalculationMethod, ENiagara_GDFQueryExecutionRate, ENiagara_GlobalVsRigidBodyDistanceFields |
| `Enums/Events` | 1 | ENiagara_LocEventType |
| `Enums/Location` | 5 | ENiagaraRingDiscMode, ENiagara_BoxPlaneMode, ENiagara_ConeMode, ENiagara_CylinderMode, ENiagara_LocationShapes |
| `Enums/Masks` | 2 | ENiagaraDebugDrawShape, ENiagaraRegionMaskValue |
| `Enums/NeighborQuery` | 1 | ENiagaraNeighborQueryAddMethod |
| `Enums/Recycle` | 7 | ENiagaraRecycleAttributeMode, ENiagaraRecycleColorMode, ENiagaraRecycleLifetimeMode, ENiagaraRecycleMassMode, ENiagaraRecycleRendererType, ENiagaraRecycleSpriteRotationMode, ENiagaraRecycleSpriteSizeMode |
| `Enums/Ribbons` | 2 | ENiagara_UnsetDirectSet, ENiagara_UnsetDirectSetRandom |
| `Enums/SpriteRenderer` | 3 | ENiagara_AutomaticManual, ENiagara_FPSPlayrate, ENiagara_ScaleSpriteSize |
| `Enums/StaticMesh` | 5 | ENiagara_MeshLocalBoundsCalcMethod, ENiagara_StaticSamplingMode, ENiagara_StaticSocketMode, ENiagara_StaticTriangleMode, ENiagara_StaticVertexMode |
| `Enums/Transforms` | 9 | ENiagara_LWCConvertPosToVec, ENiagara_LWCConvertVecToPos, ENiagara_MakeQuaternionOptions, ENiagara_MeshOrientationOptions, ENiagara_OffsetMode, ENiagara_RotationMode, ENiagara_ScaleMode, ENiagara_TransformOrder, ENiagara_TransformType |
| `Enums/Utility` | 19 | ENiagaraDebugDrawLineMode, ENiagaraDebugDrawMode, ENiagaraGBufferList, ENiagaraGBufferQueryType, ENiagara_CurlNoiseRemapType, ENiagara_DynamicMaterialParametersInputMode, ENiagara_ImportanceColorMode, ENiagara_ImportanceRejectionMode, ENiagara_IntegerConversion, ENiagara_OrientVectorCount, ENiagara_PartitionMode, ENiagara_PartitionMode_v2, ENiagara_SplinePointCount, ENiagara_TImelineMode, ENiagara_TimelineAuthority, ENiagara_TimelineOutput, ENiagara_TimelineOutputMode, ENiagara_UpdateMeshOrientationMode, ENiagara_VelocityMode |
| `Enums/Wind` | 9 | ENiagaraWindCollisionMode, ENiagaraWindCombingMode, ENiagaraWindFrictionDistanceMode, ENiagaraWindFrictionMode, ENiagaraWindGroundMaskMode, ENiagaraWindOffsetMode, ENiagaraWindTurbulenceContributionMode, ENiagaraWindTurbulenceFrequencyMode, ENiagaraWindTurbulenceMode |
| `Functions` | 49 | AreaOfA_TruncatedCircle, CalculateMeshRadius, CalculateRadiusFromSpriteSize, CalculateTheGlobalDistanceFieldSurfaceNormal_GPU, CalculateTheVolumeOfA_Box, CalculateTriangleArea, ConeConstraint, DeriveThirdOrthogonalVector, DirectionAndLength, DirectionAndLengthSafe, DistanceBasedFalloff, FindAngleBetweenVectors, FindNearestDistanceFieldSurface_GPU, FindPerpendicular2dVector, FindPlaneNormal, GaussianRandomFloat, GaussianRandomVector, GetRandomInfo, IncrementOverTime, IndexToGridLocation, IsolateLongestVectorComponent, LineSegmentPlaneIntersection, MakeScaleMatrix, MakeTransformMatrix, MakeTranslationMatrix, MakeVectorsOrthogonal, NormalizeDistanceRange, NormalizedExecutionIndex, ParametricTorus, ParametricTorusKnot, PointToLineSegmentDistance, PolarToCartesianCoordinates, ProjectVectorOnPlane, RandomBool, RandomPointInBox, RandomPointInSphere, RandomRange, RandomRangeFloat, RandomRangeInteger, RandomUnitVector, RandomVector, RandomVectorInCone, ReflectVector, RemapRange, SimulationStageIterationInfo, SphereTraceDistanceField_GPU, SphericalToCartesianCoordinates, UniqueRandomInRange, WedgeLocation |
| `Functions/Blending` | 2 | HeightLerp, SmoothGradientThreshold |
| `Functions/Camera` | 9 | CalculateCameraTransforms, CalculateFOV, GetCameraPropertiesGPU, GetClipSpaceTransformsGPU, GetFieldOfViewGPU, GetViewPropertiesGPU, GetViewSpaceTransformsGPU, ProjectionMatrix, ViewRotationMatrix |
| `Functions/CascadeConversion` | 1 | CascadeConversion_CalculateOrbitOffset |
| `Functions/ChannelMasks` | 3 | SelectV2Channel, SelectV3Channel, SelectV4Channel |
| `Functions/Collision` | 2 | PlaneSphereCollisionDetection, RandomizeCollisionNormals |
| `Functions/DataPacking` | 6 | CompressQuaternionGPU, DecompressQuaternionGPU, Niagara_DecompressQuaternion, Niagara_RotateMeshParticleWithQuaternion, OctahedronToUnitVectorGPU, UnitVectorToOctahedronGPU |
| `Functions/Debug` | 1 | DrawDebugArrow |
| `Functions/Drag` | 1 | DragVelocity |
| `Functions/Emitter` | 1 | EmitterChangeState |
| `Functions/Forces` | 2 | SpringForce, SpringForceFloat |
| `Functions/GBuffer` | 2 | ScreenUVToWorldPosition, WorldPositionToScreenUV |
| `Functions/Helpers` | 16 | AdvancePosition, AdvancePositionWithAcceleration, DoOnce_fn, FN_FirstFrame_Numeric, HoudiniQuatToUnrealQuat, HoudiniVectorToUnrealVector, IsPointAbovePlane, IsPointBetweenSlabs, IsPointInsideBox, IsPointInsideCone, IsPointInsideSphere, PointPlaneDistance, PointPlaneProject, ProjectPositionOnPlane, ScaleUVsByCenter, SetBoolByTimer |
| `Functions/Intersections` | 2 | CalculateCylinderPlaneIntersectionArea, SphereCast_GlobalDistanceField |
| `Functions/Intersections/v2` | 1 | CalculateCylinderPlaneIntersection |
| `Functions/LinearColor` | 3 | HSVToRGB, HueShiftLinearColor, RGBToHSV |
| `Functions/Localspace` | 20 | ENiagaraCoordinateSpace, ENiagaraOrientationAxis, LWCSimulationToWorld, LWCWorldToSimulation, NF_InitialParticlePosition, NF_OwnerAxes, NF_TransformBase, NF_TransformOffset, NF_TransformPosition, NF_TransformVector, OwnerAxes, ParticleOwnerPosition, PositionToVector, SimulationPosition, TransformBase, TransformOffset, TransformPosition, TransformQuaternion, TransformVector, VectorToPosition |
| `Functions/Localspace/V2` | 3 | TransformBase, TransformPosition, TransformVector |
| `Functions/Masks` | 5 | ConeMask, RegionMaskBox, RegionMaskPlane, RegionMaskSlab, RegionMaskSphere |
| `Functions/Math` | 47 | CalculateLinePlaneIntersection, CalculateRandomPointInConeSphereIntersection, CalculateVolumeOfA_Sphere, CentimeterMeterConversion, ConeSphereIntersection, ConstrainToPlane, DeriveTriangleInformation, DeriveZ, FindMidPointBetweenPositions, FindMidPointBetweenVectors, FindPixelCenter_1D, FindPixelCenter_2D, FindPlaneRayIntersection, FindTangentialVelocityOnSphere, FloatAsInt, GetMatrixScale, GetMatrixTranslation, IntAsFloat, InterpolateOverTime_Float, InterpolateOverTime_LinearColor, InterpolateOverTime_Position, InterpolateOverTime_Quaternion, InterpolateOverTime_V2, InterpolateOverTime_V3_, InterpolateOverTime_V4, IsValueWithinRange, IsVectorParallel, LerpMultipleNumeric_Fn, MaintainInCameraParticleScale, MaintainInCameraParticleScale_fn, MatchVelocityViaForce, MinMaxOpWithValidChecks, MultiplyTransforms, NearlyEqual, Nlerp_Function, PlaceParticlesOnA_Rectangle_fn, RemapValueRange, SaturateFloat, ScaleAndOffsetVector, ScreenSpaceBoundingBox_SupportFunction, Slerp_Vectors, SmoothLerpOverTime, SpherePlaneIntersection, SpotLightOverlapTest, SubUV_TextureCoordinates, Transform2DLocalPositionToWorldSpace, TransformZ_DepthToCameraRelativePosition |
| `Functions/Math/BarycentricCoordinates` | 4 | FindBarycentricCoordinate, FindNearestBarycentricCoordinateEdge, TranslateBarycentricEdgeCoordinates, ValidateBarycentricCoordinates |
| `Functions/Math/V2` | 1 | SmoothLerpOverTime |
| `Functions/Math/Waveforms` | 1 | CalculateWaveform |
| `Functions/PivotPainter` | 12 | ConvertIndexTo2DLookup, FindPixelCount, PivotPainter16bitTextureAlphaDataTypes, PivotPainter8BitTextureAlphaDataTypes, PivotPainterTextureRGBDataTypes, ms_PivotPainter2_CalculateMeshElementIndex_NF, ms_PivotPainter2_Decode8BitAlphaAxisExtent_NF, ms_PivotPainter2_DecodeAxisVector_NF, ms_PivotPainter2_DecodePostion_NF, ms_PivotPainter2_PackIntegerAsFloat_NF, ms_PivotPainter2_ReturnParentTextureInfo_NF, ms_PivotPainter2_UnpackIntegerAsFloat_NF |
| `Functions/Position` | 1 | RecreateCameraProjection |
| `Functions/Ribbons` | 1 | FindGridLocationRibbonID |
| `Functions/Rotation` | 33 | AlignQuaternions, AngleBetweenQuaternions, AngleUnitConverter, AxisAngleToEuler, AxisAngleToQuaternion, AxisAngleToRotationMatrix, ConvertRotationsToRadians, EulerRadiansToQuaternion, EulerToAxisAngle, EulerToQuaternion, EulerToRotationMatrix, ExtractBasisVectorsFromQuaternion, FindQuatBetween, InverseQuaternion, InvertQuaternion, LerpQuaternion, MakeQuaternionFrom3BasisVectors, MakeQuaternionFromXAndYVectors, MakeQuaternionFromXAndZVectors, MakeQuaternion_Fn, MatrixToQuaternion, MultiplyBy2PI, MultiplyQuaternion, MultiplyVectorWithQuaternion, QuaternionToAxisAngle, QuaternionToRotationMatrix, RandomQuaternion, RotateAngleOnAxis, RotateVector2D, SlerpQuaternion, TransformVectorToMeshSpace, TwoVectorsToQuaternion, XYZRotationToQuaternion |
| `Functions/Rotation/TransformStack` | 1 | TransformStack_Rotation |
| `Functions/SkeletalMesh` | 1 | FindSkeletalMeshTriangleNormal |
| `Functions/Spawn` | 1 | ScaleBurstSpawnCount |
| `Functions/Spline` | 3 | FindPositionAndTangentOnBezierSpline, FindPositionOnBezierSpline, FindPositionOnCatmullRomSpline |
| `Functions/System` | 1 | SystemChangeState |
| `Functions/Textures` | 1 | CalculateA_VolumeTexturesDistanceFieldGradient |
| `Functions/Transform` | 1 | TransformPoints_Fn |
| `Functions/Trig` | 1 | SinXoverXinRadians |
| `Functions/V2` | 11 | CalculateRandomBool, CalculateRandomPointInSphere, CalculateRandomRange, CalculateRandomRangeFloat, CalculateRandomRangeInteger, CalculateRandomUnitVector, ConeMask, DistanceBasedFalloff, FindClosestPointOnLine, FindPlaneNormal, RemapRange |
| `Icons` | 1 | S_ParticleSystem |
| `Icons/Modules` | 6 | T_Icon_Particle_InfiniteLife, T_Icon_Scalability_Emitter, T_Icon_Scalability_System, T_Icon_Solver_LimitAccel, T_Icon_Solver_LimitSpeed, T_Icon_Solver_RotationalSolve |
| `MaterialFunctions` | 3 | ConvertNiagaraPositionToWorldspace, DEPRECATED_RibbonNormals, Niagara_CylindricalRibbonNormals |
| `MaterialFunctions/MeshInterface` | 1 | Niagara_MeshReproductionSpriteUVs |
| `Modules/Actor` | 2 | ActorLocation, SampleActor |
| `Modules/Arrays` | 9 | FillBoolArray, FillColorArray, FillFloatArray, FillIntArray, FillPositionArray, FillQuaternionArray, FillVector2DArray, FillVector4Array, FillVectorArray |
| `Modules/AttributeReader` | 3 | SampleParticlesFromOtherEmitter, SpawnParticlesFromOtherEmitter, UpdateParticlesFromOtherEmitter |
| `Modules/Audio` | 7 | EInitialAudioParamType, InitializeAudioPlayer, PlayAudio, PlayLoopingAudio, PlayPersistentAudio, SetInitialAudioParameter, UpdatePersistentAudio |
| `Modules/Beams` | 6 | BeamEmitterSetup, BeamWidth, BeamWidthScale, ScaleBeamWidth, SpawnBeam, UpdateBeam |
| `Modules/CascadeConversion` | 4 | CascadeConversion_InitialMeshRotation, CascadeConversion_LightProperties, CascadeConversion_Orbit, CascadeConversion_SolveOrbit |
| `Modules/Collision` | 19 | AddRotationalVelocity, AlignParticlesWithCollisionPlane, AnalyticalCollisionQuery, CalculateLinePlaneInt, Collision, CollisionLinearImpulse, CollisionQuery, CollisionQueryAndResponse, CollisionRest, DebugCollisionEvents, FindTangentialVelocityOnSphere, InitialRotationalVelocity, InitializeNeighborGrid, NiagaraDistanceFieldCollisions, PBD_IntraParticleCollision, PopulateNeighborGrid, RayTrace, SceneDepthTest, SetupRigidBodyDI |
| `Modules/Constraints` | 4 | CalculateLinkConstraint, MaintainA_SetDistanceBetweenPoints, PendulumConstraint, PendulumSetup |
| `Modules/Debug` | 1 | SpriteBasedLine |
| `Modules/Decal` | 1 | Decal_Attributes |
| `Modules/Emitter` | 9 | EmitterBounds, EmitterLifeCycle, EmitterState, SpawnBurst_Instantaneous, SpawnByTrigger, SpawnParticlesFromSimCache, SpawnPerFrame, SpawnPerUnit, SpawnRate |
| `Modules/Events` | 6 | GenerateCollisionEvent, GenerateDeathEvent, GenerateLocationEvent, ReceiveCollisionEvent, ReceiveDeathEvent, ReceiveLocationEvent |
| `Modules/ExportParticleData` | 1 | ExportParticleDataToBlueprint(Rocks 자산 — 9.15.7절) |
| `Modules/Landscape` | 1 | SampleLandscape |
| `Modules/Light` | 1 | Light_Attributes |
| `Modules/Masks` | 1 | ConeMask |
| `Modules/Masks/V2` | 2 | ConeMask, RegionMask |
| `Modules/Math` | 23 | AvoidCone, AvoidDistanceFieldSurfaces_GPU, ConeSphereIntersection, ConstrainVectorToCone, FadeOverTime, FindClosestPointOnLineSegment, FindClosestPointOnTriangle, FindScreenSpaceBoundingBox, Flight_Orientation, MatchVelocity_ViaForce, MinMaxOpWithValidChecks, MoveToNearestDistanceFieldSurface_GPU, PlaceParticlesOnA_Rectangle, PlaceParticlesOnDepthBuffer_GPU, PureRoll_Orientation, RayTraceDistanceField_GPU, ReadDistanceField_GPU, SlerpVector, SolveFloatSpringConstraint, SpherePlaneIntersection, SpherePlaneIntersection_System, TrackDistanceTraveled, WedgeLocation |
| `Modules/Mesh` | 4 | ApplyTraverseSkeletalMeshUpdate, InitializeTraverseSkeletalMesh, PrepareTraverseSkeletalMesh, TraverseSkeletalMesh |
| `Modules/NeighborQuery` | 3 | AddParticleToNeighborQuery, NeighborQuery_SetResolution, NeighborQuery_Visualize |
| `Modules/PostSolvers` | 1 | CalculateAccurateVelocity |
| `Modules/RVT` | 1 | SampleRuntimeVirtualTexture |
| `Modules/Ribbons` | 4 | FN_InitializeRibbonAttributes, RibbonWidth, RibbonWidthScale, ScaleRibbonWidth |
| `Modules/Scalability` | 3 | EmitterScalability, NumInstancesCull, SystemScalability |
| `Modules/Solvers` | 4 | ApplyInitialForces, ApplyRotationVector, SolveForcesAndVelocity, SolveRotationalForcesAndVelocity |
| `Modules/Spawn/Decal` | 1 | InitialDecalOrientation |
| `Modules/Spawn/Initialization` | 2 | InitializeParticle, InitializeRibbon |
| `Modules/Spawn/Initialization/V2` | 1 | InitializeParticle |
| `Modules/Spawn/Location` | 21 | BoxLocation, ConeLocation, CurlNoiseLocation, CylinderLocation, CylinderLocation_System, ENiagaraGridPlacementType, GenerateGridRibbonIDs, GridLocation, RotateAroundPoint, SampleParticlesFromSimCache, SkeletalMeshLocation, SkeletalMeshSkeletonLocation, SkeletalMeshSurfaceLocation, SocketLocation, SpawnParticlesInGrid, Spawn_MS_VertexAnimationTools_MorphTarget_Particles, SphereLocation, SphereLocation_System, StaticMeshLocation, SystemLocation, TorusLocation |
| `Modules/Spawn/Location/V2` | 5 | GridLocation, RotateAroundPoint, ShapeLocation, SkeletalMeshLocation, SphereLocation |
| `Modules/Spawn/MeshInterface` | 5 | Initialize_MeshReproductionSprite, SampleSkeletalMeshSkeleton, SampleSkeletalMeshSurface, SampleStaticMesh, SampleStaticMesh_PositionOnly |
| `Modules/Spawn/MeshInterface/Surface` | 1 | SampleSkeletalMeshSurface |
| `Modules/Spawn/Orientation` | 1 | InitialMeshRotation |
| `Modules/Spawn/Orientation/V2` | 1 | InitialMeshOrientation |
| `Modules/Spawn/Orientation/V3` | 1 | InitialMeshOrientation |
| `Modules/Spawn/Velocity` | 7 | AddVelocity, AddVelocityFromPoint, AddVelocityInCone, LinearForce, PointForce, ScaleVelocity, StaticMeshVelocity |
| `Modules/System` | 3 | CompleteIfUnused, SystemLifeCycle, SystemState |
| `Modules/Update/BlendSpace` | 2 | BlendSpace, BlendSpaceHelper |
| `Modules/Update/Camera` | 5 | CameraOffset, MaintainInCameraParticleScale, ScaleAttributesByCameraDistance, ViewMask, ViewRecycler |
| `Modules/Update/Color` | 4 | Color, ScaleColor, ScaleColorBySpeed, ScaleColorByVelocity |
| `Modules/Update/Decal` | 1 | UpdateDecalOrientation |
| `Modules/Update/Forces` | 18 | AccelerationForce, AerodynamicDrag, CalculateMassByVolume, CurlNoiseForce, Drag, DragForce, ENiagaraMassByVolume, ENiagaraMassCalculationForRendererTypes, ENiagaraMinOrMax, FindKineticAndPotentialEnergy, GravityForce, LimitForce, LineAttractionForce, PointAttractionForce, SpringForce, VectorNoiseForce, VortexForce, WindForce |
| `Modules/Update/Forces/V2` | 2 | CurlNoiseForce, PointAttractionForce |
| `Modules/Update/Lifetime` | 5 | FirstFrame, KillParticles, KillParticlesInVolume, ParticleState, UpdateAge |
| `Modules/Update/Mass` | 5 | CalculateMassAndRotationalInertiaByVolume, CalculateMassByVolume, CalculateSizeAndRotationalInertiaByMass, CalculateSizeByMass, UpdateVelocityOnMassChange |
| `Modules/Update/Material` | 6 | DynamicMatParams, DynamicMatParams1, DynamicMatParams2, DynamicMatParams3, DynamicMaterialParameters, ParticleColorParams |
| `Modules/Update/MeshInterface` | 2 | SampleSkeletalMesh, Update_MeshReproductionSprite |
| `Modules/Update/Neighbor` | 3 | CalculateNeighbors, NeighborBehaviours, SampleNeighbors |
| `Modules/Update/Orientation` | 9 | AlignSpriteToMeshOrientation, GenerateMeshTorque, GenerateTorque, InitialMeshRotationRate, MeshLookAt, MeshRotationForce, MeshRotationRate, OrientMeshToVector, SpriteRotationRate |
| `Modules/Update/Orientation/V2` | 4 | MeshRotationForce, OrientMeshToCamera, OrientMeshToVector, UpdateMeshOrientation |
| `Modules/Update/Orientation/V3` | 1 | UpdateMeshOrientation |
| `Modules/Update/Position` | 6 | ConstrainPositionToPlane, InheritSourceMovement, JitterPosition, OffsetPosition, RecreateCameraProjection, Update_MS_VertexAnimationTools_MorphTargets |
| `Modules/Update/Renderers` | 1 | SetAlternateRendererBindings |
| `Modules/Update/Renderers/Sprite` | 1 | SpriteFacingAndAlignment |
| `Modules/Update/Size` | 8 | MeshSizeScale, ScaleMeshSize, ScaleMeshSizeBySpeed, ScaleSpriteSize, ScaleSpriteSizeBySpeed, SpriteSizeScale, SpriteSizeScaleBySpeed, SpriteSizeScaleByVelocity |
| `Modules/Update/Splines` | 3 | SampleBezierSpline, SampleBezierSplineLocationAndTangent, SampleSpline |
| `Modules/Update/StateChange` | 1 | TimeBasedStateMachine |
| `Modules/Update/SubUV` | 1 | SubUVAnimation |
| `Modules/Update/SubUV/V2` | 1 | SubUVAnimation |
| `Modules/Update/Textures` | 4 | SamplePseudoVolumeTexture, SampleTexture, SubUV_TextureSample, WorldAlignedTextureSample |
| `Modules/Update/Utility` | 17 | ApplyOwnerScaleToAttributes, AsyncGPUTrace, CurlNoise, DebugDraw, DoOnce, EmitterFrameCounter, FrameCounter, IncrementOverTime, InterpolateOverTime, LerpParticleAttributes, PartitionParticles, QueryGBuffer, SampleGBuffer, TemporalLerp_Float, TemporalLerp_Vector, Timeline, VectorNoiseValue |
| `Modules/Update/Velocity` | 4 | AlignVelocityToRandomAxis, InheritVelocity, ScaleVelocity, VortexVelocity |
| `Noise` | 2 | SampleCurlNoiseField, Waveform |
| `ParameterDefinitions` | 7 | CoreParameterDefinitions, CoreParameters, DecalRenderer, LightRenderer, MeshRenderer, RibbonRenderer, SpriteRenderer |
| `Settings` | 3 | BaseReadinessSettings_Burst, BaseReadinessSettings_Looping, DefaultReadinessSettings_Burst |
| `VectorFields` | 12 | ApplyLocalInverseTransform, ApplyLocalTransform, ApplyVectorField, ComposeSystemAndLocalTransform, ConstructBoundingBoxForVectorField, DistributeArrowsForVectorField, GetVectorFieldProperties, SampleVectorField, VectorFieldArrowEmitter, VectorFieldBoundingBoxEmitter, VectorFieldParticleEmitter, VectorFieldVisualizationSystem |
| `VectorFields/Assets` | 12 | TilingCurl16, TilingCurl32, TilingCurl64, VectorFieldTestRandomInwardRotation, VectorFieldTestRepelInwards, VectorFieldTestRepelOutwards, VectorFieldTestRotateClockwise, VectorFieldTestRotateCounterClockwise, VectorFieldTestSpiralCounterClockwiseUpwards, VectorFieldTestX, VectorFieldTestY, VectorFieldTestZ |
