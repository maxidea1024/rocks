#pragma once

// libcurl 공개 헤더(Windows)다. curl.h가 winsock2.h·ws2tcpip.h를 열므로 Windows SDK 헤더 쌍으로
// 감싼다(Docs/Design/ UnityBuildPch.ko.md 6.1절). 공용 curl 백엔드(Private/Curl)가 "CurlApi.h"로
// include하고, HttpRequest.Build.cs가 플랫폼 폴더를 private include 디렉터리로
// 더한다(macOS·Android는 Private/Posix/CurlApi.h).
#include <Platform/Win64/WindowsHeadersBegin.h>
#include <curl/curl.h>
#include <Platform/Win64/WindowsHeadersEnd.h>
