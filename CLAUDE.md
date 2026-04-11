# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

Stereolabs ZED plugin for Unreal Engine 5 (Win64 only, DirectX 11/12). Provides stereo camera integration including depth sensing, body tracking, object detection, spatial mapping, and mixed reality features. This is a fork of [stereolabs/zed-UE5](https://github.com/stereolabs/zed-UE5).

## Build & Development

**Prerequisites:** ZED SDK 5.2+ (`ZED_SDK_ROOT_DIR` env var), CUDA SDK (`CUDA_PATH` env var), UE 5.4-5.7.

**Generate solution (if .sln missing):**
```powershell
# Run as admin
& "C:\EpicGames\UE_5.7\Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe" -projectfiles -project="D:\GitHub\zed-UE5\ZEDSamples.uproject" -game -engine -progress
```

**Build:** Open `ZEDSamples.sln` in Visual Studio, build with Ctrl+F5 (Development Editor target). Or right-click `ZEDSamples.uproject` > "Switch Unreal Engine version" then launch.

**Packaging limitation:** Shipping builds have a known bug; use Development builds instead.

## Plugin Architecture

The plugin lives in `Plugins/Stereolabs/` and has **6 modules**:

| Module | Type | Purpose |
|--------|------|---------|
| **Stereolabs** | Runtime | Core SDK wrapper: camera proxy (singleton `GSlCameraProxy`), textures, CUDA-DX interop, threading |
| **ZED** | Runtime | Game-facing API: `AZEDCamera` actor, body tracking, object detection, pawn/controller, Blueprint function library |
| **SpatialMapping** | Runtime | Real-time mesh generation from depth data |
| **EnvironmentalLighting** | Runtime | Dynamic lighting estimation from camera |
| **ZEDEditor** | UncookedOnly | Editor detail customizations, animation graph node for body tracking |
| **SpatialMappingEditor** | Editor | Spatial mapping editor UI |

**Module dependency chain:** Stereolabs (base) -> ZED -> SpatialMapping / EnvironmentalLighting

### Key Patterns

- **Singleton camera proxy:** `GSlCameraProxy` accessed via `USlFunctionLibrary::GetCameraProxy()`. All camera operations go through this.
- **Multi-threaded:** Dedicated runnables for frame grab (`StereolabsGrabRunnable`), AI detection (`StereolabsAIDetectionRunnable`), measurement (`StereolabsMeasureRunnable`), spatial mapping (`SpatialMappingRunnable`).
- **CUDA-DirectX interop:** `StereolabsCudaInterop.cpp` handles GPU texture sharing between ZED SDK (CUDA) and UE (D3D11/D3D12).
- **Actor-based API:** `AZEDCamera` is the main actor placed in levels. `AZEDInitializer` manages parameters. `AZEDPawn`/`AZEDPlayerController` for player control.
- **Body tracking animation:** `FAnimNode_ZEDPose` integrates skeleton data into UE animation system (18/34/38 bone models).
- **Config files:** ZED SDK settings loaded from INI files copied at build time (`Source/ZED/Defaults/`). Calibration stored in `%APPDATA%\Stereolabs\mr\`.

### Third-Party Libraries

Located in `Plugins/Stereolabs/Source/ThirdParty/`:
- **sl_zed_c** - C API wrapper for ZED SDK (DLL + headers + import lib)
- **MixedReality** - Mixed Reality SDK (has its own `MixedReality.build.cs`)

### Key Source Locations

- Core camera proxy: `Plugins/Stereolabs/Source/Stereolabs/Public/Core/StereolabsCameraProxy.h`
- Base types/enums: `Plugins/Stereolabs/Source/Stereolabs/Public/Core/StereolabsBaseTypes.h`
- ZED camera actor: `Plugins/Stereolabs/Source/ZED/Public/Core/ZEDCamera.h`
- Blueprint utilities: `Plugins/Stereolabs/Source/ZED/Public/Utilities/ZEDFunctionLibrary.h`
- CUDA interop: `Plugins/Stereolabs/Source/Stereolabs/Private/Core/StereolabsCudaInterop.cpp`
- Shaders: `Plugins/Stereolabs/Shaders/ZEDCommon.usf`

## Sample Project

`Source/ZEDSamples/` is a minimal game module. Sample levels are in `Content/ZED/Levels/` demonstrating body tracking, background subtraction, object detection, etc.

## Platform Constraints

- **Win64 only** - all runtime modules are whitelisted for Win64
- **DirectX required** - D3D11 recommended (D3D12 can cause "GPU Crashed or D3D Device Removed" errors)
- **No Linux/Mac support**
