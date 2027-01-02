#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Plume/PlumeCollectionRead.h>
#include <Plume/PlumeCollectionSource.h>
#include <Plume/PlumeEngineFrame.h>

namespace rocks {

class ParticleBuffer;
class PlumeParameterStore;

// userWarnings 표지 값이다.
inline constexpr uint8 PlumeUserNotWarned = 0;
inline constexpr uint8 PlumeUserWarned = 1;

// 스크립트 입력을 채울 때 인스턴스 하나의 값 근원이다(8.16.5절).
// - frame: 엔진 값(PlumeEngineValueBits). 없으면 엔진 값이 0이다.
// - users·userIndices: 인스턴스 User 저장소와 userNames 차례의 저장소 번호. 번호는
//   PlumeResolveUserIndices로 찾고 −1이면 없음이다. 저장소가 없거나 번호가 −1이거나 타입이 다르면
//   0이다.
// - userWarnings: userNames 차례의 경고 표지(인스턴스가 가진다). PlumeUserNotWarned면 경고를 내고
//   PlumeUserWarned로 바꾼다 — 인스턴스마다 이름 하나에 한 번이다. 비면 경고를 내지 않는다.
// - instances·instanceRow: 인스턴스 데이터셋(컴파일 결과 instanceLayout) 현재 버퍼와 그 인스턴스
//   행(입자 스크립트의 InstanceAttribute 근원). 버퍼가 없거나 행이 범위 밖이면 0이다. 다른 layout의
//   버퍼(열이 모자람)는 Fatal이다.
// - previousFrame: 이전 프레임 엔진 값(보간 생성 스크립트의 previous Engine 근원 — 08.18.4절).
//   그런 원소가 있는 계획을 채우는데 없으면 Fatal이다(보간 이미터를 돌리는 쪽이 늘 준다).
// - collections·collectionReads: 인스턴스에 묶인 컬렉션 저장소마다 읽을 byte(형식 컬렉션 표 차례)와
//   형식 컬렉션 매개변수 표 차례의 읽기 풀이다(Docs/Design/Plume/12-GameplayIntegration/
//   12.12-Pu11a2CollectionRuntime.ko.md 12.12.6절). Collection 근원 원소를 채우는데 풀이가 그
//   번호보다 짧으면 Fatal이다(묶지 않은 인스턴스를 돌린 호출 결함).
// - tileOrigin: 인스턴스 LWC tile 원점(cm)이다. Position 꼴 컬렉션 값에서 뺀다.
// 수명: 채우기 호출 동안만 유효하면 된다.
struct PlumeScriptInputSources {
    const PlumeEngineFrame* frame = nullptr;
    const PlumeEngineFrame* previousFrame = nullptr;
    const PlumeParameterStore* users = nullptr;
    Span<const int32> userIndices;
    Span<uint8> userWarnings;
    const ParticleBuffer* instances = nullptr;
    int32 instanceRow = 0;
    Span<const PlumeCollectionSource> collections;
    Span<const PlumeCollectionRead> collectionReads;
    Vec3d tileOrigin;
};

} // namespace rocks
