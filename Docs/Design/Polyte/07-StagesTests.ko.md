# 7. 단계, 시험, 결정

## 7.1 단계

| 단계 | 내용 | 전제 |
|---|---|---|
| PY1 | `MeshOptimizer`·`MeshReduction`. 축소 LOD(`MeshReductionSettings`)와 정점 cache·fetch 순서도 이 어댑터로 채운다 | — |
| PY2 | cluster와 계층(2.3–2.5절), CPU 절단면 고르기 | PY1 |
| PY3 | 인코딩·page·계층 노드·대체 메시·너겟·쿠킹 연결, 프로필 켬·끔(엔진 기본은 끔) | PY2 |
| PY4 | `RendererPolyte`·`PolytePageStreaming`·`PolyteGpu`: 버퍼, 루트 page, 메시 등록·해제, 모든 page 읽기. GPU Scene의 인스턴스 판정(1.3절의 메시·머티리얼 조건) | PY3 |
| PY5 | 인스턴스·계층·cluster culling, 두 단계 HZB, 통계 readback | PY4 |
| PY6 | (PYR1 먼저) 1.3절의 view 조건과 CPU 그리기 목록에서 빼기, 소프트웨어·하드웨어 래스터(고정 기능), visibility buffer, 깊이·velocity 내보내기, 시각화 Triangles·Clusters·Raster Mode | PY5 |
| PY6a | page 읽기 셰이더, visibility buffer, `PolyteRasterGpu`, CPU 참조와 Sandbox 대조 | PYR1 |
| PY6b | 섹션 상태 표, `RendererGpu` 연결: view마다 후보 나누기, Main과 Post 순서, 깊이와 velocity 내보내기 | PY6a |
| PY6c | 시각화 셋(6.5절) | PY6b |
| PY7 | 머티리얼 셰이딩(6.2절), Layered | PY6 |
| PY7a | 생성 원문의 기울기(PYR3, MaterialSystem 7.9절) | — |
| PY7b | 셰이딩 bin 표, 머티리얼 깊이, 타일 목록, 스텐실 | PY6 |
| PY7c | `Polyte` 정점 입력, 쿠킹 usage, `BasePass.Polyte`, 자가 검사 장면 PY | PY7a, PY7b |
| PY8 | 머티리얼 래스터(5.7절): Masked, pixel depth offset, WPO. 머티리얼 velocity와 motion vector offset(6.1.2절) | PY7 |
| PY8a | 섹션 상태 bit, cluster를 bin으로 나누기, 머티리얼 래스터 셰이더와 pass | PY7 |
| PY8b | 타일로 그리는 머티리얼 velocity와 motion vector offset, 타일 목록 한 번만 만들기, 장면 PY 넓히기 | PY8a |
| PY9 | 그림자, custom depth, 선택·집기, 카드 캡처. 끝나면 Windows 프로필의 `polyte`를 켠다(PYD25) | PY8 |
| PY9a | 깊이만 그리는 view의 목록, 그림자(5.8절) | PY8 |
| PY9b | custom depth, 선택과 집기 | PY9a |
| PY9c | Radia 카드 캡처 | PY9a |
| PY9d | Windows 프로필 켜기, 인스턴스 메시의 자리 정하기(PYD42) | PY9a–c |
| PY10 | page 스트리밍, 나머지 시각화와 통계, 에디터 보기 메뉴 | PY9 |
| PY10a | page 스트리밍(4.2–4.5절): 요청 판, 내리기, 화질 배율 | PY9 |
| PY10b | 나머지 시각화(6.5절)와 통계 | PY10a |
| PY10c | 에디터 보기 메뉴의 시각화: 거리장, Radia, Polyte(6.5.4절). 품질 묶음은 두지 않는다(PYD48) | PY10b |
| PY11 | 스킨 메시([8장](08-Skinned.ko.md)) | PY10 |
| PY11a | 빌드와 인코딩: 본 영향, 본 목록, 배치 버전 2, CPU 읽기(8.2–8.3절) | PY10 |
| PY11b | 쿠킹: `MeshPolyte`, 스킨 메시의 너겟, 머티리얼 usage(8.4절) | PY11a |
| PY11c | 렌더러: skin 레코드의 자리, culling, 모든 정점 읽기, velocity, 그림자(8.5–8.8절) | PY11b |
| PY11d | 장면 PY의 스킨 그림(8.9절) | PY11c |
| PY12 | 변위 tessellation([9장](09-Displacement.ko.md)). PY12a–f는 9.10절 | PY11 |
| PY12g | 화면 크기로 고르는 LOD가 Polyte로 그리는 스킨 메시를 LOD 0에 둔다(8.1절, PYD57) | PY11c, EngineRuntime 30.9절 ML3 |
| PY13 | spline 메시 | 따로 설계 |
| PY14 | voxel | 따로 설계 |
| PY15 | assembly | 따로 설계 |
| PY16 | 반투명 | 따로 설계 |

