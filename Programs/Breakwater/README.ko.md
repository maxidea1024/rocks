# Breakwater 07

해안 관측소의 빛과 노출을 보여 주는 독립 실행 프로그램이다. 외부의 태양, 전실로 이어지는 문턱, 실내에서 열리는 셔터가 하나의 월드에 있다. 카메라가 문턱을 통과할 때 노출 이력을 유지한다. 파티클은 사용하지 않는다.

## 촬영 기준

- 길이 90초. 전경 16초, 문턱 32초, 실내 57초와 70초가 비교 위치다.
- 실내의 16m 개구부 뒤로 서쪽 문짝과 동쪽 선두 문짝이 각각 8.25m 이동한다. 동쪽 세 장은 3m 폭 벽 안에서 포개져 옆 출입구를 비워 둔다. 58~68초 동안 카메라를 고정해 구도 변화와 조명 변화를 분리한다.
- Blender의 (X, Y, Z) 미터는 glTF 내보내기와 Rocks 임포트를 거쳐 (100Y, 100X, 100Z) 센티미터가 된다. 출입구 중앙은 Blender (13.5, 0, 0)이다.
- 셔터 뒤 바다가 보이는지, 직사광에서 벗어난 기둥이 밝아지는지, 문턱에서 노출이 튀지 않는지를 별도로 판정한다. 기술 비교 때는 노출을 고정한다.

## 카메라 단위 시험

프로그램 디렉터리에서 실행한다.

```sh
echo "void CheckSequence(); int main() { CheckSequence(); }" > /tmp/bw-runner.cpp
c++ -std=c++23 -Wall -Wextra -Werror Private/Sequence.cpp Private/CameraRig.cpp Tests/SequenceTests.cpp /tmp/bw-runner.cpp -o /tmp/bw-test
/tmp/bw-test
```
