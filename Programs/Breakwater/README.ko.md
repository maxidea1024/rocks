# Breakwater 07

해안 관측소의 빛과 노출을 보여 주는 독립 실행 프로그램이다. 외부의 태양, 전실로 이어지는 문턱, 실내에서 열리는 셔터가 하나의 월드에 있다. 카메라가 문턱을 통과할 때 노출 이력을 유지한다. 파티클은 사용하지 않는다.

## 로완 계곡 (성곽과 강변 마을)

`P`로 현재 창의 전체 해상도 프레임을 작업 폴더의 `Breakwater-프레임번호.png`에 저장한다. 같은 이름의 파일은 덮어쓰지 않는다. 저장 시 GPU 읽기와 PNG 압축으로 일시 정지할 수 있다.

창 제목 표시줄을 끌어 창을 이동한다. 성곽 데모의 기본 클라이언트 크기는 1280×720이며 창 크기를 바꾸면 렌더 크기도 따라간다. `C`는 성과 구름층, `Y`는 구름의 움직임을 확인하는 3초간의 고속 횡이동(21.5m/s), `B`는 다리, `M`은 광장, `K`는 포장도로 근접 시점이다. 장터와 길, 다리의 바퀴 자국·발굽 자국·빗물·지푸라기 등은 `ground_marks.py`에서 생성한 알파와 거칠기가 있는 투영 데칼이다.

`J`로 비룡을 추적하고 `R`로 계곡 순회를 다시 시작한다. 비룡은 장터에서 다리로 내려가 동쪽 숲과 북쪽 능선, 서쪽 마을, 하류를 지나 성채 위로 올라간다. 72초 경로의 접선과 횡가속도로 자세를 정하며 8초 길이의 날갯짓과 활공을 반복한다. 추적 카메라는 별도 곡선을 따라 움직여 선회할 때도 수평을 유지한다. 카메라를 바꿔도 골격 애니메이션과 비행은 계속된다.

첨탑 깃발은 glTF 머티리얼 확장 `ROCKS_wind_cloth`를 사용한다. UV0의 U가 0인 변을 깃대에 고정하고 1인 끝으로 갈수록 진폭을 키운다. 임포터가 시간과 UV에 따른 파동을 머티리얼 그래프로 만들어 정점 셰이더에서 변형한다.

풀·침엽수 가지·활엽수 잎은 `ROCKS_wind_foliage`로 표시한다. 텍스처 좌표인 UV0와 별도로 UV1의 U에 휨 가중치, V에 월드 위치에 따른 위상을 기록한다. 줄기와 지면의 접점은 가중치가 0이다. 활엽수는 Poly Haven의 tree_small_02 원본에서 줄기와 가지를 단순화하고 잎 분포를 따라 잔가지를 배치한다. 풀은 grass_bermuda_01에서 여러 포기를 골라 심는다.

불투명 재질의 `ROCKS_parallax`는 베이스 컬러의 알파에 선형 높이를 저장한다. 임포터는 BumpOffset으로 같은 UV 채널의 모든 표본 좌표를 이동한다. 기준 높이는 0.5이며 재질별 변위 폭은 제작 시 조정한다. 노멀맵과 함께 쓰는 단일 시차 매핑이며 실루엣이나 깊이 버퍼는 바꾸지 않는다.

기본 관측소와 별도로 `--citadel`을 지정한다. 저장소 루트에서 Windows용 Development Commandlet을 먼저 빌드한 뒤 다음 명령을 실행한다. 제작 환경은 Python 3.13과 Blender 5.3이다. 이 경로는 관측소 GLB를 요구하지 않는다. 기존 Station 콘텐츠에 정적 메시 셋과 비룡의 스켈레탈 메시 및 애니메이션을 추가하거나 갱신하고 프로젝트 전체를 쿠킹한다.

```powershell
python Programs/Breakwater/Art/citadel_maps.py
blender -b --factory-startup --python-exit-code 1 -P Programs/Breakwater/Art/citadel.py
blender -b --factory-startup --python-exit-code 1 -P Programs/Breakwater/Art/dragon.py
$cmd = "out/dotnet-windows-commandlet-development/bin/RocksCommandlet.exe"
python Programs/Breakwater/Art/cook.py $cmd --citadel
python Programs/Breakwater/Art/sign_local.py $cmd
dotnet msbuild Rocks.proj /t:Build /p:RocksTarget=Breakwater /p:Configuration=Release
.\out\dotnet-windows-breakwater-release\bin\Breakwater.exe --citadel
```