PY4–PY9는 모든 page를 상주시킨다. 그래서 스트리밍 없이도 화면을 검증할 수 있다. PY10a부터는 화면이 요청한 page만 올리고, 앞 단계의 화면 시험은 `load_all_pages`로 돈다. 빌드와 화면 시험은 PY1–PY3, PY4–PY7, PY8–PY10 세 묶음으로 한다.

## 7.2 시험

**빌드(PY1–PY3, CPU).**

- 축소: 잠근 정점이 bit까지 같다. 목표 이하로 줄고 오차가 단조 증가한다. 평면은 거의 0인 오차로 삼각형 둘까지 준다. UV seam과 머티리얼 경계가 남는다.
- 계층 불변식: 모든 부모 오차 ≥ 자식 오차, 부모 LOD 구가 자식 LOD 구를 포함, cluster 상한, 같은 묶음 부모의 구·오차가 같음.
- **틈 없음**: 구·토러스·열린 천·다중 머티리얼 상자·들쭉날쭉한 지형에서, 허용 오차를 여러 값으로 바꾸고 view 위치도 바꿔 고른 절단면을 모은다. 닫힌 메시는 모든 모서리가 정확히 두 삼각형에 속해야 한다. 인코딩을 왕복한 위치로도 같다.
- 절단면마다 원본과의 Hausdorff 거리가 cluster가 적은 오차의 두 배 이하다.
- 결정성: 스레드 수 1과 8의 결과 byte가 같다. 입력 삼각형이 0개, 1개, 퇴화만 있는 메시, NaN 위치, 머티리얼 65개는 정해진 진단을 낸다.
- 인코딩 왕복, page 종속이 위에서 아래로만 이어짐, 손상 byte 거부(`CorruptData`).

**GPU(PY4 이후).** CPU 참조 구현(같은 `PolyteLayout.h` 디코더, 부동소수 식)과 비교한다.

