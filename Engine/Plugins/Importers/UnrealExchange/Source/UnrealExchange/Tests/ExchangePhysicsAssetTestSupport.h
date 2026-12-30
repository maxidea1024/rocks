#pragma once

#include "ExchangeMeshTestSupport.h"

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 교환 물리 에셋 시험이 함께 쓰는 덤프다(Docs/Design/UnrealExchange 22.4절). 변환 시험은 문서 경로
// 편집(JsonEdit)으로 칸을 바꿔 읽고, 명령 시험은 묶음 파일로 써서 임포트한다.
namespace rocks::exchange_test {

// 덤프의 두 재질 칸이 가리키는 물리 재질이다.
inline constexpr StringView PhysicsAssetDumpMaterial = "/Game/P/PM.PM";

// body 둘·constraint 하나짜리 덤프다(하위 객체는 추출기와 같은 `{subobject, class, properties}`,
// 시험이 보는 칸만 — 없는 칸은 기본값이다).
inline constexpr StringView PhysicsAssetDump =
    R"({"settings": {"SkeletalBodySetups": [)"
    R"({"subobject": "PA.B0", "class": "/Script/Engine.SkeletalBodySetup", "properties": {)"
    R"("BoneName": "Root", "PhysicsType": "PhysType_Kinematic",)"
    R"( "CollisionReponse": "BodyCollision_Disabled", "bConsiderForBounds": false,)"
    R"( "bSkipScaleFromAnimation": true, "PhysMaterial": {"objectPath": "/Game/P/PM.PM"},)"
    R"( "AggGeom": {"SphereElems": [{"Radius": 5, "Name": "Ball"}],)"
    R"( "SphylElems": [{"Radius": 3, "Length": 10}],)"
    R"( "ConvexElems": [{"VertexData": [{"X": 0, "Y": 0, "Z": 0}, {"X": 1, "Y": 0, "Z": 0},)"
    R"( {"X": 0, "Y": 1, "Z": 0}, {"X": 0, "Y": 0, "Z": 1}],)"
    R"( "IndexData": [0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3]}]},)"
    R"( "DefaultInstance": {"PositionSolverIterationCount": 12, "DOFMode": "SixDOF",)"
    R"( "bUseCCD": true, "bLockXTranslation": true, "MassInKgOverride": 25, "bOverrideMass": true,)"
    R"( "LinearDamping": 0.25, "COMNudge": {"X": 1, "Y": 2, "Z": 3}, "bEnableGravity": false,)"
    R"( "bGyroscopicTorqueEnabled": true, "CustomDOFPlaneNormal": {"X": 0, "Y": 0, "Z": 1},)"
    R"( "WalkableSlopeOverride": {"WalkableSlopeBehavior": "WalkableSlope_Increase",)"
    R"( "WalkableSlopeAngle": 30}, "ObjectType": "ECC_PhysicsBody",)"
    R"( "CollisionEnabled": "PhysicsOnly", "CollisionResponses": {"ResponseArray":)"
    R"( [{"Channel": "Pawn", "Response": "ECR_Ignore"}]},)"
    R"( "PhysMaterialOverride": {"objectPath": "/Game/P/PM.PM"}},)"
    R"( "PhysicalAnimationData": [{"ProfileName": "Follow", "PhysicalAnimationData":)"
    R"( {"BodyName": "None", "bIsLocalSimulation": false, "OrientationStrength": 100,)"
    R"( "MaxAngularForce": 50}}]}},)"
    R"( {"subobject": "PA.B1", "class": "/Script/Engine.SkeletalBodySetup", "properties": {)"
    R"("BoneName": "Tip", "AggGeom": {"BoxElems": [{"X": 2, "Y": 4, "Z": 6}]}}}],)"
    R"( "ConstraintSetup": [{"subobject": "PA.C0",)"
    R"( "class": "/Script/Engine.PhysicsConstraintTemplate", "properties": {)"
    R"("DefaultInstance": {"JointName": "Tip", "ConstraintBone1": "Tip",)"
    R"( "ConstraintBone2": "Root", "Pos1": {"X": 1, "Y": 2, "Z": 3},)"
    R"( "PriAxis1": {"X": 0, "Y": 2, "Z": 0}, "SecAxis1": {"X": -1, "Y": 0.001, "Z": 0},)"
    R"( "Pos2": {"X": 0, "Y": 0, "Z": 100}, "PriAxis2": {"X": 1, "Y": 0, "Z": 0},)"
    R"( "SecAxis2": {"X": 0, "Y": 1, "Z": 0}, "bScaleLinearLimits": false},)"
    R"( "ProfileHandles": [{"ProfileName": "Loose", "ProfileProperties":)"
    R"( {"ConeLimit": {"Swing1Motion": "ACM_Free"}}}]}}],)"
    R"( "bNotForDedicatedServer": true, "SolverIterations": {"SolverIterations": 9},)"
    R"( "PreviewSkeletalMesh": {"objectPath": "/Game/P/SK.SK"}},)"
    R"( "data": {"collisionDisabledPairs": [[0, 1]], "constraintDefaults": [)"
    R"({"LinearLimit": {"XMotion": "LCM_Limited", "YMotion": "LCM_Free", "Limit": 4,)"
    R"( "bSoftConstraint": true, "Stiffness": 7, "Damping": 8, "Restitution": 0.5,)"
    R"( "ContactDistance": 5},)"
    R"( "ConeLimit": {"Swing1Motion": "ACM_Limited", "Swing2Motion": "ACM_Locked",)"
    R"( "Swing1LimitDegrees": 30, "Swing2LimitDegrees": 20, "bSoftConstraint": false},)"
    R"( "TwistLimit": {"TwistMotion": "ACM_Limited", "TwistLimitDegrees": 15},)"
    R"( "LinearDrive": {"PositionTarget": {"X": 1, "Y": 0, "Z": 0},)"
    R"( "VelocityTarget": {"X": 0, "Y": 2, "Z": 0}, "XDrive": {"Stiffness": 10, "Damping": 11,)"
    R"( "MaxForce": 12, "bEnablePositionDrive": true, "bEnableVelocityDrive": true},)"
    R"( "bAccelerationMode": false},)"
    R"( "AngularDrive": {"SlerpDrive": {"Stiffness": 20, "bEnablePositionDrive": true},)"
    R"( "OrientationTarget": {"Pitch": 0, "Yaw": 90, "Roll": 0},)"
    R"( "AngularVelocityTarget": {"X": 0.5, "Y": 0, "Z": 0},)"
    R"( "AngularDriveMode": "TwistAndSwing", "bAccelerationMode": false},)"
    R"( "bDisableCollision": true, "bLinearBreakable": true, "LinearBreakThreshold": 300,)"
    R"( "bAngularBreakable": true, "AngularBreakThreshold": 750, "bEnableProjection": true}]}})";

// PhysicsAssetDump에 edits를 더한 에셋 문서(objectPath `/Game/P/PA.PA`)를 out에 쓴다.
inline bool MakePhysicsAssetDocument(Allocator& allocator, Span<const JsonEdit> edits,
                                     StringBuilderBase& out) noexcept {
    JsonDocument base(allocator);
    StringBuilder<> text(allocator);
    if (!base.Parse(PhysicsAssetDump).Succeeded() || !ToText(base.Root(), edits, allocator, text)) {
        return false;
    }

    // 덤프의 여는 중괄호를 공통 머리로 바꾼다.
    const StringView body = text.View().SliceBytes(1, text.View().ByteCount() - 1);
    return static_cast<bool>(out.TryAppendFormat(
        R"({{"objectPath": "/Game/P/PA.PA", "class": "PhysicsAsset", )"
        R"("ueClass": "/Script/Engine.PhysicsAsset", "dependencies": [{{"objectPath": "{}", )"
        R"("class": "PhysicalMaterial", "kind": "hard"}}], "diagnostics": [], {})",
        PhysicsAssetDumpMaterial, body));
}

} // namespace rocks::exchange_test