- 카메라는 강을 따라 다리로 접근한 후 성의 동쪽과 북쪽을 돌아 108초마다 시작점으로 돌아온다. R로 처음부터 다시 재생한다. Space로 자유 비행과 자동 비행을 전환한다. 재개할 때는 중단했던 경로로 복귀한다.
- 1~5는 각각 0, 18, 36, 60, 90초 지점, 6은 사슴이 있는 강둑, 7은 장터의 상점, 8은 강변 주택, 9는 첨탑 깃발, 0은 목재 전망대다. B는 다리 위, M은 시장 골목으로 이동한다. 숫자 키로 이동하면 자동 비행이 멈춘다. 마우스 오른쪽 드래그로 방향을 바꾸고 WASD로 이동한다. Q/E로 하강·상승하고 왼쪽 Shift로 가속한다.
- G는 간접광, V는 볼류메트릭 포그, F는 고정 노출을 전환한다. Esc로 종료한다. `--benchmark`를 추가하면 경로 재생 중 프레임 간격을 마이크로초 단위로 기록한다.
- 성·마을·지형·수면·능선은 동일한 텍스처를 공유하도록 한 GLB에 담는다. 바위와 동식물, 원경 산맥은 별도 메시다. 동물과 수면에는 시간에 따른 자체 애니메이션이 없다. Alps Field HDR에서 능선까지 잘라낸 산맥은 무광 사면으로 구성해 태양광을 받는다. 그 위에는 SkyAtmosphere가 하늘을 그린다. 카메라에서 출발한 광선과 높이 88~128m인 구름층이 겹치는 구간에서 장면 깊이까지 밀도와 산란을 적분한다. 바람을 따라가는 월드 좌표에서 2.4m 간격의 평면과 시선의 교점을 기준으로 적분한다. 주축이 바뀌는 경계에서는 양쪽 결과를 섞는다. 세부 밀도장은 표본면과 다른 축으로 회전하고 광선의 표본 간격에 맞춰 고주파 성분을 제한한다. 단일 표본 TAA에서는 구름의 깊이를 무한대로 간주하면 빠른 이동 때 잔상이 생기므로, 산란 거리를 가중 평균한 지점의 카메라 이동과 바람을 속도 버퍼에 함께 쓴다. 불투명 표면의 속도는 보존한다. 구름과 그림자는 초당 월드 X축으로 5.8m, Y축으로 1.5m 이동한다. 구름층의 자체 차폐와 그림자는 주 태양 방향으로 계산한다. 그림자는 기본으로 켜진다. `0`으로 전경을 고정하고 `H`로 구름 그림자만 전환해 비교한다. 스카이라이트 캡처에는 반영하지 않는다. 태양과 스카이라이트, 그림자, 복셀 GI, 안개와 반사는 Rocks가 처리한다.
- `Renderer.SkyCloudShadow`가 구름과 함께 움직이는 384×384 격자에서 태양광의 누적 광학 깊이를 계산한다. 맵은 카메라의 태양 방향 투영점이 48m 격자의 경계를 벗어나거나 태양 방향·구름 밀도 조건이 달라질 때 갱신하고, 수광점은 매 프레임 바람에 맞춰 연속적으로 이동시킨다. 각 열은 폭 3m이며 구름층 아래부터 높이의 0%, 25%, 50%, 75%에 해당하는 값을 저장한다. Deferred 직접광과 볼류메트릭 포그에서 수광점 높이와 태양 방향으로 투영해 읽는다. `Display.cpp`의 `volumetricClouds.shadowStrength`는 최대 감쇠량이며 0이면 그림자 패스를 생략한다.
- 원본은 [Poly Haven CC0](https://polyhaven.com/license) 자산이다. `citadel_maps.py`의 자산 ID별로 https://polyhaven.com/a/ 뒤에 ID를 붙이면 원본 페이지를 볼 수 있다. 다운로드 시 공급자의 MD5와 대조하고 `Station/Sources/Rowan`에 캐시한다. 생성된 원본, 쿠킹 결과, 로컬 서명 키는 커밋하지 않는다.

## 촬영 기준

- 길이 90초. 전경 16초, 문턱 32초, 실내 57초와 70초가 비교 위치다.
- 실내의 16m 개구부 양쪽에 좌우 대칭인 문짝 세 장씩을 둔다. 각 선두 문짝은 8.25m 이동하고 나머지 두 장과 포개져 옆 출입구를 비워 둔다. 58~68초 동안 카메라를 고정해 구도 변화와 조명 변화를 분리한다.
- Blender의 (X, Y, Z) 미터는 glTF 내보내기와 Rocks 임포트를 거쳐 (100Y, 100X, 100Z) 센티미터가 된다. 출입구 중앙은 Blender (13.5, 0, 0)이다.
- 셔터 뒤 바다가 보이는지, 직사광에서 벗어난 기둥이 밝아지는지, 문턱에서 노출이 튀지 않는지를 별도로 판정한다. 기술 비교 때는 노출을 고정한다.

## 카메라 단위 시험

프로그램 디렉터리에서 실행한다.

```sh
echo "void CheckSequence(); int main() { CheckSequence(); }" > /tmp/bw-runner.cpp
c++ -std=c++23 -Wall -Wextra -Werror Private/Sequence.cpp Private/CameraRig.cpp Private/DragonFlight.cpp Tests/SequenceTests.cpp /tmp/bw-runner.cpp -o /tmp/bw-test
/tmp/bw-test
```

## Windows에서 실행

저장소 루트에서 실행한다. Rocks의 Windows 빌드 환경, PATH에 등록한 Blender(제작 시험은 4.3.2), Python 3이 필요하다. Commandlet 대상이 쿠킹에 필요한 ShaderCompileWorker도 빌드한다.

```powershell
dotnet msbuild Rocks.proj /t:Build /p:RocksTarget=Commandlet /p:Configuration=Development
dotnet msbuild Rocks.proj /t:Build /p:RocksTarget=Breakwater /p:Configuration=Development
blender -b --factory-startup --python-exit-code 1 -P Programs/Breakwater/Art/station.py
python Programs/Breakwater/Art/cook.py out/dotnet-windows-commandlet-development/bin/RocksCommandlet.exe
./out/dotnet-windows-breakwater-development/bin/Breakwater.exe
```

모델이나 재질을 바꾸면 생성과 쿠킹을 다시 한다. 생성기는 Station 아래의 Station.blend와 Sources에 있는 같은 이름의 GLB를 덮어쓴다. 직접 편집한 모델은 먼저 다른 이름으로 보관한다. 정적 메시 12개와 근무자의 스켈레탈 메시 1개를 임포트한다. 근무자는 조작반에 서서 3본 리그로 호흡하고 고개를 돌리는 8초짜리 클립을 반복한다.

기본 쿠킹 루트는 Programs/Breakwater/Station/Saved/Cooked/Windows다. 다른 위치는 실행 인자 `--set=asset.cooked_root=<절대경로>`로 지정한다. D3D12 장치, 주 화면용 Deferred와 반사 캡처용 ForwardPlus 쿠킹 셰이더, 프로젝트 콘텐츠가 필요하다. 창이 열린 뒤에는 메시 로딩을 기다렸다가 투어를 시작한다.

### Windows 로컬 Release 실행

위의 Development Commandlet으로 쿠킹한 뒤 아래 순서로 실행한다. 서명 스크립트는 매번 새 일회용 키를 만들고 서명한 복사본을 `Station/Saved/Release/Windows`에 둔다. 공개키는 `Private/LocalContentKey.h`로 생성해 실행 파일에 포함하고 개인키와 비밀번호는 임시 디렉터리에서 폐기한다. 다시 서명하면 Release도 다시 빌드해야 한다.

```powershell
python Programs/Breakwater/Art/sign_local.py out/dotnet-windows-commandlet-development/bin/RocksCommandlet.exe
dotnet msbuild Rocks.proj /t:Build /p:RocksTarget=Breakwater /p:Configuration=Release
./out/dotnet-windows-breakwater-release/bin/Breakwater.exe
```

## 조작과 비교

일반 실행 창 제목의 FPS는 로딩 후 약 2초마다 갱신하는 초당 장면 프레임 제출 수다.

90초가 끝나면 현재 자세와 셔터 개방률을 유지한 채 자유 비행으로 전환한다. 종점에서 왼쪽으로 틀어 조작반과 전면 벽 사이를 지나면 동쪽 출입구가 나온다. 충돌 판정과 지면 추종이 없어 벽이나 바닥을 통과할 수 있다.

| 입력 | 동작 |
| --- | --- |
| 1 / 2 | 실외 진입교 / 문턱으로 이동 |
| 3 / 4 | 동일한 실내 구도에서 셔터 개방 전 / 후로 이동 |
| 5 | 종점으로 즉시 이동 |
| 마우스 왼쪽 / 오른쪽 드래그 | 일반 커서 이동 / 커서 잠금으로 시선 회전 |
| W / A / S / D | 시선 방향 전진·후진과 수평 좌우 이동 |
| Q / E / 왼쪽 Shift | 하강 / 상승 / 가속 |
| G | 복셀 콘 트레이싱 GI 켜기·끄기 |
| V | 높이 안개를 유지한 채 볼류메트릭 포그 켜기·끄기 |
| F | 히스토그램 눈순응과 수동 EV100 8 전환 |
| R / Esc | 처음부터 재생 / 종료 |

숫자 키는 즉시 자유 비행으로 전환하고 시간 이력을 초기화한다. 눈순응은 R로 다시 재생해 문턱 통과와 셔터 개방을 연속으로 본다. GI는 4에서 F로 노출을 고정한 뒤 G를 전환하고 복셀 갱신이 안정됐을 때 직사광이 닿지 않는 면을 비교한다. 재생을 다시 시작해도 F와 G 설정은 유지된다.

대기는 SkyAtmosphere와 실시간 SkyLight, 볼류메트릭 포그를 켠 HeightFog로 구성했다. 기본 관측소에는 성곽 데모의 구름층을 사용하지 않는다. 수면은 고정 메시다.

## Blender 구도 확인

```powershell
blender -b Programs/Breakwater/Station/Station.blend --python-exit-code 1 -P Programs/Breakwater/Art/review.py -- 960 12 16 32 57 70 90
```

인자는 가로 픽셀, 샘플 수, 촬영 시점 목록이다. 결과는 Station/Saved/Review에 남긴다. Cycles의 광원과 숏별 수동 노출을 사용한다. Rocks의 눈순응, GI, 안개, 프레임 성능은 Windows 실행 화면에서 별도로 판정한다.

같은 경로를 GI 없이 비교하려면 실행 인자에 `--no-gi`를 추가한다. 포그와 눈순응은 그대로 유지된다. 기본 실행은 GI를 켜고, 새로 그린 복셀은 즉시 조명을 계산하며 주변 그림자는 여러 프레임에 나누어 갱신한다.

자동 재생 성능을 기록하려면 `--benchmark`를 추가한다. 로딩 후 자동 재생 중 게임 스레드의 프레임 간격을 마이크로초 단위로 로그에 남긴다. 창 크기를 동일하게 맞추고 `--benchmark --no-gi`와 비교한다. 촬영 모드는 고정 시간으로 진행하므로 성능 측정에서 제외한다.

## 오피스 쇼룸과 실내 GI 비교

`--gi-room`으로 실행하면 기본 투어 대신 창, 계단, 가림벽과 천장 보가 있는 비교실에서 시작한다. 모델을 다시 생성하고 쿠킹해 SM_GiRoom을 포함해야 한다.

```powershell
.\out\dotnet-windows-breakwater-release\bin\Breakwater.exe --gi-room
```

쇼룸은 수동 EV100 6으로 시작한다. R로 전체 구도로 복귀한다. G는 GI, V는 볼류메트릭 포그, F는 고정 노출을 전환한다. 마우스 드래그로 방향을 바꾸고 WASD로 이동한다.

| 키 | 관찰 위치 |
| --- | --- |
| 1 | 업무 공간과 바닥 반사 |
| 2 | 계단 옆 벽 |
| 3 | 창가 전경 |
| 4 | 코발트와 청자 유약을 입힌 잔 |
| 5 | 소파와 커피 테이블 |
| 6 | 창가의 재질 비교 구체 |
| 7 | 가죽 의자와 오크 등판 |
| 8 | 창가 화분과 잎맥 |
| 9 | 창을 배경으로 한 크롬과 황동 구체 |

`Art/office.py`에서 가구와 식물의 형상 및 표면 맵을 생성한다. `Art/station.py`를 실행하면 건축 구조와 함께 SM_GiRoom으로 내보낸다. 재질 비교 구는 경도 128분할, 위도 64분할의 구면 UV를 쓴다. 화분과 받침대는 옆면만 원통형으로 펼친다.

실내 반사는 크롬 구 중심과 책상 아래에서 각각 여섯 방향을 한 번 캡처한다. 책상 아래의 반사는 상판 높이에 맞춰 시차를 보정하고 의자 주변에서 방 전체 반사와 섞는다. Medium 품질의 화면 공간 반사는 월드 공간의 반사 거리와 표면 거칠기로 단일 광선의 기여도를 정한다. 화면 공간 반사에서 벗어난 방향에도 실내가 비친다. 캡처 지점에서 멀어지면 근처 가구의 반사 위치에 오차가 생길 수 있다.

비교실의 정적 구조와 광원에는 방 전체를 덮는 4096² 방향광 그림자와 점광원 여섯 면과 펜던트 조명 두 개의 그림자을 캐시한다. 물체나 광원 변경 시 다시 그린다. 이 설정은 시간에 따라 정점이 변형되는 머티리얼이나 움직이는 셔터가 있는 기본 투어에는 적용하지 않는다. 복셀 영역을 방 중심에 고정하고 직접광을 주입한 뒤 두 번째 확산 반사를 계산한다. 페이지 갱신이 끝나면 결과를 저장해 카메라 이동 중에도 재사용한다. 실내의 최소 복셀 크기는 20cm이며 네 단계 클립맵의 한 변은 각각 12.8, 25.6, 51.2, 102.4m다.

작은 복셀 여덟 개가 모여 큰 복셀 하나를 이룬다. 여섯 방향마다 앞쪽 복셀에 가려진 빛을 제외하고 나머지를 면적에 따라 평균한다. 직접광을 주입한 뒤와 반사광을 계산한 뒤 같은 과정을 거친다. 세밀한 단계의 범위를 벗어난 곳은 해당 단계에서 계산한 값을 유지한다. 화면에서는 표면의 법선과 깊이가 맞는 이웃끼리 간접광과 가시도를 함께 복원한다.

이전 셀 크기와 비교할 때는 `--gi-room --set=render.voxel_gi.min_voxel_size=25`로 시작한다. 숫자 2에서는 계단 옆 그림자에 반복 격자가 있는지, 숫자 3에서는 창가 가구에서 벽으로 반사되는 빛이 작은 반점으로 끊기는지 확인한다.

실시간 이동 성능은 `--gi-room --benchmark`로 측정한다. 로딩 후 8초 동안 예열하고 12초 동안 카메라를 회전하며 앞뒤로 이동한다. 로그의 `Room frame` 행에는 프레임 간격(마이크로초)과 실제 창 내부 크기가 기록된다. 30 FPS 기준을 확인할 때는 33,333µs를 넘긴 횟수와 최대 간격을 함께 본다. 측정이 끝나면 전체 구도에서 자유 비행으로 돌아온다.

동일한 위치에서 D3D12 프레임을 읽으려면 `--gi-room --capture-shutter`를 사용한다. 비교실에서는 셔터 애니메이션 없이 같은 촬영 시간과 해상도를 사용한다. 결과 파일을 옮기고 `--no-gi`를 추가해 한 번 더 실행한다.

## D3D12 화면을 GIF로 촬영

Windows Development 빌드와 쿠킹이 끝났고 FFmpeg가 PATH에 있으면 저장소 루트에서 다음 명령을 실행한다.

```powershell
python Programs/Breakwater/Art/capture.py
```

Breakwater를 `--capture-shutter`로 실행한다. 메시 로딩 뒤 57초 구도에서 48틱 동안 노출과 렌더 이력을 준비한다. 이후 24Hz 고정 시간으로 57초부터 69초 직전까지 진행한다. 스왑체인의 최종 화면을 2틱마다 한 번 복사한다. 촬영 중에는 창을 최소화하지 않는다. GPU 읽기와 파일 쓰기가 포함되므로 실시간 성능 측정에는 사용할 수 없다.

960×540 RGBA8 원본 144장에 필요한 임시 공간은 약 285MiB다. 프레임 수를 확인한 뒤 640×360, 초당 12프레임 GIF를 Station/Saved/Review/Breakwater_Shutter.gif에 저장한다. 기존 파일을 보존하려면 다음 촬영 시 `--output`으로 새 파일명을 지정한다.
