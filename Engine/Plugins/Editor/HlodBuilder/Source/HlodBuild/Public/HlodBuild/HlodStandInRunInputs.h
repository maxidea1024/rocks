#pragma once

namespace rocks {

class AssetIndex;
class EditorPackageSet;
class HlodJobFolder;
class HlodLevelDraft;
class HlodSourceTable;
class HlodStandInBaker;
struct HlodCollectedSources;
struct HlodDataValues;
struct HlodPartialPlan;
struct HlodStandInPlan;

// HlodStandInRun이 쓰는 것이다. 모두 그 객체보다 오래 산다.
struct HlodStandInRunInputs {
    EditorPackageSet& packages;
    const AssetIndex& index;
    // actors의 key, content, assets를 채운다.
    HlodStandInPlan& plan;
    // 단계 0의 소스다. 굽는 차례대로 옮겨 가 비워진다.
    HlodCollectedSources& collected;
    // 지금 게시된 결과다(ReadHlodData).
    const HlodDataValues& previous;
    // previous.hlodLevel로 연 것이다.
    HlodLevelDraft& draft;
    // Begin을 마친 것이다.
    HlodStandInBaker& baker;
    const HlodSourceTable& sources;
    // Open이 New나 Resumed를 준 것이다. null이면 굽지 않고 게시된 것이 그대로 맞는지만 본다.
    HlodJobFolder* job = nullptr;
    // 고른 것만 구울 때 대신마다 할 일이다. null이면 모두 굽는다.
    const HlodPartialPlan* partial = nullptr;
};

} // namespace rocks
