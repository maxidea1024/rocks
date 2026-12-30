// LUT 셰이더 상수 텍스처의 칸 번호다(Docs/Design/Renderer 51.8.4절 PP5a). C++ Renderer/Private/PostColorValues.h와
// 같은 값이다. 텍스처는 높이 1의 RGBA32Float이다.
#pragma once

// CombineLutCompute다. film: (기울기, toe, shoulder, 검은 끝).
static const int ColorLutFilm = 0;
// (흰 끝, 파랑 보정, 색역 확장, 톤 곡선의 정도)다.
static const int ColorLutFilmMore = 1;
// 흰색 균형 행렬의 세 줄이다. 셋째 줄 w는 켬(0·1)이다.
static const int ColorLutWhiteBalance = 2;
// 구간마다 다섯 칸(채도, 대비, 1 ÷ gamma, gain, offset)이고 어두운·중간·밝은 차례다.
static const int ColorLutGrades = 5;
static const int ColorLutGradeStride = 5;
// (1 ÷ 어두운 구간의 끝, 밝은 구간의 시작, 1 ÷ 밝은 구간의 폭, 켬)이다.
static const int ColorLutGradeRange = 20;
// 표시 색 이차식의 (a, b, c)다.
static const int ColorLutPolynomial = 21;
// fade의 배율 rgb와 덮는 색 rgba다.
static const int ColorLutFadeScale = 22;
static const int ColorLutFadeOverlay = 23;
// LUT 텍스처 넷의 가중, (원래 색의 가중, SDR 신호의 곡선, ACES LUT의 한 변), LUT 텍스처 넷의 높이다. 곡선은 0 sRGB,
// 1 BT.1886, 2 Rec.709, 3 gamma다.
static const int ColorLutWeights = 24;
static const int ColorLutOptions = 25;
static const int ColorLutHeights = 26;
// (출력의 종류, 2.2 ÷ 표시 gamma, 1 ÷ 부호화 gamma, 0)이다.
static const int ColorLutOutput = 27;
// 선형 sRGB → SDR 출력 색역 행렬의 세 줄이다.
static const int ColorLutOutputMatrix = 28;

// ColorLutOutput.x다. 뒤의 셋은 LUT 값이 PQ 신호(nit)다. HDR는 화면의 Rec.2020이고 나머지 둘은 선형 sRGB다.
static const int ColorOutputSdr = 0;
static const int ColorOutputHdr = 1;
static const int ColorOutputToneCurve = 2;
static const int ColorOutputGraded = 3;

// 100 nit의 PQ 신호다.
static const float AcesPqReference = 0.5080784215;

// AcesOutputLut2Compute다. AP1 → 원추 행렬의 세 줄이고 w는 (AP1 상한, 장면 배율, 0)이다.
static const int Aces2ApToCone = 0;
// 원추 → limiting 행렬과 limiting → 출력 행렬이다.
static const int Aces2ConeToLimit = 3;
static const int Aces2LimitToOutput = 6;
// 화면 하나의 다섯 칸이다: Color/AcesOutputTransform2.rsh Aces2Display의 lightness·tone·hull·chroma와 (입력 무채색
// 응답, limiting 무채색 응답, RGB 상한, 톤 곡선을 되돌릴 수 있는 휘도의 상한)이다.
static const int Aces2MainDisplay = 9;
// SDR 색을 되돌리는 100 nit sRGB 화면이다: limiting → 원추, 원추 → AP1, 화면의 다섯 칸이다.
static const int Aces2SdrLimitToCone = 14;
static const int Aces2SdrConeToAP1 = 17;
static const int Aces2SdrDisplay = 20;

// AcesOutputLut1Compute다. Color/AcesOutputTransform1.rsh Aces1Parameters의 ends·middle·low·high와
// (last, 장면 배율, 0)이다.
static const int Aces1Ends = 0;
static const int Aces1Middle = 1;
static const int Aces1Low = 2;
static const int Aces1High = 3;
static const int Aces1Last = 4;
// AP1 → 출력 색역 행렬의 세 줄이다.
static const int Aces1ToOutput = 5;
