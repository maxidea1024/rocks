#pragma once

#include <Core/Text/StringView.h>

// curl noise 포트의 이름 글이다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.2절 —
// UE 글자 그대로). class·서술·실행 객체가 같은 글을 쓴다.
namespace rocks::plume_curl_noise_port {

inline constexpr StringView Type = "CurlNoisePort";
inline constexpr StringView SampleNoiseField = "SampleNoiseField";
inline constexpr StringView MemberPin = "NoiseField";

} // namespace rocks::plume_curl_noise_port
