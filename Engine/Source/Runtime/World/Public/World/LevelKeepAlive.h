#pragma once

namespace rocks {

// Level이 World에 있는 동안 살려 둘 것(레벨 패키지 lease 등)을 담는 바탕 클래스다(Docs/Design/
// LevelPackage/06-World.ko.md 6.8절 LP-W13). World는 내용을 모른다. 편입 옵션
// (LevelAdoptOptions::keepAlive)으로 받아 Level 레코드가 들고 있다가, 소속 Actor가 모두 정리되고
// 레코드를 지운 뒤 소멸시킨다(World 종료 때도 같은 순서). 소멸자는 World를 부르지 않는다(레코드
// 정리 중에 불린다). 에셋 쪽은 이것을 상속해 AssetLease를 담는다(UE에는 같은 장치가 없다 — 맵
// 패키지가 World의 Outer라 패키지 수명이 함께 간다).
//
// 사용 예(레벨 로더):
//   struct LevelLeaseKeepAlive final : LevelKeepAlive { AssetLease<LevelAsset> lease; };
//   options.keepAlive = Move(made.Value());
class LevelKeepAlive {
public:
    LevelKeepAlive() noexcept = default;
    LevelKeepAlive(const LevelKeepAlive&) = delete;
    LevelKeepAlive& operator=(const LevelKeepAlive&) = delete;
    virtual ~LevelKeepAlive() = default;
};

} // namespace rocks
