---
description: 3D 웹 브라우저 프로젝트 빌드 방법
---

# 3D 웹 브라우저 빌드 워크플로우

## 프로젝트 개요
- **기술 스택**: C++ + OpenGL + CEF (Chromium Embedded Framework)
- **목적**: 웹페이지를 3D 공간에 텍스처로 렌더링하는 브라우저

## 사전 요구사항
- Visual Studio 2026 (또는 2022) with C++ 워크로드
- vcpkg (C:\vcpkg에 설치됨)
- CEF 143.0.10+ (third_party/cef에 설치됨)

## 빌드 단계

### 1. CEF libcef_dll_wrapper 빌드 (최초 1회)
// turbo
```powershell
cmd /c "`"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat`" x64 && cd /d E:\AI\3DBrowser\third_party\cef && mkdir build 2>nul && cd build && cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL .. && ninja libcef_dll_wrapper"
```

### 2. 메인 프로젝트 빌드
// turbo
```powershell
cmd /c "`"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat`" x64 && cd /d E:\AI\3DBrowser && cmake -B build -S . -G Ninja -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake -DCMAKE_BUILD_TYPE=Release && cmake --build build --config Release"
```

### 3. 실행
// turbo
```powershell
Start-Process "E:\AI\3DBrowser\build\3DBrowser.exe" -WorkingDirectory "E:\AI\3DBrowser\build"
```

## 프로젝트 구조
```
E:\AI\3DBrowser\
├── src\
│   └── main.cpp           # 메인 소스 (CEF + OpenGL 통합)
├── include\               # 커스텀 헤더
├── build\                 # 빌드 출력
├── third_party\
│   └── cef\              # CEF 라이브러리
│       ├── include\      # CEF 헤더
│       ├── Release\      # CEF DLLs
│       ├── Resources\    # CEF 리소스
│       └── build\        # libcef_dll_wrapper 빌드
└── CMakeLists.txt        # CMake 설정
```

## 설치된 vcpkg 패키지
- glfw3 (윈도우/입력)
- glad (OpenGL 로딩)
- glm (3D 수학)
- imgui (UI)
- stb (이미지)

## 문제 해결
- **한글 경로 오류**: 영문 경로 사용 (E:\AI\3DBrowser)
- **런타임 라이브러리 불일치**: CEF wrapper를 /MD 플래그로 빌드
- **CEF 다운로드**: https://cef-builds.spotifycdn.com/index.html
- **GPU 프로세스 충돌**: `single-process` 스위치로 단일 프로세스 모드 사용
- **Network Service 오류**: `single-process` 스위치가 해결함
- **검은 화면**: browser_subprocess_path를 절대 경로로 설정 필요
