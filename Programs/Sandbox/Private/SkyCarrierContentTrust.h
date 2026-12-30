#pragma once

namespace sandbox {

// 공중 항모 데모의 서명된 쿠킹을 믿게 한다(Docs/Design/SkyCarrierDemo.ko.md "Release 묶음").
// Release는 서명된 쿠킹만 읽고, 그 밖의 구성은 서명이 있으면 확인한다. 엔진과 문구 서비스를
// 시작하기 전에 한 번 부른다. 거짓이면 신뢰 정보를 만들지 못했다(Release는 시작하지 못한다).
bool TrustSkyCarrierContent() noexcept;

} // namespace sandbox
