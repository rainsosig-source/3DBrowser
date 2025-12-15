# 3D Web Browser

3D 공간에 웹페이지를 렌더링하는 브라우저

## 기술 스택

| 기술 | 용도 |
|-----|------|
| C++ 17 | 메인 언어 |
| OpenGL 3.3 | 3D 렌더링 |
| GLFW | 윈도우/입력 관리 |
| GLAD | OpenGL 함수 로딩 |
| GLM | 3D 수학 (행렬, 벡터) |
| Dear ImGui | UI |
| CEF 143.0.10 | 웹 렌더링 엔진 |

## 빌드 요구사항

- **OS**: Windows 10/11 64-bit
- **IDE**: Visual Studio 2026 (또는 2022)
  - "C++를 사용한 데스크톱 개발" 워크로드
- **빌드 도구**: 
  - CMake 3.20+
  - Ninja
- **패키지 관리자**: vcpkg (C:\vcpkg)

## vcpkg 패키지

```powershell
C:\vcpkg\vcpkg.exe install glfw3:x64-windows glad:x64-windows glm:x64-windows "imgui[glfw-binding,opengl3-binding]:x64-windows" stb:x64-windows
```

## 빌드 방법

### 1. CEF wrapper 빌드 (최초 1회)

```powershell
# VS2026 Developer Command Prompt에서
cd E:\AI\3DBrowser\third_party\cef
mkdir build && cd build
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL ..
ninja libcef_dll_wrapper
```

### 2. 프로젝트 빌드

```powershell
# VS2026 Developer Command Prompt에서
cd E:\AI\3DBrowser
cmake -B build -S . -G Ninja -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

### 3. 실행

```powershell
.\build\3DBrowser.exe
```

## 조작법

| 입력 | 동작 |
|-----|------|
| 마우스 드래그 | 카메라 회전 |
| 마우스 휠 | 줌 인/아웃 |
| URL 입력 + Go | 웹페이지 탐색 |
| ESC | 종료 |

## 프로젝트 구조

```
E:\AI\3DBrowser\
├── .agent\workflows\      # AI 워크플로우
├── src\
│   └── main.cpp           # 메인 소스
├── include\               # 커스텀 헤더
├── build\                 # 빌드 출력 (exe, dll)
├── third_party\
│   └── cef\              # CEF (Chromium Embedded Framework)
├── CMakeLists.txt        # CMake 설정
└── README.md             # 이 파일
```

## 라이선스

- GLFW, GLAD, GLM, ImGui: MIT
- CEF: BSD-3
