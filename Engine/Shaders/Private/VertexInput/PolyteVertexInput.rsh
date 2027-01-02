// Polyte 정점 입력 타입의 소스다(Docs/Design/Polyte 6.2.3절, UE NaniteVertexFactory.ush). 정점 버퍼가 없다. 정점
// 단계는 셰이딩 bin의 타일 사각형을 내고, 픽셀 단계가 visibility buffer의 삼각형을 page에서 풀어 정적 메시의 정점
// 함수로 계산한 뒤 보간한다. 그래서 정적 메시의 정점 입력과 같은 식을 쓴다. 단계의 입출력과 진입 함수는
// BasePass/MeshPassPolyte.rsh에 있다. pass가 MESH_PASS_POLYTE_RASTER를 정의하면 타일 대신 삼각형을 그리고(5.7절),
// 그때 단계의 입출력은 BasePass/PolyteMaterialRasterPass.rsf의 것이다.
//
// 같은 삼각형 위의 오른쪽·아래 픽셀도 함께 계산하므로 텍스처의 기울기는 생성 소스가 구한다(MaterialSystem 7.9절).
#if defined(VERTEX_INPUT_DECLARE_SUPPLY)
#define MATERIAL_SUPPLY_INSTANCE_GROUP 1
#if !defined(MESH_PASS_POLYTE_RASTER)
#define MATERIAL_ANALYTIC_DERIVATIVES 1
#define MESH_PASS_POLYTE 1
#elif !defined(MATERIAL_ANALYTIC_DERIVATIVES)
// 정점 단계가 변위를 평가한다(Docs/Design/Polyte 9.2절). 모든 함수의 기울기를 스스로 구하는 pass(compute)는 그대로 둔다.
#define MATERIAL_DISPLACEMENT_DERIVATIVES 1
#endif
#else
#pragma once

#if !VERTEX_INPUT_MATERIAL_PASS
#error "the Polyte vertex input only supports material passes"
#endif

#define STATIC_MESH_POLYTE 1
#include "/Engine/Private/VertexInput/StaticMeshVertexInput.rsh"
#endif