- 고른 cluster 집합이 CPU 참조(`Renderer/PolyteCullReference.h`, 배정밀도)와 같다. 비교하는 두 값이 거의 같아 반올림으로 갈릴 수 있는 cluster는 참조가 "모름"으로 돌려주고, 그것은 골라도 고르지 않아도 맞다. 참조 자체는 CPU 시험에서 여러 거리의 절단면이 틈 없이 닫히는지로 확인한다.
- Sandbox `RunPolyteCullChecks`(PY5): 구를 그 자리에서 빌드해 올리고 원근과 직교 view를 본다. page가 올라오는 프레임마다 같고, 이전 HZB가 모두 가려도 Post까지 하면 가림이 없을 때와 같다. 두 HZB가 같으면 그 깊이로 본 참조와 같다. 같은 cluster를 두 번 고르지 않는다. 목록을 8칸으로 줄여도 몇 프레임 뒤 다시 같아진다.
- Sandbox `RunPolyteRasterChecks`(PY6a): 원근에서 섞음, 소프트웨어만, 하드웨어만, Main이 모두 가린 프레임과 직교 둘을 그려 CPU 참조와 구멍을 본다. 거울로 뒤집은 것, 눌린 것, 가까운 평면에 잘린 양면, 숨긴 섹션이 들어 있다. 단위 시험 `PolyteRasterReference_*`는 참조 자신이 틀린 픽셀을 찾는지 본다.
- 소프트웨어만, 하드웨어만, 섞은 래스터가 CPU 참조(`Renderer/PolyteRasterReference.h`, 배정밀도)와 맞는다. 맞음의 뜻은 둘이다. (1) GPU 픽셀이 가리키는 삼각형은 1/128 픽셀 넓힌 모양으로 그 픽셀 중심을 덮고, 깊이가 그 삼각형 평면의 값과 정해진 오차 안이다. (2) 1/128 픽셀 좁힌 모양으로 픽셀 중심을 덮는 어떤 삼각형도 GPU 깊이보다 오차 넘게 앞에 있지 않다. 반올림이 갈리는 가장자리 픽셀을 빼지 않고도 틀린 픽셀을 모두 잡는다.
- 닫힌 구를 그린 영상에 구멍(빈 픽셀이 실루엣 안에 있음)이 없다. 세 방식 모두 본다.
- 자가 검사 장면 PY: 같은 장면을 보통 메시와 Polyte로 그려 비교한다. 불투명 표면의 GBuffer(PY7)와, Masked, WPO, pixel depth offset, 움직이는 인스턴스의 GBuffer와 velocity(PY8)를 본다. 섹션 숨김과 가까운 평면은 `RunPolyteRasterChecks`가 이미 본다.
- 두 단계 culling: 벽이 갑자기 사라지는 프레임에 뒤 물체가 바로 보인다.
- 스트리밍의 상태(CPU, PY10a): `PolyteRequests_*`는 요청한 page와 종속 page만 읽는지, 급한 것부터 읽는지, 오래된 것부터 내리는지, 아무 요청이나 이어져도 모든 절단면이 틈 없이 닫히는지, 지금 요청한 page를 내리지 않는지를 본다. 자리 줄이기, 루트 page에 자리 내주기, 읽기 실패, 번호 다시 쓰기도 본다. `PolyteCullReference_RequestsWhatTheViewNeeds`는 요청만으로 올린 표가 모두 올린 표와 같은 cluster를 고르는지 본다.
- 스트리밍의 셰이더(PY10a): `RunPolyteCullChecks`의 두 번째 판은 셰이더가 요청한 page만 올린다. 프레임마다 고른 cluster가 CPU 참조와 같고, 요청한 page 수가 참조의 폭 안이다. 자리를 page 2개로 줄이면 page가 내려가고 화질 배율이 낮아지며 그동안에도 참조와 같다. 장면 PY의 마지막 판은 같은 길을 렌더러 전체로 돌려 보통 메시와 견준다.
- 섹션 상태 표(CPU, PY6b): 머티리얼을 바꾸거나 인스턴스를 지우고 다시 만들 때 줄의 값과 자리, 올릴 구간, 넘침. view 후보: Polyte 행은 보통 메시 pass와 가림 후보에 없고 그림자 항목은 남는다.
- Sandbox `RunPolyteExportChecks`(PY6b): 렌더러가 쓰는 `PolyteViewGpu`를 장면 깊이보다 작은 view 사각형에 돌린다. 내보낸 깊이가 visibility buffer와 픽셀마다 bit까지 같고 사각형 밖은 비어 있다. velocity는 깊이에서 되살린 자리를 이전 변환과 이전 카메라로 옮긴 CPU 값과 맞고, 쓰지 않는 인스턴스에는 표지가 남는다. Main과 Post 사이에 더 가까운 깊이가 들어오면 그 뒤의 픽셀은 깊이도 velocity도 바꾸지 않는다.
- 같은 시험의 시각화(PY6c): 그린 화면에 세 종류를 칠한다. 같은 cluster나 삼각형의 픽셀은 색상이 같고 이웃한 것끼리는 대부분 다르다. Raster Mode는 목록의 하드웨어 bit와 맞고, 음영은 구의 법선과 평균 0.05 안에서 맞는다. 가려진 픽셀과 빈 픽셀은 원래 색의 1/4이다.
- 시각화의 나머지와 통계(PY10b): 같은 시험이 종류마다 칠한다. cluster 하나는 늘 한 색이고, Mask와 Raster Bins는 정해진 색이다. Overview의 칸은 그 종류의 그림을 줄인 것과 픽셀마다 같다. Overdraw는 덮인 픽셀에 모두 값이 있다. Fallback은 벽 깊이에 놓은 상자의 픽셀이 CPU로 구한 자리와 맞는다. `PolyteFallback_*`는 1.3절의 조건을 하나씩 깨며 이유를 보고, 이유가 없을 때만 Polyte로 그리는지 본다. `PolyteCullCounters_*`와 `RunPolyteCullChecks`는 삼각형 카운터가 보이는 목록의 합과 같은지 본다.
- 보기 메뉴(CPU, PY10c): `EditorViewport_Visualization*`은 렌더러의 종류가 메뉴에 한 번씩 있는지, `ViewDesc`의 한 칸만 차는지 본다. `EditorViewport_ViewVisualization`은 보기 모드와 서로 끄는 규칙과 원근·직교가 따로 기억하는 것을 본다. 메뉴의 모양은 묶음 끝에 Strata 화면으로 본다.
- 생성 원문의 기울기(PY7a): 텍스처 좌표의 식마다 golden 원문과, 같은 머티리얼을 두 방식으로 컴파일해 본다. GPU probe는 큰 삼각형 하나에서 하드웨어 미분과 생성한 기울기가 같은지 본다.
- 머티리얼 래스터(PY8a): Sandbox `RunPolyteMaterialClusterChecks`는 섹션이 둘인 구에서 bin마다 목록에 든 cluster의 집합이 CPU로 센 것과 같은지 본다. 두 섹션이 bin 하나를 쓰는 cluster는 한 번만 들고, Main과 Post가 나눠 고른 프레임은 단계마다 자기 것만 든다. 목록이 짧으면 들어간 만큼만 그리고 필요한 수가 카운터에 남는다. 용량이 그 수로 자라는 것은 단위 시험 `PolyteCullCounters_*`가 본다. `RunPolyteRasterChecks`에는 고정 래스터가 건너뛰는 머티리얼 래스터 섹션이 들어 있다. 픽셀의 그림은 PY8b의 장면 PY가 본다.
- 머티리얼 velocity(PY8b): 장면 PY의 움직이는 판이 velocity(이동, 깊이 비, 화소 표시)를 보통 메시와 픽셀마다 견준다. 왼쪽 구는 변환이 움직이고 위 반구는 Masked, 아래 반구는 motion vector offset과 temporal 반응성이다. 오른쪽 구는 서 있고 위 반구만 WPO(시간)와 pixel depth offset으로 움직이며 아래 반구는 `M_PolyteAttributes`다. GBuffer 저장은 prepass가 있을 때와 없을 때를 모두 봐서 타일을 만드는 두 자리를 지난다. 움직임은 8프레임마다 되풀이해 page가 다 올라오는 프레임이 달라도 같은 자리를 견준다. 멈춘 판에서는 velocity 전체에 표지가 남는다. 첫 프레임은 이전 프레임이 없는 view라 velocity pass 없이 지난다.
- 어느 pass를 컴파일하는지(CPU, PY8): 머티리얼의 WPO, pixel depth offset, Masked, 반응성, offset마다 머티리얼 래스터와 velocity의 `Polyte` 판이 있어야 할 때만 있는지 보고, 묶음에 하나가 빠지면 대체 메시로 가는지 본다.
- 그림자(PY9a): CPU 시험은 시전 물체를 나누는 규칙(그림자만 드리우는 물체, 묶음의 view 조건, 정적 몫과 움직임 몫), 뒤집은 투영, page가 올라올 때 달라지는 서명을 본다. 목록은 `RunPolyteMaterialClusterChecks`에 view가 둘인 경우를 더해 (view, 칸)마다 CPU로 센 집합과 견준다. 장면 PY에는 그림자 있는 방향광과 spot, point를 하나씩 켠 판을 더해 벽에 드리운 그림자를 보통 메시와 견준다. 캐시를 켜고 한 프레임 더 그린 것도 같아야 한다.
- custom depth와 선택(PY9b): CPU 시험은 행을 나누는 규칙(custom depth를 켠 것만, 스텐실 키마다 view, 선택의 양면 플래그, 숨긴 행, 보통 메시로 남는 행)을 본다. 장면 PY에는 custom depth·스텐실, 집기 값, 선택 코드를 보통 메시와 픽셀마다 견주는 판을 더한다. 어느 pass를 컴파일하는지의 시험에도 네 타입을 더한다.
- Radia 카드 캡처(PY9c): CPU 시험은 찍을 행을 나누는 규칙(Polyte 행은 묶음이 없고 bin 목록이 있음, view 조건, 준비되지 않은 행)과 카드 카메라의 culling view를 본다. `RunPolyteMaterialClusterChecks`에 `PolyteListEveryBin`을 켠 경우를 더한다. 장면 PY에는 두 구의 카드를 찍어 atlas 넷을 보통 메시와 texel마다 견주는 판을 더한다.
- 셰이딩 bin(CPU, PY7b): 같은 키는 같은 번호, 섹션이 없어지면 번호를 다시 씀, 플래그만 바뀐 행도 다시 올림, 넘침. Sandbox `RunPolyteShadingChecks`: 타일 목록에 적힌 (타일, bin)의 집합이 머티리얼 깊이를 CPU로 센 것과 정확히 같고 겹친 것이 없다. 스텐실은 받는 bin의 보이는 픽셀에만 선다.
- 자가 검사 장면 PY {76}(PY7c): 구 둘을 보통 메시와 Polyte로 그려 GBuffer와 장면 색을 픽셀마다 견준다. 왼쪽 구는 tangent를 담았고, 오른쪽 구는 tangent를 UV에서 만들며 음수 배율로 눌린 변환이다. 구마다 위 반구는 `M_PolyteAttributes`, 아래 반구는 엔진 기본 머티리얼이다. 광원은 없고, Polyte는 원래 삼각형을 그대로 고르게 한다. GBuffer 저장과 Layered 저장을 모두 본다. `M_PolyteAttributes`는 UV 둘, 정점 색, tangent 공간 법선, `Ddx`와 `Ddy`를 GBuffer의 다른 자리에 그대로 내보내므로 속성 하나가 틀리면 어느 것인지 바로 드러난다. 기울기는 emissive로 견준다. 두 그림은 프레임 번호가 8로 나눠 같은 나머지인 프레임에서 읽는다. Layered 저장이 프레임마다 다른 잡음으로 값을 흩기 때문이다.
- 쿠킹과 등록(CPU, PY7c): 프로필을 켜면 usage가 더해지고 꺼지면 그대로다. 묶음에 `Polyte` 셰이더가 있는지, 없는 머티리얼을 쓰는 행이 대체 메시로 갔다가 셰이더가 생기면 돌아오는지 본다. `Polyte` 정점 입력으로 GBuffer pass 둘이 컴파일되고 64비트 이미지가 없는 형식에서는 등록되지 않는다.
- page 상태(CPU, PY4): 표와 가짜 소스로 올리기 차례(종속 page 먼저), 묶음이 갖춰지기 전에는 잎 칸이 비어 있고 부모 bit가 서 있음, 자리 부족, 읽기 실패와 다시 읽기, 읽는 중 메시 해제, GPU 자원 손실 뒤 다시 올리기를 본다. 모든 상태에서 CPU 절단면이 틈 없이 하나로 정해진다.
- 넘침: 용량을 작게 해 Warning과 다음 프레임 확장을 본다.
- D3D12와 Vulkan 모두.

