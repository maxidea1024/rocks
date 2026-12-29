## 2. 범위

| 받는 것 | UE 클래스 |
|---|---|
| 텍스처 | `UTexture2D`·`UTextureCube`·`UTexture2DArray`·`UTextureCubeArray`·`UVolumeTexture` |
| 정적 메시 | `UStaticMesh` |
| 스켈레톤·스킨 메시 | `USkeleton`·`USkeletalMesh`·`USkeletalMeshLODSettings`(개정 94 — 27장) |
| 애니메이션 | `UAnimSequence`·`UAnimMontage`(개정 67 — 21장), `UBlendSpace`·`UBlendSpace1D`·`UAimOffsetBlendSpace`·`UAimOffsetBlendSpace1D`(개정 77 — 23장) |
| 머티리얼 | `UMaterial`·`UMaterialInstanceConstant`·`UMaterialFunction`·`UMaterialFunctionInstance`·`UMaterialParameterCollection` |
| 물리 재질(개정 41 — 19장) | `UPhysicalMaterial`·`UPhysicalMaterialMask`(개정 97 — 19.4절) |
| 물리 에셋(개정 80 — 22장) | `UPhysicsAsset` |
| 커브(개정 67 — 21.3절) | `UCurveFloat` |
| 지형 grass 종류(개정 87 — 24장) | `ULandscapeGrassType` |
| IK rig(개정 91 — 25장) | `UIKRigDefinition` |
| 포즈 리타깃(개정 92 — 26장) | `UIKRetargeter` |
| Control Rig(개정 101 — 28장) | `UControlRigBlueprint`, `UControlRigRuntimeAsset` |

범위 밖(추출 시 `UnsupportedAsset` 진단): 레벨·액터·블루프린트, composite·pose asset, 렌더 타깃·미디어·IES·runtime virtual texture, Niagara, landscape 액터와 layer info, 사운드. Rocks에서 UE로 되돌리는 방향은 없다.
