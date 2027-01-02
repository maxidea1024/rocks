// 광선이 맞은 자리에서 머티리얼을 평가하는 CS와 Polyte의 삼각형을 그리는 CS(Polyte 13.7절)가 텍스처의 기울기를 이웃 자리 둘에서 구하게 한다(MaterialSystem 7.9절).
// 머티리얼 원문보다 먼저 include한다. 머티리얼을 평가하기 전에 MaterialNeighborX와 MaterialNeighborY를 채워야 한다.
#pragma once

#define MATERIAL_ANALYTIC_DERIVATIVES 1
// 이웃에서 기울기를 구하지 않는 샘플(Custom 노드)은 mip 0이다.
#define MATERIAL_FORCE_TEXTURE_MIP 1
// CS에는 화면 미분이 없다. Custom 노드가 직접 부른 것은 0이다.
#define ddx(value) ((value) * 0.0)
#define ddy(value) ((value) * 0.0)
#define ddx_coarse(value) ((value) * 0.0)
#define ddy_coarse(value) ((value) * 0.0)
#define ddx_fine(value) ((value) * 0.0)
#define ddy_fine(value) ((value) * 0.0)
#define fwidth(value) ((value) * 0.0)
