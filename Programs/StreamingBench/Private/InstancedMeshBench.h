#pragma once

namespace rocks {
class ModuleLoader;
} // namespace rocks

namespace streaming_bench {

// 인스턴스 정적 메시를 넣은 512 m 바닥의 navmesh 시간을 출력한다(Docs/Design/Navigation 13장
// NV13d). 인스턴스 0, 1,024, 16,384, 65,536개마다 표면 만들기, 전체 빌드(스레드 하나와 worker
// 모두), 인스턴스 하나를 옮긴 Tick을 잰다. 실패하면 거짓이다.
bool MeasureInstancedMeshes(rocks::ModuleLoader& modules) noexcept;

} // namespace streaming_bench
