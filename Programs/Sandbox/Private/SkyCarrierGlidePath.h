#pragma once

#include "SkyCarrierSpline.h"

namespace sandbox {

// 골짜기 활공의 길이와 다섯 컷의 경로다(Docs/Design/SkyCarrierGlide.ko.md "컷"). 자리는 골짜기
// 좌표(m)다: 땅 모서리가 (0, 0)이고 높이 0은 레벨의 기준면이다. 심기
// 스크립트(Sources/Valley/valley_glide.py)가 이 파일의 표를 그대로 읽어 간격을 재고 비행 경로를
// 비운다. 숫자의 모양을 바꾸면 스크립트가 실패로 알린다.
inline constexpr double SkyCarrierGlideBarSeconds = 240.0 / 166.0;
inline constexpr double SkyCarrierGlideBars = 21.0;
inline constexpr double SkyCarrierGlideSeconds = SkyCarrierGlideBars * SkyCarrierGlideBarSeconds;

// 땅 한 변의 길이(m)다.
inline constexpr double SkyCarrierValleyExtent = 8064.0;

// 컷마다 강습기의 조절점이다.
inline constexpr SkyCarrierKnot SkyCarrierGlideCloudPath[] = {
    {840.0, 2960.0, 1440.0},  {1070.0, 2990.0, 1360.0}, {1300.0, 3020.0, 1262.0},
    {1530.0, 3050.0, 1150.0}, {1765.0, 3085.0, 1040.0}, {2005.0, 3120.0, 945.0}};
inline constexpr SkyCarrierKnot SkyCarrierGlideRidgePath[] = {
    {3180.0, 2640.0, 330.0}, {3420.0, 2590.0, 318.0}, {3660.0, 2540.0, 312.0},
    {3900.0, 2500.0, 318.0}, {4135.0, 2490.0, 330.0}, {4370.0, 2520.0, 332.0},
    {4595.0, 2600.0, 318.0}};
inline constexpr SkyCarrierKnot SkyCarrierGlideShorePath[] = {
    {3315.0, 3023.0, 40.0}, {3472.0, 3212.0, 32.0}, {3629.0, 3401.0, 28.5},
    {3786.0, 3590.0, 29.0}, {3943.0, 3779.0, 34.0}, {4100.0, 3960.0, 46.0}};
inline constexpr SkyCarrierKnot SkyCarrierGlideForestPath[] = {
    {3880.0, 3890.0, 84.0}, {4060.0, 4070.0, 80.0}, {4255.0, 4230.0, 80.0},
    {4475.0, 4355.0, 84.0}, {4715.0, 4425.0, 92.0}, {4960.0, 4450.0, 104.0}};
inline constexpr SkyCarrierKnot SkyCarrierGlideClimbPath[] = {
    {5030.0, 4080.0, 455.0}, {5260.0, 4040.0, 490.0}, {5490.0, 4000.0, 575.0},
    {5705.0, 3955.0, 720.0}, {5895.0, 3905.0, 905.0}, {6070.0, 3850.0, 1110.0},
    {6235.0, 3790.0, 1330.0}};

// 카메라의 조절점이다. 물가 컷은 골짜기 좌표이고 나머지는 강습기에서 본 (앞, 오른쪽, 위) m다.
inline constexpr SkyCarrierKnot SkyCarrierGlideCloudCamera[] = {
    {-30.0, -9.0, 7.0}, {-31.0, -8.0, 7.5}, {-33.0, -5.0, 8.0},
    {-35.0, 0.0, 8.5},  {-37.0, 6.0, 9.0},  {-38.0, 12.0, 9.5}};
inline constexpr SkyCarrierKnot SkyCarrierGlideRidgeCamera[] = {
    {-22.0, 26.0, -1.0}, {-17.0, 29.0, 0.0}, {-10.0, 31.0, 1.5}, {-1.0, 32.0, 3.0},
    {9.0, 31.0, 4.0},    {19.0, 28.0, 4.5},  {27.0, 23.0, 4.5}};
inline constexpr SkyCarrierKnot SkyCarrierGlideShoreCamera[] = {
    {3577.0, 3472.0, 16.5}, {3577.0, 3472.0, 16.5}, {3577.0, 3472.0, 16.5},
    {3577.0, 3472.0, 16.5}, {3577.0, 3472.0, 16.5}, {3577.0, 3472.0, 16.5}};
inline constexpr SkyCarrierKnot SkyCarrierGlideForestCamera[] = {
    {-34.0, -26.0, 50.0}, {-32.0, -20.0, 52.0}, {-30.0, -12.0, 54.0},
    {-28.0, -3.0, 56.0},  {-26.0, 6.0, 57.0},   {-24.0, 14.0, 57.0}};
inline constexpr SkyCarrierKnot SkyCarrierGlideClimbCamera[] = {
    {33.0, 10.0, 9.0}, {33.0, 8.0, 8.0},  {33.0, 5.0, 6.5}, {33.0, 2.0, 5.0},
    {33.0, -1.0, 4.0}, {33.0, -4.0, 3.5}, {33.0, -6.0, 3.0}};

// 카메라가 보는 점이다: 강습기에서 본 (앞, 오른쪽, 위) m다. 화면 안에서 풍경의 자리를 정한다.
inline constexpr SkyCarrierKnot SkyCarrierGlideAims[] = {
    {60.0, 2.0, -8.0}, {6.0, -8.0, 0.0}, {2.0, 0.0, 6.0}, {13.0, 2.0, -6.0}, {-16.0, 0.0, -1.0}};
// 컷이 시작하는 마디와 화각(도)이다.
inline constexpr double SkyCarrierGlideCutBars[] = {0.0, 4.0, 9.0, 12.0, 16.0};
inline constexpr double SkyCarrierGlideFieldsOfView[] = {74.0, 62.0, 58.0, 64.0, 70.0};

} // namespace sandbox