## 7.3 결정

| 번호 | 결정 | 이유 |
|---|---|---|
| PYD1 | 축소·cluster 나누기·묶기는 meshoptimizer 1.3 | 계획 13.1절의 후보. MIT, 결정적, 위치·속성 갱신 축소와 정점 잠금을 지원한다. UE의 자체 축소기·METIS 조합을 다시 만들지 않는다 |
| PYD2 | Polyte는 Deferred·표본 1에서만 | UE와 같다 |
| PYD3 | D3D11의 벤더 확장 64비트 atomic은 쓰지 않는다 | `DeviceFeatures::atomic64` 기존 규칙 |
| PYD4 | 순회는 단계별 간접 dispatch | GPU가 보장하는 방식, UE 기본 |
| PYD5 | 없앴다(PYD26) | 처음 안은 quad 단위 compute였다 |
| PYD6 | 색인은 삼각형당 18비트, strip 아님 | 해독이 O(1)이고 검증이 쉽다. 크기는 삼각형당 약 1.6 byte 는다. 형식 버전으로 나중에 바꿀 수 있다 |
| PYD7 | 디스크 형식 = GPU 형식 + LZ4 | GPU 변환 pass가 없다. 용량은 실제 메시로 재고 나서 다시 정한다 |
| PYD8 | 대체 메시는 늘 만든다 | Forward+·낮은 장치·물리·굽기가 쓴다 |
| PYD9 | 정밀 충돌·거리장·카드는 원본 LOD 0에서 만든다 | UE의 정밀 충돌은 대체 메시를 쓴다. Rocks 쿠킹은 이미 원본에서 만들고 있고 더 정확하다. 이름 있는 차이다 |
| PYD10 | 목록 용량은 작게 시작해 자란다 | 3 GiB 장치에서도 켤 수 있어야 한다 |
| PYD11 | 섹션 상태는 머티리얼 표가 가진다 | 상태를 바꿔도 메시를 다시 올리지 않는다. 물리·편집기 세션 요구(섹션 숨김)를 만족한다 |
| PYD12 | Ignis는 대체 메시가 아니라 원래 LOD 0으로 굽는다 | 화면의 Polyte 표면이 원본과 1픽셀 안에서 같다. 줄인 메시로 구우면 틈과 그림자 어긋남이 생긴다. 굽기는 이미 원본에서 LOD를 만들므로 더 할 일도 없다(RQ-IG7이 이것으로 끝난다). UE와 다른 이름 있는 차이다 |
| PYD13 | "지금은 잎" 표시는 page 밖의 bit 표다 | 4.4절. page를 고치는 pass가 없고 CPU만으로 시험한다. UE는 page 안 플래그를 고친다 |
| PYD14 | 고정 LOD가 1 이상인 컴포넌트는 그 LOD를 보통 메시로 그린다 | UE Nanite는 고정 LOD를 무시한다. Rocks에서 고정 LOD는 사용자가 고른 모양이다(LOD 편집 미리보기 등). 이름 있는 차이다 |
| PYD15 | 인스턴스 후보는 CPU 가시성(V1)의 목록이다 | V1이 숨김·그리기 거리·소유자 규칙을 이미 적용한다. GPU Scene 전체를 훑으면 같은 규칙을 셰이더에 또 만들어야 한다. UE는 GPU에서 훑는다. 이름 있는 차이다 |
| PYD16 | 노드와 cluster 후보 목록은 버퍼 하나를 Main과 Post가 양 끝에서 쓴다 | 버퍼를 둘로 나누면 한쪽이 남아도 다른 쪽이 넘친다. UE의 cluster 후보 목록과 같은 방식이다 |
| PYD17 | Post는 보류한 것을 LOD부터 다시 시험한다 | 답이 같으므로 플래그와 분기가 필요 없다 |
| PYD18 | 카운터 readback은 텍스처로 한다 | 네 백엔드에 이미 있는 길이다. 양이 적어 버퍼 readback을 새로 만들 이유가 없다 |
| PYD19 | 하드웨어 래스터는 장면 깊이를 붙이고 먼저 시험한다 | attachment 없는 raster pass를 새로 만들지 않아도 되고, Post에서 가려진 픽셀의 atomic을 줄인다. 답은 visibility buffer가 정하므로 시험이 있든 없든 결과가 같다 |
| PYD20 | 양면과 숨김은 bin이 아니라 섹션 상태의 bit다 | 고정 기능 bin이 하나로 남는다. 뒷면을 PS가 버리므로 큰 뒷면 삼각형에 픽셀 비용이 든다. 대부분의 삼각형은 소프트웨어로 가므로 작다. UE는 파이프라인 상태로 나눈다. 이름 있는 차이다 |
| PYD21 | 소프트웨어 래스터의 모서리식은 32비트 정수이고 삼각형은 64픽셀 이하다 | 틈과 겹침이 없음을 식으로 보일 수 있다. UE는 float이고 상자를 64픽셀로 자른다 |
| PYD22 | velocity는 무게중심 좌표로 되찾은 local 위치로 계산한다 | 6.1.2절 |
| PYD23 | PY8 전에는 머티리얼 래스터가 필요한 행을 대체 메시로 그린다 | 고정 기능으로 그리면 Masked의 구멍이 막히고 WPO가 멈춘다. 틀린 그림보다 보통 메시가 낫다 |
| PYD24 | GPU가 그리지 못하면 Error를 한 번 내고 다음 프레임부터 대체 메시로 바꾼다 | 물체가 조용히 사라지면 안 된다. CPU 목록은 이미 후보를 뺐으므로 같은 프레임에 되돌릴 수 없다 |
| PYD25 | 프로필의 `polyte`는 PY9 뒤에 켠다 | 그 전에는 그림자가 대체 메시여서 표면과 그림자가 어긋난다 |
| PYD26 | 셰이딩은 타일을 그리는 픽셀 셰이더다 | base pass의 셰이더와 대상을 그대로 쓴다. compute에는 엔진에 없는 sRGB UAV view와 wave 연산이 필요하고, pass마다 compute 판이 따로 생긴다. 이름 있는 차이다 |
| PYD27 | 텍스처 기울기는 같은 식을 세 자리에서 계산한 차다 | 연산마다 미분 규칙을 만들지 않아도 되고, 어떤 연산도 빠지지 않는다. 좌표로 이어지는 값만 세 번 계산하므로 대부분의 머티리얼에서 늘어나는 것은 보간 몇 개다 |
| PYD28 | 셰이딩 pass는 보통 base pass 뒤에 돈다 | 장면 깊이가 끝난 뒤라 가려진 픽셀을 셰이딩하지 않는다 |
| PYD29 | Polyte의 자원은 메시 pass 공용 파라미터에 넣지 않는다 | Polyte를 쓰지 않는 메시 pass가 쓰지 않는 자원을 묶지 않는다. 처음에는 읽기 텍스처가 `Texture2D<uint64_t>`라 D3D11 컴파일러(FXC)가 선언하지 못했다(지금은 `uint2`) |
| PYD30 | Deferred 셰이더가 없는 라이브러리에서는 Polyte를 켜지 않는다 | Polyte는 Deferred view에서만 그린다(PYD2). 그리지 못할 page를 올릴 이유가 없다 |
| PYD31 | 머티리얼 래스터는 하드웨어만이다 | 5.7절. 머티리얼마다의 compute 래스터는 셰이더 수를 늘리고, 하드웨어 quad가 주는 미분을 다시 만들어야 한다. 그림은 같고 속도만 다르다. 이름 있는 차이다 |
| PYD32 | 래스터 bin은 셰이딩 bin의 번호다 | 번호 표와 넘침 규칙이 하나로 남는다. 상태 word에 자리도 더 필요 없다 |
| PYD33 | 머티리얼 velocity는 셰이딩 타일로 그린다 | 삼각형을 다시 래스터하면 가까운 깊이와 정확히 같은 픽셀을 다시 찾아야 한다. visibility buffer에서 읽으면 보이는 픽셀만 한 번씩 계산한다. UE는 base pass 셰이딩에서 함께 쓰지만 Rocks의 velocity는 base pass 앞이다 |
| PYD34 | 머티리얼 래스터는 전용 머티리얼 셰이더 타입 둘이다 | depth pass의 타입을 다시 쓰면 필요한 장치 기능(픽셀 셰이더의 저장 이미지)과 자원 배치를 정점 입력마다 다르게 적어야 하는데, 셰이더 타입은 그것을 타입마다 하나만 가진다. 보통 메시의 depth pass가 그 기능을 요구하게 되면 안 된다 |
| PYD35 | 깊이만 필요한 view는 하드웨어로 대상 깊이에 바로 그린다 | 5.8절. 임시 atlas와 옮기는 pass가 없고 slope bias까지 보통 메시와 같다. compute 래스터는 나중 최적화다. UE와 다른 이름 있는 차이다 |
| PYD36 | 그림자의 허용 오차는 메인의 두 배(`render.shadow.polyte_lod_bias` 1)다 | UE 기본값과 같다. 그림자 texel은 대개 화면 픽셀보다 크게 보이지 않고, 남는 어긋남은 bias가 가린다 |
| PYD37 | 그림자 묶음은 Polyte를 그리는 view가 있을 때만 Polyte를 쓴다 | 표면과 그림자가 같은 모양이어야 한다 |
| PYD38 | 그림자 캐시의 서명에 메시의 page 번호를 넣는다 | page가 올라오면 모양이 자세해진다. 캐시가 이를 모르면 성긴 그림자가 남는다 |
| PYD39 | custom depth의 스텐실 (값, mask)마다 culling view 번호를 준다 | 스텐실 값과 mask는 그리기와 파이프라인의 상태다. 값마다 culling을 따로 돌리면 pass가 물체 종류 수만큼 는다. view 번호로 나누면 culling과 목록은 한 번이고 간접 그리기만 는다 |
| PYD40 | 장면 view 하나의 custom depth, 집기, 선택은 목록을 함께 만든다 | 머티리얼 칸의 조건이 같고 셋 모두 가림을 보지 않는다. 카메라가 달라도 view 번호가 다르므로 섞이지 않는다 |
| PYD41 | Radia 카드 캡처는 셰이딩 타일이 아니라 목록의 칸마다 머티리얼로 그린다 | UE는 visibility buffer에 그린 뒤 compute로 칠한다. 우리 타일 셰이딩은 view 하나의 화면을 전제로 한다. 카드 페이지는 작고 texel 하나에 겹치는 층이 거의 없어, 하드웨어로 바로 그리면 임시 텍스처와 pass가 줄고 보통 메시의 캡처와 상태가 같다 |
| PYD42 | 인스턴스 메시(ISM)는 렌더러의 ISM 경로(EngineRuntime 43장 CM6a4)와 함께 잇는다. 후보는 행마다 하나다 | ISM의 GPU Scene 배치(프리미티브 값과 인스턴스 표의 분리)가 아직 없다. 쓰는 곳 없이 입구를 먼저 만들면 시험할 수 없는 코드가 남는다. culling은 행만 보므로 바꿀 것이 없고, 이어진 행을 한 항목으로 줄이는 것은 그 배치가 정해진 뒤의 최적화다 |
| PYD43 | page 요청은 목록이 아니라 page마다 texel 하나인 판이다 | 4.2절. 넘치지 않고, 같은 page의 요청이 GPU에서 합쳐지고, 있는 텍스처 readback을 쓴다. UE는 이어 적는 목록과 버퍼 readback이다. 이름 있는 차이다 |
| PYD44 | 스트리밍 자리는 읽기를 시작할 때 잡는다 | 다 읽은 page를 버리지 않고, 읽는 수와 올라온 수의 합이 자리를 넘지 않는다. 내리는 때가 읽는 시간만큼 이르지만 마지막 판이 요청하지 않은 page라 화면이 쓰지 않는다 |
| PYD45 | 화질 배율이 바뀌어도 그림자 캐시는 다시 그리지 않는다 | 배율은 판마다 조금씩 움직인다. 그때마다 모든 정적 그림자를 다시 그리면 자리가 모자란 장면이 더 느려진다. page의 서명은 PYD49가 정한다 |
| PYD46 | Overdraw는 그 종류를 볼 때만 고른 cluster를 더하기 blend로 다시 그린다 | 6.5.1절. UE처럼 래스터 셰이더가 세면 소프트웨어, 하드웨어, 머티리얼마다 판이 하나씩 더 쿠킹된다. Masked가 버린 픽셀까지 세는 차이는 받아들인다 |
| PYD47 | Fallback은 경계 상자와 장면 깊이로 픽셀의 주인을 정한다 | 6.5.2절. 정확하게 하려면 보통 메시를 번호로 다시 그려야 하고, 그 셰이더(집기)는 에디터 빌드에만 쿠킹된다. 물체끼리 상자가 깊이 겹친 자리만 틀린다 |
| PYD48 | Polyte의 품질 묶음(`cvar::Group`)을 만들지 않는다 | UE 5.8의 `BaseScalability.ini`에는 Nanite 값이 하나도 없다. 오차를 단계로 바꾸면 화질 설정을 낮춘 기기에서 모양이 튀는 것이 먼저 보이고, 비용은 거의 픽셀 수를 따라간다. 스트리밍 자리는 이미 화질 배율(4.5절)이 스스로 맞춘다 |
| PYD49 | 그림자 캐시의 서명은 page가 올라올 때만 바꾸고 내려갈 때는 두며, 최근 여덟 판이 요청한 page는 내리지 않는다 | 캐시에 든 타일은 page를 요청하지 않으므로 그 page가 먼저 내려간다. 그때 다시 그리면 page를 다시 요청하고, 그것이 다른 타일의 page를 내려 되풀이된다. 이미 그린 타일은 지금 page보다 자세하므로 그대로 써도 된다. Radia 카드는 page가 올라와도 바로 다시 캡처하지 않고 주기적인 갱신을 기다린다(카드의 해상도에서는 차이가 작다) |
| PYD50 | morph target이나 천이 있는 스킨 메시는 Polyte로 만들지 않는다 | UE는 만들고 morph와 천을 말없이 무시한다. 표정이나 옷이 멈춘 그림보다 보통 메시가 낫다. 이름 있는 차이다 |
| PYD51 | skin 레코드의 머리를 행마다 고정된 자리에 두고 GPU Scene 항목의 라이트맵 칸에 적는다 | 프레임마다 행 번호 표를 새로 올리면 스킨 메시가 하나뿐이어도 장면의 행 수만큼 든다. 스킨 메시에는 라이트맵이 없어 칸이 겹치지 않는다 |
| PYD52 | 본 번호는 cluster의 본 목록이 아니라 LOD의 `boneMap` 자리를 바로 적는다 | UE와 같다. 목록을 거치면 정점마다 읽기가 한 번 더 들고, 본이 16개를 넘는 cluster에는 목록이 없다 |
| PYD53 | 노드의 본 목록은 계층 버퍼의 노드 뒤에 이어 올린다 | culling 셰이더의 바인딩이 늘지 않고, 메시를 내릴 때 한 구간으로 돌려준다 |
| PYD54 | 스킨 메시에는 대체 메시를 따로 만들지 않는다 | 스킨 메시는 LOD 목록이 늘 있다. UE도 조립 메시에만 만든다 |
| PYD55 | 본 목록이 없는 칸의 상자는 메시의 확장 상자다 | 보통 경로가 쓰는 상자와 같아야 두 경로의 culling이 같다. pose마다 상자를 새로 보내는 길은 아직 입자에만 있다 |
| PYD56 | 소프트웨어와 하드웨어를 가르는 길이를 본의 늘어남과 벌어짐으로 늘려 잡는다 | UE는 bind pose의 길이만 본다. 늘어난 삼각형이 소프트웨어 래스터의 한도를 넘으면 구멍이 나므로 하드웨어로 보낸다 |
| PYD57 | 화면 크기로 고르는 스킨 LOD가 생겨도 Polyte는 LOD 0의 본으로 그린다 | cluster 계층이 LOD를 맡는다. UE도 같고, 평가하지 않은 본은 기준 pose로 채운다 |
| PYD58 | 변위로 나눈 작은 삼각형도 하드웨어로 래스터한다 | PYD31과 같은 이유다. UE는 compute 래스터를 쓴다. 그림은 같고, 픽셀만 한 삼각형에서 느리다. 최적화 때 compute 래스터를 더한다. 이름 있는 차이다 |
| PYD59 | patch 격자는 표가 아니라 정수 식으로 만든다 | UE의 표는 빌드 때 만든 자료다. 정수 식은 자료와 업로드가 없고, 두 삼각형이 맞닿은 변의 점이 같다는 것을 식과 전수 시험으로 보일 수 있다. factor가 작은 변 쪽에 넓이 0인 삼각형이 조금 생긴다 |
| PYD60 | 밀린 픽셀의 무게중심 좌표는 깊이로 되찾은 자리에서 푼다 | 9.6절. 셰이딩이 변위 텍스처를 다시 읽지 않고, 래스터가 남긴 표면과 같은 자리를 얻는다. UE는 변위를 두 번 평가하며 맞춘다. 이름 있는 차이다 |
| PYD61 | 작은 삼각형마다 word 하나를 적고 줄마다 간접 그리기 하나로 그린다 | patch마다 삼각형 수가 달라 instance로 묶으면 빈 정점이 많다 |
| PYD62 | 변위 텍스처의 mip은 섹션의 UV 밀도와 깊이로만 정한다 | 삼각형마다의 기울기를 쓰면 맞닿은 변에서 mip이 달라 틈이 생긴다. UE도 섹션마다 한 밀도를 쓴다 |
| PYD63 | patch의 화면 밖 시험은 바탕 자리를 최대 WPO와 최대 변위만큼 넓힌 평면으로 한다 | 9.3.4절. 밀린 껍질을 구하려면 나누는 셰이더가 정점마다 법선을 풀어야 한다. 넓힌 만큼 화면 가장자리의 patch가 조금 더 남을 뿐 그림은 같다 |
| PYD64 | 변위 텍스처 배열은 `VirtualGeometrySettings`가 아니라 `StaticMesh`에 둔다 | 9.8.1절. 설정은 편집기와 임포터가 값으로 복사하고 스킨 메시도 쓴다. 참조 배열을 넣으면 그 복사가 모두 실패할 수 있는 일이 되고, 스킨 메시에는 뜻 없는 칸이 생긴다 |
| PYD65 | 높이의 범위는 접은 구간으로 나눠 피라미드에서 읽는다 | 9.8.2절. 하한과 상한이 틀리면 나눠야 할 자리를 놓친다. UE의 식은 크기가 2의 거듭제곱이 아닌 텍스처가 되풀이되는 자리에서 texel을 빠뜨린다 |
| PYD66 | 민 메시는 대체 메시를 늘 만든다 | 9.8.4절. 줄이지 않는 설정에서도 LOD 0이 민 모양이어야 Polyte를 쓰지 않는 장치와 모양이 같다 |
| PYD67 | 민 메시의 줄인 LOD와 complex 충돌은 대체 메시에서 만든다 | 9.8.4절. UE는 대체 메시를 LOD 0의 원본 자리에 되돌려 넣고 나머지를 거기서 만든다. 밀기 전 모양을 쓰면 LOD가 바뀔 때 변위만큼 튀고 보이는 바닥과 충돌이 어긋난다. 밀지 않는 메시는 두 모양이 거의 같으므로 더 정확한 원래 LOD 0을 그대로 쓴다. 이름 있는 차이다 |

## 7.4 선행 요구

| 번호 | 요구 | 자리 |
|---|---|---|
| PYR1 | 셰이더 파라미터의 64비트 저장 이미지(`RWTexture2D<uint64_t>`), `R64Uint` 형식의 storage·atomic 능력 확인, 리플렉션. 구현함(ShaderSystem 개정 93, PixelFormat 개정 9) | ShaderSystem, PixelFormat |
| PYR2 | 없앴다: 카운터와 page 요청은 텍스처로 옮겨 기존 readback으로 읽는다(PYD18) | — |
| PYR3 | 생성 원문이 텍스처 좌표의 기울기를 직접 계산하는 판(6.2.4절). `Polyte` 정점 입력의 셰이더에서만 켠다 | MaterialSystem 7.9절 |
| PYR4 | 없앴다: 셰이딩은 픽셀 셰이더다(PYD26) | — |
| PYR5 | GPU Scene 프리미티브 → Polyte 메시 번호·머티리얼 표 시작 | Renderer GPU Scene 항목 |
