#pragma once

#include "CoreMinimal.h"

class UPhysicalMaterial;
struct FRocksAssetBody;

// 물리 재질 추출이다(UnrealExchange 19.1절).
//
// - settings: UPhysicalMaterial UPROPERTY 덤프(11.5절 — Friction·StaticFriction·두 combine mode와 override 표지·
//   Restitution·Density·Sleep 문턱·RaiseMassToPower·SurfaceType·Strength·DamageModifier·SoftCollision 등이 이름 그대로).
// - data: 빈 객체(blob 없음).
//
// 게임 스레드에서 부른다.
class ROCKSEXPORT_API FRocksPhysicalMaterialExtractor
{
public:
	static void Extract(UPhysicalMaterial& Material, FRocksAssetBody& OutBody);
};
